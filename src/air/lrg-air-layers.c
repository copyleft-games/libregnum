/* lrg-air-layers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirLayers.
 *
 * Every room of an LrgAirGas is cut into horizontal layers.  A layer holds
 * masses m_i and an energy U in the volume that the room has at that height,
 * which the shared grid gives: a cellar, a pit or a stairwell is thin at the
 * bottom and wide above.  LrgAirGas stays the one that knows the pressure of a
 * room and what flows through its openings; the layers say what the air is made
 * of where, and therefore what goes through which part of an opening.
 *
 * In a step:
 *
 *   1. what came into a room that no flow brought (sources, fires, what a game
 *      puts in) rises or sinks as a plume from the height where it came in to
 *      where it weighs as much as its surroundings, heat like gas,
 *   2. what the gas moved through each way is taken from and given to the
 *      layers over the height of that way.  The pressure difference over the
 *      height follows from the layers on both sides,
 *        dp (y) = dp (low) - g integral (rho_a - rho_b) dy,
 *      and through each slice flows C A sqrt (2 rho dp) as through an orifice.
 *      The one number dp (low) is found by bisection so that the enthalpy that
 *      goes with it is what the gas moved: the net is the gas's, and with it the
 *      pressure of the room, the profile is the layers'.
 *      Heavy gas therefore leaves through the bottom of a doorway while light
 *      air comes back in above it, with no net flow at all.  An opening that
 *      lies flat (a hatch, a stairwell) lets heavy air down and light air up by
 *      Epstein 1988, whatever the pressure says,
 *   3. what comes into a room settles where it weighs as much as its
 *      surroundings, which is where a plume ends up, and the column is brought
 *      back into hydrostatic balance, which moves mass between layers and
 *      carries what they hold with it,
 *   4. a layer that is lighter than the one above it changes places with it, at
 *      the speed of a gravity current, 0.5 sqrt (g' h) (Benjamin 1968),
 *   5. neighbouring layers mix: molecular diffusion, which is as slow as it is,
 *      and what wind, fans and people stir up,
 *   6. a flame of lrg_air_layers_ignite() runs through the layers that can burn.
 *
 * All flows of a part of a step are at once: what leaves a layer has the mixture
 * and the enthalpy that were there before anything came in.  A step is cut into as
 * many parts as the air needs that rushes through the rooms, so its length hardly
 * matters; a room whose air changes some hundreds of times in one step is even and
 * has the air of the gas.
 *
 * Then the masses and the energy of each room go back into the gas, so that
 * both tell the same story.  Mass and energy are kept to rounding: every
 * kilogram that leaves a layer arrives in another one or in the ledger of
 * lrg_air_layers_get_total().
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-layers-private.h"
#include "lrg-air-gas-private.h"

#define MOST_LAYERS   LRG_AIR_MOST_LAYERS
#define THIN          0.25               /* m: thinner layers than this are not made */
#define FRONT         0.5                /* of sqrt (g' h): Benjamin 1968 */
#define PLUME         0.16               /* of F^(1/3) z^(5/3) that a plume drags along: Morton, Taylor and
                                          * Turner 1956, with the entrainment constant 0.083 (Linden 1999) */
#define FIRE_PLUME    0.21               /* the same where it is heat that rises: Zukoski, Kubota and Cetegen 1981 */
#define FLAME_AIR     1.8e-6             /* kg of air a joule takes along at its source: Heskestad 1984 */
#define COLD_AIR      9.0e-5             /* and of cold: air conditioners blow 11 K below the room (ASHRAE) */
#define BREATH        3.32               /* kg of the rest of the air that come with a kg of oxygen */
#define DIFFUSION     2.1e-5             /* m2/s, methane in air at 20 C (CRC) */
#define STIR_TIME     1.0                /* s that stirring lasts after what made it stopped */
#define EDDY          0.1                /* of u' l: the eddy diffusivity of turbulence of a scale l
                                          * (Kolmogorov scaling, Tennekes and Lumley 1972) */
#define BLUFF         1.0                /* drag coefficient of a body that is no wing (Hoerner 1965) */
#define SWEEPS        4u                 /* of the hydrostatic balance */
#define MOST_PASSES   32u                /* of what mixes the layers in one part */
#define STEADY        0.02               /* Pa that the balance leaves alone: shuffling mass to and fro for less than
                                          * that would mix the layers for nothing */
#define MOST_OUT      0.4                /* of a layer that may leave it in one step */
#define MOST_THROUGH  0.2                /* of the air of a room that may go through it in one part of a step */
#define FEW           0.25               /* of MOST_THROUGH, in the longer parts of a long step */
#define SLICES        32u                /* of the height of one way */
#define BISECT        20u                /* steps for the pressure at the bottom of a way */
#define LONGEST       0.1                /* s of one part of a step */
#define LONGEST_CALM  2.0                /* and of one of a step of many minutes */
#define MOST_PARTS    200u
#define MOST_RUSHING  2000u              /* and of one in which much air goes through a room */
#define HOTTEST       20000.0            /* K */
#define SMALL         1e-12
#define HOT           4u                 /* fires at heights of their own in one room; more go to the nearest */

typedef struct
{
	gdouble mass[LRG_AIR_N_SPECIES];
	gdouble energy;
	gdouble volume;                      /* m3 of the air of the room at that height */
	gdouble low;                         /* in the world */
	gdouble high;
	gdouble whole;                       /* m3, and @low, without liquid in it */
	gdouble base;
	/* follow from those */
	gdouble total;
	gdouble temperature;
	gdouble pressure;
	gdouble density;
	gdouble potential;                   /* density it would have at the room's pressure */
	gdouble enthalpy;                    /* J/kg */
	gdouble above;                       /* Pa that it has more than the mean of the room when that is in balance */
} Layer;

/* A way of the gas, with what went through it in the last step. */
typedef struct
{
	AirGasWay way;
	gdouble   ab;                        /* kg/s from side 0 to side 1 */
	gdouble   ba;
	gdouble   neutral;                   /* the height where it changes direction */
} Way;

typedef struct
{
	guint   room;
	guint   first;                       /* in self->layers, of those over the liquid */
	guint   n;
	guint   all_first;                   /* and with those that are full of it */
	guint   all_n;
	gdouble liquid;                      /* m3 that these layers know of */
	gdouble volume;                      /* of the room, as the gas has it */
	gdouble height;                      /* of its middle, as the gas has it */
	gdouble pressure;                    /* of the room, as the gas has it */
	gdouble mean;                        /* that of its layers, 0: not known yet */
	gdouble in;                          /* kg/s through all its ways, for the length of a step */
	gdouble out;
	gdouble stir;                        /* m2/s */
	gdouble stir_left;                   /* s */
	gdouble flame;                       /* radius of what burns, < 0: nothing */
	gdouble flame_at;                    /* the height it started at */
	guint   burn_from;                   /* the layers it has caught */
	guint   burn_to;
	gdouble burn_low;                    /* and how far up and down that is */
	gdouble burn_high;
	/* what lrg_air_layers_heat() and _burn() put into a layer since the last
	 * step, which rises from there in the next one */
	AirGiven hot[HOT];
	guint    n_hot;
	/* and what the gas was given and lost to its walls */
	AirGiven given[AIR_MOST_GIVEN];
	guint    n_given;
	gdouble  walls;                      /* J/K */
	gdouble  wall_temperature;
	gdouble  wall_heat;                  /* J */
	gboolean rushed;                     /* its air changes too often in this step to be followed */
} Room;

struct _LrgAirLayers
{
	GObject         parent_instance;

	LrgAirGas      *gas;
	LrgAirSnapshot *snap;
	GArray         *layers;              /* Layer */
	GArray         *before;              /* Layer: them before anything went through a way in this part */
	GArray         *rooms;               /* Room */
	GArray         *index;               /* gint: the room's place in @rooms, or -1 */
	GArray         *ways;                /* Way */
	GArray         *raw;                 /* AirGasWay, as the gas gives them */
	gdouble         thickness;
	gdouble         mixing;              /* m2/s that is always there */
	gdouble         stirring;            /* how much what moves and what blows stirs the layers */
	gdouble         gravity;
	gdouble         lost_mass[LRG_AIR_N_SPECIES];
	gdouble         lost_energy;
	gdouble         over_mass;           /* what the gas and the layers disagreed about */
	gdouble         over_energy;
	guint           parts;
};

G_DEFINE_FINAL_TYPE (LrgAirLayers, lrg_air_layers, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_GAS,
	PROP_THICKNESS,
	PROP_MIXING,
	PROP_STIRRING,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Layers
 * ========================================================================== */

static Room *
room_of (LrgAirLayers *self,
         guint         room)
{
	gint at = room != 0 && room < self->index->len ? g_array_index (self->index, gint, room) : -1;

	return at < 0 ? NULL : &g_array_index (self->rooms, Room, at);
}

static Layer *
layer_of (LrgAirLayers *self,
          const Room   *room,
          guint         index)
{
	return &g_array_index (self->layers, Layer, room->first + index);
}

/* What follows from the masses and the energy of a layer.  @pressure is that of
 * the room, for the density it would have there. */
static void
settle_layer (Layer   *layer,
              gdouble  pressure)
{
	gdouble r;
	guint   s;

	layer->total = 0.0;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		if (!(layer->mass[s] >= 0.0) || !isfinite (layer->mass[s]))
			layer->mass[s] = 0.0;
		layer->total += layer->mass[s];
	}
	if (!(layer->energy >= 0.0) || !isfinite (layer->energy))
		layer->energy = 0.0;
	layer->density = layer->volume > 0.0 ? layer->total / layer->volume : 0.0;
	layer->temperature = _lrg_air_temperature_of (layer->mass, layer->energy);
	layer->temperature = CLAMP (layer->temperature, 2.725, HOTTEST);
	r = _lrg_air_gas_constant (layer->mass);
	/* its own pressure, which the balance of the column makes the right one */
	layer->pressure = layer->volume > 0.0 ? r * layer->temperature / layer->volume : 0.0;
	/* the density it would have at the pressure of the room: what says whether
	 * it is heavier than the layer above it, with the squeeze of the air over it
	 * left out */
	layer->potential = r > 0.0 && layer->total > 0.0 && pressure > 0.0
	                   ? pressure * layer->total / (r * layer->temperature) : layer->density;
	layer->enthalpy = layer->total > 0.0 ? (layer->energy + layer->pressure * layer->volume) / layer->total : 0.0;
}

/* The enthalpy and the density at the pressure of the room that the air of a settled
 * layer has once the room is in balance.
 *
 * Within a step a layer that something came into is pressed together and warmer than
 * it will be, and one that something left is colder.  Air that moves on with that
 * temperature would carry heat which is not there afterwards: a draught or a plume
 * would pump heat from one height of the room to another, more with longer steps.
 * What a layer has at the pressure it comes to is E + p V, with the work of that
 * pressure on the volume it has now. */
static void
level_layer (const Room *room,
             Layer      *layer)
{
	const gdouble comes_to = room->mean + layer->above;
	const gdouble own = layer->energy + layer->pressure * layer->volume;
	gdouble       holds;

	if (!(room->mean > 0.0) || !(comes_to > 0.0) || !(layer->total > 0.0))
		return;
	holds = layer->energy + comes_to * layer->volume;
	layer->enthalpy = holds / layer->total;
	if (holds > 0.0)
		layer->potential *= own / holds;
}

static void
settle_in (const Room *room,
           Layer      *layer)
{
	settle_layer (layer, room->pressure);
	level_layer (room, layer);
}

/* Moves @share of what @from holds into @to, which carries its mixture and its
 * heat with it.  @share is of the mass, 0 to 1.
 *
 * Every mass that goes from one layer to another carries its enthalpy, not only
 * its inner energy: a layer is a volume that does not change, so what comes in
 * does the work of its own pressure on what is there.  With the inner energy
 * alone air that goes round a room in a circle would cool the layer it leaves
 * and heat the one it comes into, for ever. */
static void
move_share (Layer   *from,
            Layer   *to,
            gdouble  share)
{
	gdouble energy;
	guint   s;

	share = CLAMP (share, 0.0, 1.0);
	if (!(share > 0.0) || from->total <= 0.0)
		return;
	/* one that is far under the pressure it comes to has less than that yet */
	if (share * from->total * from->enthalpy > 0.9 * from->energy)
		share = 0.9 * from->energy / (from->total * from->enthalpy);
	energy = share * from->total * from->enthalpy;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		gdouble mass = share * from->mass[s];

		from->mass[s] -= mass;
		to->mass[s] += mass;
	}
	from->energy = MAX (from->energy - energy, 0.0);
	to->energy += energy;
}

/* Changes places: @share_a of what @a holds goes up and @share_b of what @b
 * holds comes down, both at once.  That is what convection does, and unlike
 * mixing it can turn a column the right way up. */
static void
swap_shares (Layer   *a,
             Layer   *b,
             gdouble  share_a,
             gdouble  share_b)
{
	gdouble up;
	gdouble down;
	guint   s;

	share_a = CLAMP (share_a, 0.0, 1.0);
	share_b = CLAMP (share_b, 0.0, 1.0);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		up = share_a * a->mass[s];
		down = share_b * b->mass[s];
		a->mass[s] += down - up;
		b->mass[s] += up - down;
	}
	up = share_a * a->total * a->enthalpy;
	down = share_b * b->total * b->enthalpy;
	a->energy = MAX (a->energy + down - up, 0.0);
	b->energy = MAX (b->energy + up - down, 0.0);
}

/* Mixes two layers by @share: at 1 they are as well mixed as one, at 0 nothing
 * happens.  That is the same as each of them sending the other a share of what
 * it holds, so it keeps everything and carries the heat the same way. */
static void
mix_pair (Layer   *a,
          Layer   *b,
          gdouble  share)
{
	const gdouble volume = a->volume + b->volume;

	share = CLAMP (share, 0.0, 1.0);
	if (!(share > 0.0) || !(volume > 0.0))
		return;
	swap_shares (a, b, share * b->volume / volume, share * a->volume / volume);
}

/* ==========================================================================
 * The place
 * ========================================================================== */

/* How much of the room lies in each of its @n layers, from the cells of the
 * grid.  Without a snapshot the room is a box. */
static void
measure_room (LrgAirLayers     *self,
              const LrgAirRoom *room,
              Layer            *layers,
              guint             n)
{
	const gdouble low = room->min[1];
	const gdouble high = MAX (room->max[1], room->min[1] + 1e-3);
	const gdouble thick = (high - low) / n;
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < n; i++)
	{
		layers[i].low = low + thick * i;
		layers[i].high = i + 1u == n ? high : low + thick * (i + 1u);
		layers[i].volume = 0.0;
	}
	if (self->snap != NULL)
	{
		const gfloat edge = lrg_air_snapshot_get_cell_size (self->snap, 1);
		gfloat       origin[3];
		gint         lo[3];
		gint         hi[3];
		gint         c[3];
		gint         step = 1;
		guint        k;

		lrg_air_snapshot_get_origin (self->snap, origin);
		for (k = 0; k < 3; k++)
		{
			lo[k] = (gint) floorf ((room->min[k] - origin[k]) / edge + 0.5f);
			hi[k] = (gint) floorf ((room->max[k] - origin[k]) / edge + 0.5f);
		}
		/* a large room is looked at in every other cell, or every fourth */
		while ((gsize) ((hi[0] - lo[0]) / step + 1) * (gsize) ((hi[1] - lo[1]) / step + 1)
		       * (gsize) ((hi[2] - lo[2]) / step + 1) > 40000u)
			step++;
		for (c[2] = lo[2]; c[2] < hi[2]; c[2] += step)
			for (c[1] = lo[1]; c[1] < hi[1]; c[1]++)
				for (c[0] = lo[0]; c[0] < hi[0]; c[0] += step)
				{
					LrgAirCell    cell;
					/* a cell is in every layer it reaches into: layers are often
					 * thinner than the cells of a large level, and one without a
					 * middle of a cell in it would have no room for its air */
					const gdouble under = MAX ((gdouble) origin[1] + (gdouble) edge * (gdouble) c[1], low);
					const gdouble over = MIN ((gdouble) origin[1] + (gdouble) edge * ((gdouble) c[1] + 1.0), high);
					gdouble       part;
					guint         at;

					if (!lrg_air_snapshot_get_cell (self->snap, 1, c[0], c[1], c[2], &cell) || cell.room != room->id
					    || cell.volume <= 0.0f)
						continue;
					part = (gdouble) cell.volume * (gdouble) edge * (gdouble) edge * (gdouble) edge * (gdouble) (step * step);
					if (!(over - under > 1e-6))
						continue;
					for (at = (guint) CLAMP ((under - low) / thick, 0.0, (gdouble) (n - 1u)); at < n && layers[at].low < over; at++)
						layers[at].volume += part * MAX (MIN (layers[at].high, over) - MAX (layers[at].low, under), 0.0) / (over - under);
					sum += part;
				}
	}
	/* what the cells gave is scaled to the volume the gas uses; a room that no
	 * cell was found for is a box */
	for (i = 0; i < n; i++)
		layers[i].volume = sum > 0.0 ? layers[i].volume * room->volume / sum : room->volume / n;
	for (i = 0; i < n; i++)
		if (!(layers[i].volume > 0.0))
			layers[i].volume = 1e-6 * MAX (room->volume, 1e-6);
}

static guint
layers_for (LrgAirLayers     *self,
            const LrgAirRoom *room)
{
	const gdouble high = (gdouble) room->max[1] - (gdouble) room->min[1];
	gdouble       want = high / MAX (self->thickness, THIN);

	return (guint) CLAMP (ceil (want), 1.0, (gdouble) MOST_LAYERS);
}

static void fill_from_gas (LrgAirLayers *self,
                           Room         *room);

/* Liquid fills a room from below: the layers under it are none, and the one it
 * reaches into is thinner. */
static void
drown_layers (LrgAirLayers *self,
              Room         *room,
              gdouble       liquid)
{
	gdouble left = liquid;
	gdouble spare = 0.0;
	guint   drowned = 0;
	guint   k;

	for (k = 0; k < room->all_n; k++)
	{
		Layer        *layer = &g_array_index (self->layers, Layer, room->all_first + k);
		const gdouble take = CLAMP (left, 0.0, layer->whole);
		const gdouble dry = layer->whole - take;

		left -= take;
		layer->low = layer->base + (layer->whole > 0.0 ? take / layer->whole : 0.0) * (layer->high - layer->base);
		/* the last film of one counts with the next */
		if (take > 0.0 && k + 1u < room->all_n && dry < 0.02 * layer->whole)
		{
			spare += dry;
			layer->volume = 0.0;
			drowned++;
			continue;
		}
		layer->volume = MAX (dry + spare, 1e-9 * layer->whole);
		spare = 0.0;
	}
	room->first = room->all_first + drowned;
	room->n = room->all_n - drowned;
	room->liquid = liquid;
}

/* The liquid in a room has risen or fallen: its air moves up or down like a
 * piston, no layer passes another, and all of it is there afterwards.  The work
 * of that comes with what the gas was given. */
static void
follow_liquid (LrgAirLayers *self,
               Room         *room)
{
	Layer         old[MOST_LAYERS];
	gdouble       whole;
	const gdouble liquid = _lrg_air_gas_get_liquid (self->gas, room->room, &whole);
	const guint   first = room->first;
	const guint   n = room->n;
	gdouble       had = 0.0;
	gdouble       has = 0.0;
	gdouble       at = 0.0;
	guint         i;
	guint         k;
	guint         s;

	if (!(whole > 0.0) || fabs (liquid - room->liquid) <= 1e-7 * whole)
		return;
	for (i = 0; i < n; i++)
	{
		old[i] = *layer_of (self, room, i);
		had += old[i].volume;
	}
	drown_layers (self, room, liquid);
	room->volume = whole - liquid;
	for (k = 0; k < room->all_n; k++)
	{
		Layer *layer = &g_array_index (self->layers, Layer, room->all_first + k);

		memset (layer->mass, 0, sizeof layer->mass);
		layer->energy = 0.0;
	}
	for (k = 0; k < room->n; k++)
		has += layer_of (self, room, k)->volume;
	if (!(had > 0.0) || !(has > 0.0))
	{
		fill_from_gas (self, room);
		return;
	}
	for (k = 0; k < room->n; k++)
	{
		Layer        *layer = layer_of (self, room, k);
		const gdouble low = at / has;
		const gdouble high = k + 1u < room->n ? (at + layer->volume) / has : 1.0;
		gdouble       from = 0.0;

		for (i = 0; i < n; i++)
		{
			const gdouble to = i + 1u < n ? from + old[i].volume / had : 1.0;
			const gdouble both = MIN (high, to) - MAX (low, from);

			if (both > 0.0)
			{
				const gdouble part = both / (to - from);

				for (s = 0; s < LRG_AIR_N_SPECIES; s++)
					layer->mass[s] += part * old[i].mass[s];
				layer->energy += part * old[i].energy;
			}
			from = to;
		}
		at += layer->volume;
		settle_layer (layer, room->pressure);
	}
	room->mean = 0.0;
	/* a flame is in the same air as before, or near it */
	room->burn_from = (guint) CLAMP ((gint) (room->burn_from + first) - (gint) room->first, 0, (gint) room->n - 1);
	room->burn_to = (guint) CLAMP ((gint) (room->burn_to + first) - (gint) room->first, (gint) room->burn_from, (gint) room->n - 1);
}

/* The air of a room from the gas, the same at every height. */
static void
fill_from_gas (LrgAirLayers *self,
               Room         *room)
{
	gdouble mass[LRG_AIR_N_SPECIES];
	gdouble energy = 0.0;
	gdouble volume = 0.0;
	gdouble height = 0.0;
	gdouble sum = 0.0;
	guint   i;
	guint   s;

	if (!_lrg_air_gas_get_room_state (self->gas, room->room, mass, &energy, &volume, &height))
		return;
	for (i = 0; i < room->n; i++)
		sum += layer_of (self, room, i)->volume;
	for (i = 0; i < room->n; i++)
	{
		Layer        *layer = layer_of (self, room, i);
		const gdouble part = sum > 0.0 ? layer->volume / sum : 1.0 / room->n;

		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			layer->mass[s] = part * mass[s];
		layer->energy = part * energy;
		settle_layer (layer, room->pressure);
	}
	room->mean = 0.0;
}

/* What all the layers of a list hold. */
static void
sum_layers (const GArray *layers,
            gdouble      *out_mass,
            gdouble      *out_energy)
{
	guint i;
	guint s;

	memset (out_mass, 0, LRG_AIR_N_SPECIES * sizeof *out_mass);
	*out_energy = 0.0;
	for (i = 0; i < layers->len; i++)
	{
		const Layer *layer = &g_array_index (layers, Layer, i);

		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			out_mass[s] += layer->mass[s];
		*out_energy += layer->energy;
	}
}

/* What a room holds now. */
static void
room_total (LrgAirLayers *self,
            const Room   *room,
            gdouble      *out_mass,
            gdouble      *out_energy)
{
	guint i;
	guint s;

	memset (out_mass, 0, LRG_AIR_N_SPECIES * sizeof *out_mass);
	*out_energy = 0.0;
	for (i = 0; i < room->n; i++)
	{
		const Layer *layer = layer_of (self, room, i);

		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			out_mass[s] += layer->mass[s];
		*out_energy += layer->energy;
	}
}

/* Holds a room to what the gas has for it, keeping the profile: each species is
 * scaled to the mass the gas knows, and what cannot be scaled (a room that is
 * new, or one that has none of it) is spread by volume.  The difference goes
 * into the ledger. */
static void
match_gas (LrgAirLayers *self,
           Room         *room)
{
	gdouble want[LRG_AIR_N_SPECIES];
	gdouble has[LRG_AIR_N_SPECIES];
	gdouble want_energy = 0.0;
	gdouble has_energy = 0.0;
	gdouble volume = 0.0;
	gdouble sum = 0.0;
	guint   i;
	guint   s;

	if (!_lrg_air_gas_get_room_state (self->gas, room->room, want, &want_energy, &volume, &sum))
		return;
	room_total (self, room, has, &has_energy);
	volume = 0.0;
	for (i = 0; i < room->n; i++)
		volume += layer_of (self, room, i)->volume;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		self->over_mass += fabs (want[s] - has[s]);
		for (i = 0; i < room->n; i++)
		{
			Layer *layer = layer_of (self, room, i);

			if (has[s] > 0.0)
				layer->mass[s] *= want[s] / has[s];
			else
				layer->mass[s] = want[s] * (volume > 0.0 ? layer->volume / volume : 1.0 / room->n);
		}
	}
	self->over_energy += fabs (want_energy - has_energy);
	for (i = 0; i < room->n; i++)
	{
		Layer *layer = layer_of (self, room, i);

		layer->energy = has_energy > 0.0 ? layer->energy * want_energy / has_energy
		                                 : want_energy * (volume > 0.0 ? layer->volume / volume : 1.0 / room->n);
		settle_layer (layer, room->pressure);
	}
	room->mean = 0.0;
}

/* The air a room had at a height, for a place that changed. */
static gboolean
air_before (LrgAirLayers *self,
            GArray       *rooms,          /* Room, of before */
            GArray       *layers,         /* Layer, of before */
            GArray       *index,
            guint         room,
            gdouble       height,
            Layer        *out)
{
	gint        at = room != 0 && room < index->len ? g_array_index (index, gint, room) : -1;
	const Room *was;
	guint       i;

	if (at < 0)
		return FALSE;
	was = &g_array_index (rooms, Room, at);
	for (i = 0; i < was->n; i++)
	{
		const Layer *layer = &g_array_index (layers, Layer, was->first + i);

		if (height < layer->high || i + 1u == was->n)
		{
			*out = *layer;
			return layer->total > 0.0;
		}
	}
	return FALSE;
}

/* Who takes a room as the gas has it has all that came into it. */
static void
forget_given (LrgAirLayers *self,
              Room         *room)
{
	AirGiven given[AIR_MOST_GIVEN];
	gdouble  walls;
	gdouble  temperature;
	gdouble  heat;

	(void) _lrg_air_gas_take_given (self->gas, room->room, given, &walls, &temperature, &heat);
	room->n_hot = 0;
}

void
lrg_air_layers_set_snapshot (LrgAirLayers   *self,
                             LrgAirSnapshot *snapshot)
{
	g_autoptr(GArray) rooms = NULL;
	g_autoptr(GArray) layers = NULL;
	g_autoptr(GArray) index = NULL;
	gdouble           had[LRG_AIR_N_SPECIES];
	gdouble           has[LRG_AIR_N_SPECIES];
	gdouble           was;
	gdouble           now;
	gboolean          fresh;
	guint             i;
	guint             k;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self));

	/* the air a level begins with comes from the gas and is no loss */
	fresh = self->layers->len == 0;
	sum_layers (self->layers, had, &was);

	rooms = self->rooms;
	layers = self->layers;
	index = self->index;
	self->rooms = g_array_new (FALSE, TRUE, sizeof (Room));
	self->layers = g_array_new (FALSE, TRUE, sizeof (Layer));
	self->index = g_array_new (FALSE, TRUE, sizeof (gint));
	if (snapshot != NULL)
		lrg_air_snapshot_ref (snapshot);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	self->snap = snapshot;
	self->gravity = _lrg_air_gas_get_gravity (self->gas);

	for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_rooms (snapshot); i++)
	{
		const LrgAirRoom *known = lrg_air_snapshot_get_room (snapshot, i);
		Room              room;
		Layer             fresh[MOST_LAYERS];
		gdouble           mass[LRG_AIR_N_SPECIES];
		gdouble           energy;
		gdouble           volume;
		gdouble           height;

		if (known->outside || known->volume <= 0.0f
		    || !_lrg_air_gas_get_room_state (self->gas, known->id, mass, &energy, &volume, &height))
			continue;
		memset (&room, 0, sizeof room);
		memset (fresh, 0, sizeof fresh);
		room.room = known->id;
		room.volume = volume;
		room.height = height;
		room.flame = -1.0;
		room.n = layers_for (self, known);
		room.first = self->layers->len;
		{
			LrgAirSample air;

			room.pressure = lrg_air_gas_get_room (self->gas, known->id, &air) ? air.pressure : 101325.0;
		}
		measure_room (self, known, fresh, room.n);
		while (self->index->len <= known->id)
		{
			const gint none = -1;

			g_array_append_val (self->index, none);
		}
		g_array_index (self->index, gint, known->id) = (gint) self->rooms->len;
		for (k = 0; k < room.n; k++)
		{
			fresh[k].whole = fresh[k].volume;
			fresh[k].base = fresh[k].low;
			g_array_append_val (self->layers, fresh[k]);
		}
		room.all_first = room.first;
		room.all_n = room.n;
		drown_layers (self, &room, _lrg_air_gas_get_liquid (self->gas, known->id, &height));
		g_array_append_val (self->rooms, room);
	}
	/* what each room had at that height before, then held to what the gas has */
	for (i = 0; i < self->rooms->len; i++)
	{
		Room   *room = &g_array_index (self->rooms, Room, i);
		gdouble found = 0.0;

		for (k = 0; k < room->n; k++)
		{
			Layer *layer = layer_of (self, room, k);
			Layer  was;

			if (air_before (self, rooms, layers, index, room->room, 0.5 * (layer->low + layer->high), &was)
			    && was.volume > 0.0)
			{
				guint s;

				for (s = 0; s < LRG_AIR_N_SPECIES; s++)
					layer->mass[s] = was.mass[s] * layer->volume / was.volume;
				layer->energy = was.energy * layer->volume / was.volume;
				found += layer->volume;
			}
			settle_layer (layer, room->pressure);
		}
		forget_given (self, room);
		if (found <= 0.0)
			fill_from_gas (self, room);
		/* a room that was parted or joined keeps the shape of its profile and
		 * the masses of the gas */
		match_gas (self, room);
		{
			Room *old = NULL;
			guint j;

			for (j = 0; j < rooms->len; j++)
				if (g_array_index (rooms, Room, j).room == room->room)
					old = &g_array_index (rooms, Room, j);
			if (old != NULL)
			{
				room->stir = old->stir;
				room->stir_left = old->stir_left;
				room->flame = old->flame;
				room->flame_at = old->flame_at;
				room->burn_from = old->burn_from;
				room->burn_to = old->burn_to;
				room->burn_low = old->burn_low;
				room->burn_high = old->burn_high;
			}
		}
	}
	/* a room that was parted, joined or made larger takes the air that LrgAirGas
	 * gave it: what that is more or less than the layers had goes into the
	 * ledger, as it does in the gas */
	sum_layers (self->layers, has, &now);
	for (k = 0; !fresh && k < LRG_AIR_N_SPECIES; k++)
		self->lost_mass[k] += had[k] - has[k];
	if (!fresh)
		self->lost_energy += was - now;
}

/* The mean pressure of the layers now, after something came into the room or left it.
 * With @balanced they are in balance, and what each has more or less is its place. */
static void
find_mean (LrgAirLayers *self,
           Room         *room,
           gboolean      balanced)
{
	gdouble sum = 0.0;
	gdouble volume = 0.0;
	guint   i;

	for (i = 0; i < room->n; i++)
	{
		Layer *layer = layer_of (self, room, i);

		settle_layer (layer, room->pressure);
		sum += layer->pressure * layer->volume;
		volume += layer->volume;
	}
	room->mean = volume > 0.0 ? sum / volume : 0.0;
	for (i = 0; i < room->n; i++)
	{
		Layer *layer = layer_of (self, room, i);

		if (balanced)
			layer->above = layer->pressure - room->mean;
		level_layer (room, layer);
	}
}

/* ==========================================================================
 * What comes in where
 * ========================================================================== */

/* The layer that holds a height. */
static guint
layer_at (LrgAirLayers *self,
          const Room   *room,
          gdouble       height)
{
	guint i;

	if (!isfinite (height))
		return room->n;             /* nobody knows: spread it */
	for (i = 0; i + 1u < room->n; i++)
		if (height < layer_of (self, room, i)->high)
			return i;
	return room->n - 1u;
}

/* Where air of a density @potential (at the pressure of the room) settles when
 * it comes into a room at layer @at: it sinks as long as what is under it is
 * lighter and climbs as long as what is over it is heavier, which is what a
 * plume does when it reaches the level where it weighs as much as its
 * surroundings.  So gas that pours in at the ceiling of a cellar lies on its
 * floor and does not stay where it came in. */
static guint
settles_at (LrgAirLayers *self,
            const Room   *room,
            guint         at,
            gdouble       potential)
{
	while (at > 0 && layer_of (self, room, at - 1u)->potential < potential)
		at--;
	while (at + 1u < room->n && layer_of (self, room, at + 1u)->potential > potential)
		at++;
	return at;
}

/* The density that a kilogram of @species at @temperature would have at the
 * pressure of @room: what says whether it rises or sinks.  0 for what is no
 * gas (soot, a tracer): that is carried by the air it came out with. */
static gdouble
parcel_potential (const Room *room,
                  guint       species,
                  gdouble     temperature)
{
	gdouble one[LRG_AIR_N_SPECIES];
	gdouble r;

	if (species >= LRG_AIR_N_SPECIES || !(temperature > 0.0) || !(room->pressure > 0.0))
		return 0.0;
	memset (one, 0, sizeof one);
	one[species] = 1.0;
	r = _lrg_air_gas_constant (one);
	return r > 0.0 ? room->pressure / (r * temperature) : 0.0;
}

/* A temperature from masses and an enthalpy: what a parcel has that changes its
 * volume at the pressure of the room. */
static gdouble
temperature_at (const gdouble *mass,
                gdouble        enthalpy)
{
	const gdouble r = _lrg_air_gas_constant (mass);
	gdouble       temperature = _lrg_air_temperature_of (mass, enthalpy / 1.4);
	guint         i;

	/* R / cv is 0.4 at most for what is mostly air: this is a hundredth of a
	 * percent, and helium (0.67) one percent */
	for (i = 0; i < 10; i++)
		temperature = CLAMP (_lrg_air_temperature_of (mass, MAX (enthalpy - r * temperature, 0.0)), 2.725, HOTTEST);
	return temperature;
}

/* The density of a parcel at the pressure of the room, 0 for what is no gas. */
static gdouble
weigh (Layer   *parcel,
       gdouble  work,
       gdouble  pressure)
{
	const gdouble r = _lrg_air_gas_constant (parcel->mass);
	guint         s;

	parcel->total = 0.0;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		parcel->total += parcel->mass[s];
	if (!(r > 0.0) || !(parcel->total > 0.0) || !(parcel->energy + work > 0.0))
		return 0.0;
	return pressure * parcel->total / (r * temperature_at (parcel->mass, parcel->energy + work));
}

/* Something that came into a room at @height goes to where it belongs, as a
 * plume.
 *
 * Gas that leaks, a flame, a heater, cold air from a machine: none of it stays
 * at the height it came in at.  It rises or sinks until it weighs as much as its
 * surroundings (Morton, Taylor and Turner 1956), so propane out of a bottle at
 * waist height lies on the floor, methane gathers under the ceiling, and so does
 * the heat of a fire on the floor.
 *
 * On the way it takes ambient air with it, a volume flux of
 * Q = C F^(1/3) z^(5/3) at a height z over a source of buoyancy flux F, with
 * C = 0.16 for gas (an entrainment constant of 0.083, Linden 1999) and 0.21 for
 * fires (Zukoski, Kubota and Cetegen 1981), who begin with the air that is
 * already in a flame, 0.0018 kg/s for a kW (Heskestad 1984).  All of that goes
 * with it to where it ends, past the layers between, and as much comes down
 * beside it from layer to layer: the filling box of Baines and Turner 1969, whose
 * front creeps towards the source.  A layer that is hot therefore stays apart from
 * the cool one the fire stands in.
 *
 * @mass (of each species, what is negative is left out) and @energy are in the
 * layer at @height already and are lifted out of it. */
static void
rise (LrgAirLayers  *self,
      Room          *room,
      gdouble        height,
      const gdouble *mass,           /* or NULL */
      gdouble        energy,
      gdouble        spread,         /* PLUME or FIRE_PLUME */
      gdouble        dt)
{
	const guint at = layer_at (self, room, height);
	Layer      *entry;
	Layer       parcel;
	gdouble     taken[MOST_LAYERS];      /* m3 that it took out of each layer */
	gdouble     work = 0.0;              /* of the pressure of what came in: it has the
	                                      * energy of that, but its temperature needs it */
	gdouble     used = 0.0;              /* kg of oxygen */
	gdouble     sensible;                /* J that are more or less than the air there has */
	gdouble     potential;
	gdouble     start;
	gdouble     behind = 0.0;
	gdouble     back = 0.0;
	gdouble     first;
	gint        way;
	guint       k;
	guint       s;

	if (at >= room->n || room->n < 2 || !(dt > 0.0) || !(room->pressure > 0.0))
		return;
	entry = layer_of (self, room, at);
	settle_in (room, entry);
	if (!(entry->total > 0.0) || !(entry->volume > 0.0))
		return;
	memset (&parcel, 0, sizeof parcel);
	memset (taken, 0, sizeof taken);
	for (s = 0; mass != NULL && s < LRG_AIR_N_SPECIES; s++)
	{
		parcel.mass[s] = CLAMP (mass[s], 0.0, 0.9 * entry->mass[s]);
		if (s == LRG_AIR_OXYGEN && mass[s] < 0.0)
			used = -mass[s];
	}
	/* a flame burns the oxygen of the air it takes up with it, not that of the
	 * air it stands in: it is owed until the end */
	entry->mass[LRG_AIR_OXYGEN] += used;
	parcel.energy = CLAMP (energy, -0.5 * entry->energy, 0.9 * entry->energy);
	sensible = parcel.energy - _lrg_air_energy_of (parcel.mass, entry->temperature);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		entry->mass[s] -= parcel.mass[s];
	entry->energy -= parcel.energy;
	settle_in (room, entry);
	if (parcel.energy > 0.0)
		work = _lrg_air_gas_constant (parcel.mass) * _lrg_air_temperature_of (parcel.mass, parcel.energy);
	/* the air that is in it from the first */
	first = entry->total > 0.0 ? MIN (((sensible > 0.0 ? FLAME_AIR * sensible : -COLD_AIR * sensible) + BREATH * used) / entry->total, MOST_OUT) : 0.0;
	move_share (entry, &parcel, first);
	taken[at] = first * entry->volume;
	settle_in (room, entry);

	k = at;
	potential = weigh (&parcel, work, room->pressure);
	/* soot by itself, or more cold than there is air for, stays where it is */
	way = potential > 0.0 ? (potential < entry->potential ? 1 : -1) : 0;
	start = CLAMP (height, entry->low, entry->high);
	while (way != 0 && (way > 0 ? k + 1u < room->n : k > 0))
	{
		Layer        *layer = layer_of (self, room, k);
		const Layer  *next = layer_of (self, room, way > 0 ? k + 1u : k - 1u);
		const gdouble z = MAX (way > 0 ? layer->high - start : start - layer->low, 0.0);
		gdouble       buoyancy;
		gdouble       drag;

		if (way > 0 ? !(potential < next->potential) : !(potential > next->potential))
			break;
		/* what it drags along on its way through this layer */
		buoyancy = self->gravity * fabs (layer->potential - potential) / MAX (layer->potential, SMALL)
		           * parcel.total / potential / dt;
		drag = spread * cbrt (buoyancy) * (pow (z, 5.0 / 3.0) - pow (behind, 5.0 / 3.0)) * dt;
		behind = z;
		if (drag > 0.0 && layer->volume > 0.0)
		{
			const gdouble share = MIN (drag / layer->volume, MOST_OUT);

			move_share (layer, &parcel, share);
			taken[k] += share * layer->volume;
			settle_in (room, layer);
			potential = weigh (&parcel, work, room->pressure);
		}
		k = way > 0 ? k + 1u : k - 1u;
	}
	{
		Layer        *end = layer_of (self, room, k);
		const gdouble burnt = MIN (used, parcel.mass[LRG_AIR_OXYGEN]);

		parcel.mass[LRG_AIR_OXYGEN] -= burnt;
		entry->mass[LRG_AIR_OXYGEN] = MAX (entry->mass[LRG_AIR_OXYGEN] - (used - burnt), 0.0);
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			end->mass[s] += parcel.mass[s];
		end->energy = MAX (end->energy + parcel.energy, 0.0);
		settle_in (room, end);
	}
	/* and the way back beside it: through each boundary what was taken behind it */
	for (s = 0; s < room->n; s++)
		back += s != k ? taken[s] : 0.0;
	while (k != at && back > 0.0)
	{
		Layer *from = layer_of (self, room, k);
		Layer *to;

		k = way > 0 ? k - 1u : k + 1u;
		to = layer_of (self, room, k);
		if (from->volume > 0.0)
			move_share (from, to, MIN (back / from->volume, 0.5));
		settle_in (room, from);
		settle_in (room, to);
		back -= taken[k];
	}
}

/* Takes @kg of a species out of a room, from the layer @at first and from the
 * ones next to it where that one has not enough: a vent at the ceiling draws
 * the pool off the floor once it has taken the little that is up there, as a
 * room with one pressure must.  Without it what the gas took out of the room
 * would stay in the layers and the two would disagree for ever.  @energy: the
 * joules that go with them, each part from where its mass was.  Returns the kg
 * it could not find. */
static gdouble
take_out (LrgAirLayers *self,
          Room         *room,
          guint         species,
          guint         at,
          gdouble       kg,
          gdouble       energy)
{
	const gdouble all = kg;
	guint         step;

	for (step = 0; kg > 0.0 && step < 2u * room->n; step++)
	{
		/* at, at - 1, at + 1, at - 2 ... */
		const guint half = (step + 1u) / 2u;
		gint        k = (gint) at + (step & 1u ? -(gint) half : (gint) half);
		Layer      *layer;
		gdouble     take;

		if (k < 0 || (guint) k >= room->n)
		{
			/* the other side only, once one end is reached */
			k = (gint) at + (step & 1u ? (gint) half : -(gint) half);
			if (k < 0 || (guint) k >= room->n)
				continue;
		}
		layer = layer_of (self, room, (guint) k);
		take = MIN (kg, MAX (layer->mass[species], 0.0));
		layer->mass[species] -= take;
		layer->energy = MAX (layer->energy - energy * take / all, 0.0);
		kg -= take;
	}
	return kg;
}

/* What the walls took or gave, @heat joules in all: each layer by its own
 * temperature, for a wall beside cool air does not cool it because it is hot
 * under the ceiling. */
static void
cool_layers (LrgAirLayers *self,
             Room         *room,
             gdouble       volume,
             gdouble       walls,         /* J/K */
             gdouble       temperature,
             gdouble       heat)
{
	gdouble apart = 0.0;
	guint   i;

	if (!(volume > 0.0) || !(walls > 0.0))
		return;
	for (i = 0; i < room->n; i++)
	{
		const Layer  *layer = layer_of (self, room, i);
		const gdouble weight = layer->volume / volume * (layer->temperature - temperature);

		heat -= walls * weight;
		apart += fabs (weight);
	}
	/* the gas has reckoned with its mean: what that is more or less is shared
	 * out in the same way */
	for (i = 0; i < room->n; i++)
	{
		Layer        *layer = layer_of (self, room, i);
		const gdouble weight = layer->volume / volume * (layer->temperature - temperature);
		const gdouble share = apart > 1e-9 ? fabs (weight) / apart : layer->volume / volume;

		layer->energy = MAX (layer->energy - walls * weight - heat * share, 0.1 * layer->energy);
	}
}

/* Something that came in or went nobody knows where: all over the room.  What goes
 * is of every layer the same part of what it has, so what it leaves is as it was
 * layered; what comes is as much for every cubic metre. */
static void
spread (LrgAirLayers   *self,
        Room           *room,
        gdouble         volume,
        const AirGiven *one)
{
	gdouble has[LRG_AIR_N_SPECIES];
	gdouble energy;
	guint   i;
	guint   s;

	room_total (self, room, has, &energy);
	for (i = 0; i < room->n; i++)
	{
		Layer        *layer = layer_of (self, room, i);
		const gdouble part = volume > 0.0 ? layer->volume / volume : 1.0 / room->n;

		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (one->mass[s] > 0.0)
				layer->mass[s] += part * one->mass[s];
			else if (one->mass[s] < 0.0 && has[s] > 0.0)
				layer->mass[s] *= MAX (1.0 + one->mass[s] / has[s], 0.0);
		if (one->energy < 0.0 && energy > 0.0)
			layer->energy *= MAX (1.0 + one->energy / energy, 0.0);
		else
			layer->energy += part * one->energy;
	}
}

/* Takes what a room was given and lost since the last step.  @later: that comes bit by
 * bit in the parts of a long step, and what was put into the layers themselves is kept
 * out of them until then: at once it would be gone again before the step is over,
 * though it came all the time. */
static void
collect_given (LrgAirLayers *self,
               Room         *room,
               gboolean      later)
{
	guint k;
	guint s;

	room->n_given = _lrg_air_gas_take_given (self->gas, room->room, room->given, &room->walls, &room->wall_temperature, &room->wall_heat);
	for (k = 0; later && room->n > 0 && k < room->n_hot; k++)
	{
		AirGiven *hot = &room->hot[k];
		Layer    *layer = layer_of (self, room, layer_at (self, room, hot->height));

		/* what is not there any more cannot come later */
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		{
			hot->mass[s] = MIN (hot->mass[s], 0.9 * layer->mass[s]);
			layer->mass[s] -= hot->mass[s];
		}
		hot->energy = MIN (hot->energy, 0.9 * layer->energy);
		layer->energy -= hot->energy;
	}
}

/* Sources, fires and what a game put into the room: to the height it came in
 * at and from there to the height where it belongs, or spread by volume where
 * nobody knows where it came in.  What is taken away is taken at that height
 * and, where there is not enough of it there, from the layers next to it.
 * @share of all of it, in @dt; @later: see collect_given(). */
static void
take_given (LrgAirLayers *self,
            Room         *room,
            gdouble       share,
            gboolean      later,
            gdouble       dt)
{
	gdouble volume = 0.0;
	guint   i;
	guint   k;
	guint   s;

	if (room->n == 0)
		return;
	for (i = 0; i < room->n; i++)
		volume += layer_of (self, room, i)->volume;
	cool_layers (self, room, volume, share * room->walls, room->wall_temperature, share * room->wall_heat);
	for (k = 0; k < room->n_given; k++)
	{
		AirGiven one = room->given[k];
		guint    at;
		gdouble  less = 0.0;

		at = one.placed ? layer_at (self, room, one.height) : 0;
		one.energy *= share;
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			one.mass[s] *= share;
		if (!one.placed)
		{
			spread (self, room, volume, &one);
			continue;
		}
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			less -= MIN (one.mass[s], 0.0);
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (one.mass[s] < 0.0)
				(void) take_out (self, room, s, at, -one.mass[s],
				                 one.kind == AIR_GIVEN_TAKEN ? one.energy * one.mass[s] / less : 0.0);
		if (one.kind == AIR_GIVEN_TAKEN)
			continue;
		{
			Layer *layer = layer_of (self, room, at);

			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				layer->mass[s] += MAX (one.mass[s], 0.0);
			layer->energy = MAX (layer->energy + one.energy, 0.0);
		}
		find_mean (self, room, FALSE);
		rise (self, room, one.height, one.mass, one.energy, one.kind == AIR_GIVEN_GAS ? PLUME : FIRE_PLUME, dt);
	}
	/* what was put into the layers themselves is there already, or comes now */
	for (k = 0; dt > 0.0 && k < room->n_hot; k++)
	{
		AirGiven one = room->hot[k];

		if (later)
		{
			Layer *layer = layer_of (self, room, layer_at (self, room, one.height));

			one.energy *= share;
			layer->energy = MAX (layer->energy + one.energy, 0.0);
			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			{
				one.mass[s] *= share;
				layer->mass[s] = MAX (layer->mass[s] + one.mass[s], 0.0);
			}
		}
		if (later || k == 0)
			find_mean (self, room, FALSE);
		rise (self, room, one.height, one.mass, one.energy, FIRE_PLUME, dt);
	}
	find_mean (self, room, FALSE);
}

/* Heat, or a fire, that is in the layer at @height already and rises from there
 * in the next step. */
static void
let_rise (Room          *room,
          gdouble        height,
          const gdouble *mass,          /* or NULL */
          gdouble        energy)
{
	AirGiven *best = NULL;
	guint     i;
	guint     s;

	for (i = 0; i < room->n_hot; i++)
		if ((room->hot[i].energy < 0.0) == (energy < 0.0)
		    && (best == NULL || fabs (room->hot[i].height - height) < fabs (best->height - height)))
			best = &room->hot[i];
	/* the last place is kept for the first cold among heat, or the first heat */
	if (best == NULL || (fabs (best->height - height) > 0.05 && room->n_hot + 1u < HOT))
	{
		if (room->n_hot == HOT)
			return;
		best = &room->hot[room->n_hot++];
		memset (best, 0, sizeof *best);
		best->height = height;
	}
	best->height += (height - best->height) * fabs (energy) / MAX (fabs (best->energy) + fabs (energy), SMALL);
	best->energy += energy;
	for (s = 0; mass != NULL && s < LRG_AIR_N_SPECIES; s++)
		best->mass[s] += mass[s];
}

/* ==========================================================================
 * What stirs a room
 * ========================================================================== */

/* Something that moves in a room or blows into it leaves turbulence behind,
 * and turbulence mixes the layers.  A thing that puts @watts of power into the
 * air of a room, in eddies of a size @scale, dissipates
 * \varepsilon = P / (rho V) of it in each kilogram, which stirs with
 * u' = (\varepsilon l)^(1/3) and therefore mixes with an eddy diffusivity of
 * K = 0.1 u' l (Kolmogorov's scaling, Tennekes and Lumley 1972).  It holds for
 * a second after whatever made it has stopped.
 *
 * A person of 0.3 m walking at 1.2 m/s through a room of 72 m3 gives 0.29 W,
 * which is 0.008 m2/s: half a minute to mix two layers of 0.6 m, as somebody
 * walking through a cold fog stirs it but does not blow it away. */
static void
churn (LrgAirLayers *self,
       Room         *room,
       gdouble       watts,
       gdouble       scale,
       gdouble       density)
{
	gdouble rate;
	gdouble eddy;

	if (room == NULL || !(watts > 0.0) || !(scale > 0.0) || !(room->volume > 0.0) || !(self->stirring > 0.0)
	    || !isfinite (watts))
		return;
	rate = watts / (MAX (density, 0.01) * room->volume);
	eddy = self->stirring * EDDY * cbrt (rate * scale) * scale;
	if (!(eddy > 0.0) || !isfinite (eddy))
		return;
	room->stir = MAX (room->stir_left > 0.0 ? room->stir : 0.0, eddy);
	room->stir_left = STIR_TIME;
}

void
_lrg_air_layers_wake (LrgAirLayers *self,
                      const gfloat *center,
                      gdouble       radius,
                      const gfloat *velocity)
{
	gdouble      speed;
	LrgAirSample air;
	Room        *room;

	if (self->snap == NULL || !(radius > 0.0) || !isfinite (radius))
		return;
	speed = sqrt ((gdouble) velocity[0] * velocity[0] + (gdouble) velocity[1] * velocity[1]
	              + (gdouble) velocity[2] * velocity[2]);
	if (!(speed > 0.0) || !isfinite (speed) || !isfinite (center[0]) || !isfinite (center[1]) || !isfinite (center[2]))
		return;
	room = room_of (self, lrg_air_snapshot_get_room_at (self->snap, center));
	if (room == NULL || !lrg_air_layers_get_at (self, room->room, (gdouble) center[1], &air))
		return;
	/* what it costs to push the air out of the way, all of which stays behind
	 * it as eddies of its own size */
	churn (self, room, 0.5 * (gdouble) air.density * BLUFF * G_PI * radius * radius * speed * speed * speed,
	       2.0 * radius, (gdouble) air.density);
}

/* ==========================================================================
 * Through the ways
 * ========================================================================== */

/* One slice of the height of a way: the layers of both sides that meet there. */
typedef struct
{
	gdouble low;
	gdouble high;
	Layer  *side[2];        /* NULL where that side is not a room */
	gdouble density[2];
	gdouble enthalpy[2];
	gdouble flow;           /* kg/s from side 0 to side 1 */
} Slice;

/* The layers of a side of a way, NULL where it is no room or one that is as the gas
 * has it in this step. */
static Room *
side_of (LrgAirLayers    *self,
         const AirGasWay *way,
         guint            side)
{
	Room *room = room_of (self, way->room[side]);

	return room == NULL || room->rushed ? NULL : room;
}

/* The air of a side that is not a room with layers: the outside at that height, a
 * tank, or a room that is as the gas has it. */
static void
not_a_room (LrgAirLayers       *self,
            const AirGasWay    *way,
            guint               side,
            const LrgAirSample *outside,
            gdouble             height,
            Layer              *out)
{
	LrgAirSample air = *outside;
	gdouble      scale = 1.0;
	const Room  *room = room_of (self, way->room[side]);
	guint        s;

	if (room != NULL && room->n > 0)
	{
		*out = *layer_of (self, room, layer_at (self, room, height));
		return;
	}
	memset (out, 0, sizeof *out);
	if (way->tank[side] != 0)
		(void) lrg_air_gas_get_tank (self->gas, way->tank[side], &air, NULL);
	else if (air.pressure > 0.0)
		scale = MAX (1.0 - (gdouble) air.density * self->gravity * height / air.pressure, 0.0);
	out->volume = 1.0;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		out->mass[s] = (gdouble) air.content[s] * scale;
	out->energy = _lrg_air_energy_of (out->mass, air.temperature);
	out->low = height;
	out->high = height;
	settle_layer (out, air.pressure > 0.0 ? air.pressure * scale : 0.0);
	/* the air outside is as it is: its pressure is that of the ideal gas in a
	 * cubic metre of it */
	out->pressure = air.pressure * scale;
	out->enthalpy = out->total > 0.0 ? (out->energy + out->pressure) / out->total : 0.0;
}

/* The flow through the slices for a pressure difference @at_low at the bottom
 * of the way; returns the W of enthalpy from side 0 to side 1. */
static gdouble
flow_at (LrgAirLayers *self,
         Slice        *slices,
         guint         n,
         gdouble       width,
         gdouble       at_low,
         gboolean      keep)
{
	const gdouble c = _lrg_air_gas_get_discharge (self->gas);
	gdouble       drop = at_low;
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < n; i++)
	{
		const gdouble dy = slices[i].high - slices[i].low;
		const gdouble middle = drop - 0.5 * self->gravity * (slices[i].density[0] - slices[i].density[1]) * dy;
		const gdouble from = middle > 0.0 ? slices[i].density[0] : slices[i].density[1];
		gdouble       flow = 0.0;

		if (from > 0.0)
			flow = (middle > 0.0 ? 1.0 : -1.0) * c * width * dy * sqrt (2.0 * fabs (middle) * from);
		drop -= self->gravity * (slices[i].density[0] - slices[i].density[1]) * dy;
		if (keep)
			slices[i].flow = flow;
		sum += flow * slices[i].enthalpy[middle > 0.0 ? 0 : 1];
	}
	return sum;
}

/* Moves @kg kilograms from @from to @to, whose mixture and heat it has.  A
 * side that is no room is the outside or a tank: what goes there is counted in
 * the ledger.  @into: the room it comes into, so that what comes in finds the
 * height where it belongs. */
static void
carry (LrgAirLayers *self,
       Layer        *from,
       Layer        *to,
       gboolean      from_room,
       const Room   *into,
       gdouble       kg)
{
	const gboolean to_room = into != NULL;
	const Layer   *had = from;
	gdouble        energy;
	guint          s;

	/* What leaves is what was there, not what has just come in through another way:
	 * the flows of a part are all at once, and mass without its heat would warm
	 * what stays. */
	if (from_room)
		had = &g_array_index (self->before, Layer, from - &g_array_index (self->layers, Layer, 0));
	if (into != NULL && to != NULL && had->total > 0.0)
		to = layer_of (self, into, settles_at (self, into, (guint) (to - &g_array_index (self->layers, Layer, into->first)),
		                                       had->potential));

	if (!(kg > 0.0) || had->total <= 0.0)
		return;
	/* Only a layer of a room can run out.  The outside is as large as it likes,
	 * and what came out of a tank the gas has taken from it already: their
	 * cubic metre here says what the air is like, not how much there is. */
	if (from_room)
	{
		kg = MIN (kg, MOST_OUT * had->total);
		/* and what several ways take together is no more than there is */
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (kg * had->mass[s] > 0.9 * from->mass[s] * had->total)
				kg = 0.9 * from->mass[s] * had->total / had->mass[s];
		if (kg * had->enthalpy > 0.9 * from->energy)
			kg = 0.9 * from->energy / had->enthalpy;
	}
	energy = kg * had->enthalpy;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		const gdouble part = kg * had->mass[s] / had->total;

		if (from_room)
			from->mass[s] -= part;
		else
			self->lost_mass[s] -= part;
		if (to_room)
			to->mass[s] += part;
		else
			self->lost_mass[s] += part;
	}
	if (from_room)
		from->energy = MAX (from->energy - energy, 0.0);
	else
		self->lost_energy -= energy;
	if (to_room)
		to->energy += energy;
	else
		self->lost_energy += energy;
}

/* Heavy air over light air through a hatch, a stairwell or any other opening
 * that lies flat: 0.055 sqrt (g D^5 d rho / rho) each way (Epstein 1988, as
 * Cooper uses it and as LrgAirGas does for whole rooms), less where a flow
 * through it is on its way already.  Equal volumes change places, so the rooms
 * keep the mass the gas gave them.  Returns the W that went from side 0 to side 1. */
static gdouble
flat_exchange (LrgAirLayers       *self,
               Way                *known,
               const LrgAirSample *outside,
               gdouble             dt)
{
	const AirGasWay *way = &known->way;
	const gdouble    at = 0.5 * (way->low + way->high);
	Room            *room[2] = { side_of (self, way, 0), side_of (self, way, 1) };
	Layer            other[2];
	Layer           *side[2];
	gdouble          across;
	gdouble          pull;
	gdouble          flood;
	gdouble          middle;
	gdouble          kg;
	guint            above;
	guint            k;

	if (way->area <= 0.0 || (room[0] == NULL && room[1] == NULL))
		return 0.0;
	for (k = 0; k < 2; k++)
	{
		if (room[k] != NULL)
			side[k] = layer_of (self, room[k], layer_at (self, room[k], at));
		else
		{
			not_a_room (self, way, k, outside, at, &other[k]);
			side[k] = &other[k];
		}
	}
	/* which of them lies above the opening */
	above = (room[0] != NULL ? room[0]->height : at + 1.0) > (room[1] != NULL ? room[1]->height : at + 1.0) ? 0u : 1u;
	middle = 0.5 * (side[0]->potential + side[1]->potential);
	if (!(side[above]->potential > side[1u - above]->potential) || !(middle > 0.0))
		return 0.0;
	across = 2.0 * sqrt (way->area / G_PI);
	pull = self->gravity * (side[above]->potential - side[1u - above]->potential) * pow (across, 5.0);
	flood = 0.754 * 0.754 * pull / (2.0 * way->area * way->area);
	kg = middle * 0.055 * sqrt (pull / middle) * MAX (1.0 - fabs (way->net) / MAX (flood, SMALL), 0.0);
	if (!(kg > 0.0) || !isfinite (kg))
		return 0.0;
	/* the same both ways, also where one side has little */
	for (k = 0; k < 2 && dt > 0.0; k++)
		if (room[k] != NULL)
			kg = MIN (kg, MOST_OUT * side[k]->total / dt);
	for (k = 0; k < 2; k++)
		carry (self, side[k], side[1u - k], room[k] != NULL, room[1u - k], kg * dt);
	known->ab += kg;
	known->ba += kg;
	return kg * (side[0]->enthalpy - side[1]->enthalpy);
}

/* Both directions through a way at once are an exchange on top of the net.  When a
 * layer has less than its slice would take in @dt, the exchange gets smaller and
 * not only what comes out of that layer: the net heat is what the gas moved, and a room
 * that gives less than it gets would fill up. */
static void
slow_exchange (Slice    *slices,
               guint     n,
               gboolean  first_room,
               gboolean  second_room,
               gdouble   dt)
{
	const gboolean is_room[2] = { first_room, second_room };
	gdouble        sum[2] = { 0.0, 0.0 };
	gdouble        share = 1.0;
	gdouble        scale[2];
	guint          less;
	guint          i;

	for (i = 0; i < n; i++)
	{
		const guint   from = slices[i].flow > 0.0 ? 0u : 1u;
		const gdouble kg = fabs (slices[i].flow) * dt;

		sum[from] += fabs (slices[i].flow) * slices[i].enthalpy[from];
		if (is_room[from] && kg > MOST_OUT * slices[i].side[from]->total)
			share = MIN (share, MOST_OUT * slices[i].side[from]->total / kg);
	}
	less = sum[0] < sum[1] ? 0u : 1u;
	if (share >= 1.0 || !(sum[less] > 0.0))
		return;
	scale[less] = share;
	scale[1u - less] = (sum[1u - less] - (1.0 - share) * sum[less]) / sum[1u - less];
	for (i = 0; i < n; i++)
		slices[i].flow *= scale[slices[i].flow > 0.0 ? 0 : 1];
}

/* What the gas moved through one way, over the height it goes through. */
static void
through_way (LrgAirLayers       *self,
             Way                *known,
             const LrgAirSample *outside,
             gdouble             dt)
{
	const AirGasWay *way = &known->way;
	Room    *room[2] = { side_of (self, way, 0), side_of (self, way, 1) };
	Layer    other[2];
	Slice    slices[SLICES + 2u];
	gdouble  edge[2u * (MOST_LAYERS + 1u) + 4u];
	gdouble  low = way->low;
	gdouble  high = way->high;
	gdouble  width;
	gdouble  most;
	gdouble  least;
	gdouble  heat = way->heat;
	guint    n = 0;
	guint    side;
	guint    i;
	guint    k;

	known->ab = known->ba = 0.0;
	known->neutral = 0.5 * (way->low + way->high);
	if (room[0] == NULL && room[1] == NULL)
		return;
	/* one that lies flat lets heavy air down and light air up, whatever the
	 * pressure says */
	if (way->kind != AIR_WAY_FAN && way->kind != AIR_WAY_TANK && way->high - way->low < 0.5 * sqrt (way->area))
		heat -= flat_exchange (self, known, outside, dt);
	if (!isfinite (heat) || !isfinite (way->net) || (heat == 0.0 && way->net == 0.0))
		return;
	for (side = 0; side < 2; side++)
		if (room[side] != NULL)
		{
			low = MAX (low, layer_of (self, room[side], 0)->low);
			high = MIN (high, layer_of (self, room[side], room[side]->n - 1u)->high);
		}
	if (!(high > low) || way->kind == AIR_WAY_FAN || way->kind == AIR_WAY_TANK)
	{
		/* a fan or a tank: all of it at one height on each side, and those of a
		 * duct that draws from a cellar floor and ends over the roof are far apart */
		const gboolean point = way->kind == AIR_WAY_FAN || way->kind == AIR_WAY_TANK;
		const gdouble  middle = 0.5 * (way->low + way->high);
		const guint    a = way->net > 0.0 ? 0u : 1u;
		Layer         *from;
		Layer         *to;
		gdouble        net = way->net;

		for (side = 0; side < 2; side++)
			if (room[side] == NULL)
				not_a_room (self, way, side, outside, point ? way->end[side] : middle, &other[side]);
		from = room[a] != NULL ? layer_of (self, room[a], layer_at (self, room[a], point ? way->end[a] : middle)) : &other[a];
		to = room[1u - a] != NULL ? layer_of (self, room[1u - a], layer_at (self, room[1u - a], point ? way->end[1u - a] : middle))
		                          : &other[1u - a];
		/* a tank has given its kilograms already; what else is drawn is a volume */
		if (way->kind != AIR_WAY_TANK && (heat > 0.0) == (net > 0.0) && from->enthalpy > 0.0)
			net = heat / from->enthalpy;
		carry (self, from, to, room[a] != NULL, room[1u - a], fabs (net) * dt);
		if (net > 0.0)
			known->ab = net;
		else
			known->ba = -net;
		return;
	}

	/* the heights where a layer of either side begins or ends */
	edge[n++] = low;
	for (side = 0; side < 2; side++)
		for (i = 0; room[side] != NULL && i < room[side]->n; i++)
		{
			const gdouble at = layer_of (self, room[side], i)->high;

			if (at > low + 1e-6 && at < high - 1e-6 && n < G_N_ELEMENTS (edge) - 1u)
				edge[n++] = at;
		}
	edge[n++] = high;
	/* in order, and no more than SLICES of them */
	for (i = 1; i < n; i++)
		for (k = i; k > 0 && edge[k] < edge[k - 1u]; k--)
		{
			gdouble swap = edge[k];

			edge[k] = edge[k - 1u];
			edge[k - 1u] = swap;
		}
	if (n > SLICES + 1u)
	{
		/* keep the ends and thin out the middle */
		guint keep = 1;

		for (i = 1; i + 1u < n; i++)
			if ((i * SLICES) % (n - 1u) < SLICES)
				edge[keep++] = edge[i];
		edge[keep++] = edge[n - 1u];
		n = keep;
	}
	/* a side that is no room is the air outside or a tank, which is the same
	 * over the height of one opening */
	for (side = 0; side < 2; side++)
		if (room[side] == NULL)
			not_a_room (self, way, side, outside, 0.5 * (low + high), &other[side]);
	for (i = 0; i + 1u < n; i++)
	{
		const gdouble middle = 0.5 * (edge[i] + edge[i + 1u]);

		slices[i].low = edge[i];
		slices[i].high = edge[i + 1u];
		for (side = 0; side < 2; side++)
		{
			if (room[side] != NULL)
				slices[i].side[side] = layer_of (self, room[side], layer_at (self, room[side], middle));
			else
				slices[i].side[side] = &other[side];
			slices[i].density[side] = slices[i].side[side]->density;
			slices[i].enthalpy[side] = slices[i].side[side]->enthalpy;
		}
	}
	n--;
	if (n == 0)
		return;
	width = way->area / (way->high - way->low);

	/* The pressure at the bottom of the way with which as much enthalpy goes through
	 * as in the gas.  Not as many kilograms: the pressure of a room is its energy, and
	 * where cool air leaves at the floor instead of the mean of the room, more of it
	 * has to go for the same pressure.
	 * It lies within the head over the height of the way and whatever the net
	 * itself needs through the whole of it: (net / (C A))^2 / (2 rho). */
	{
		const gdouble area = MAX (way->area, SMALL);
		const gdouble thin = MAX (slices[0].density[0], slices[0].density[1]);
		const gdouble need = way->net / (_lrg_air_gas_get_discharge (self->gas) * area);

		most = 1.0 + self->gravity * (high - low) * (thin + 1.0) + need * need / (2.0 * MAX (thin, 1e-3));
	}
	for (i = 0; i < 12; i++)
	{
		if (flow_at (self, slices, n, width, most, FALSE) >= heat && flow_at (self, slices, n, width, -most, FALSE) <= heat)
			break;
		most *= 4.0;
	}
	least = -most;
	for (i = 0; i < BISECT; i++)
	{
		const gdouble middle = 0.5 * (least + most);

		if (flow_at (self, slices, n, width, middle, FALSE) < heat)
			least = middle;
		else
			most = middle;
	}
	/* A millionth of a pascal is still grams a second through a gate, which add up in
	 * a long step: what is missing goes with all of them. */
	heat -= flow_at (self, slices, n, width, 0.5 * (least + most), TRUE);
	for (i = 0; i < n; i++)
	{
		const gdouble holds = slices[i].enthalpy[slices[i].flow > 0.0 ? 0 : 1];

		if (holds > 0.0)
			slices[i].flow += heat / holds * (slices[i].high - slices[i].low) / (high - low);
	}
	slow_exchange (slices, n, room[0] != NULL, room[1] != NULL, dt);
	for (i = 0; i < n; i++)
	{
		const guint from = slices[i].flow > 0.0 ? 0u : 1u;

		carry (self, slices[i].side[from], slices[i].side[1u - from], room[from] != NULL, room[1u - from],
		       fabs (slices[i].flow) * dt);
		if (slices[i].flow > 0.0)
			known->ab += slices[i].flow;
		else
			known->ba -= slices[i].flow;
		/* where it turns round, between the middles of two slices */
		if (i > 0 && (slices[i].flow > 0.0) != (slices[i - 1u].flow > 0.0))
			known->neutral = 0.5 * (slices[i].low + slices[i].high + slices[i - 1u].low + slices[i - 1u].high) * 0.5;
	}
}

/* ==========================================================================
 * Inside a room
 * ========================================================================== */

/* Pressure that is not in balance moves mass from layer to layer, which carries
 * what they hold with it: as much as it takes for p_i - p_(i+1) to be the weight
 * between their middles.
 *
 * Energy E that comes into a layer of volume V raises its pressure by
 * (gamma - 1) E / V, so what has to go through the boundaries is the solution of a
 * tridiagonal system.  All of them are found at once: from one pair to the next a
 * draught that goes in at the floor of a room and out under its ceiling would
 * never get through, and the pressure of a room with a fire in it stood
 * thousands of pascal out of balance from floor to ceiling.
 *
 * What moves has the enthalpy of its layer at the pressure that this leaves there.
 * The air that came in at one height pressed that layer together and made it warmer
 * for the time being: air that left it as warm as that would take heat along which the
 * layer does not have once it is in balance, and a draught would heat one height of
 * a room by cooling another. */
static void
balance_room (LrgAirLayers *self,
              Room         *room)
{
	gdouble flow[MOST_LAYERS];       /* J up through the top of each */
	gdouble up[MOST_LAYERS];
	gdouble gives[MOST_LAYERS];      /* Pa of a joule */
	gdouble holds[MOST_LAYERS];      /* J of enthalpy at the pressure it comes to */
	gdouble has[MOST_LAYERS];        /* and J of energy that is in it */
	gdouble mass[MOST_LAYERS][LRG_AIR_N_SPECIES];
	guint   sweep;
	guint   i;
	guint   s;

	for (sweep = 0; sweep < SWEEPS; sweep++)
	{
		gdouble worst = 0.0;

		for (i = 0; i < room->n; i++)
		{
			const Layer *layer = layer_of (self, room, i);

			if (layer->total <= 0.0 || layer->pressure <= 0.0 || layer->energy <= 0.0 || layer->volume <= 0.0)
				return;
			gives[i] = layer->pressure / layer->energy;
		}
		for (i = 0; i + 1u < room->n; i++)
		{
			const Layer  *a = layer_of (self, room, i);
			const Layer  *b = layer_of (self, room, i + 1u);
			const gdouble apart = 0.5 * (b->high + b->low) - 0.5 * (a->high + a->low);
			const gdouble weight = self->gravity * 0.5 * (a->density + b->density) * apart;
			const gdouble drop = a->pressure - b->pressure - weight;
			gdouble       d = gives[i] + gives[i + 1u];
			gdouble       r = drop;

			worst = MAX (worst, fabs (drop));
			if (i > 0)
			{
				d -= gives[i] * up[i - 1u];
				r += gives[i] * flow[i - 1u];
			}
			up[i] = gives[i + 1u] / d;
			flow[i] = r / d;
		}
		/* a room that stands still costs the look and no more */
		if (!(worst >= STEADY))
			return;
		for (i = room->n - 1u; i-- > 0;)
		{
			if (i + 2u < room->n)
				flow[i] += up[i] * flow[i + 1u];
		}
		for (i = 0; i < room->n; i++)
		{
			const Layer  *layer = layer_of (self, room, i);
			const gdouble in = i > 0 ? flow[i - 1u] : 0.0;
			const gdouble out = i + 1u < room->n ? flow[i] : 0.0;

			memcpy (mass[i], layer->mass, sizeof mass[i]);
			has[i] = layer->energy;
			holds[i] = layer->energy + MAX (layer->pressure + gives[i] * (in - out), 0.0) * layer->volume;
		}
		for (i = 0; i + 1u < room->n; i++)
		{
			Layer *a = layer_of (self, room, i);
			Layer *b = layer_of (self, room, i + 1u);
			const guint    from = flow[i] > 0.0 ? i : i + 1u;
			/* what it gives is enthalpy, both ways perhaps, and what it has is energy */
			const gboolean both = from > 0 && from + 1u < room->n && flow[from - 1u] < 0.0 && flow[from] > 0.0;
			const gdouble  most = MIN ((both ? 0.45 : 0.9) * has[from] / holds[from], 0.4);
			const gdouble  share = MIN (fabs (flow[i]) / holds[from], most) * (flow[i] > 0.0 ? 1.0 : -1.0);

			if (!(holds[from] > 0.0))
				continue;
			/* all of it at once: what a layer gives is what it had, not what the
			 * last pair has just put into it */
			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			{
				a->mass[s] -= share * mass[from][s];
				b->mass[s] += share * mass[from][s];
			}
			a->energy = MAX (a->energy - share * holds[from], 0.0);
			b->energy = MAX (b->energy + share * holds[from], 0.0);
		}
		for (i = 0; i < room->n; i++)
			settle_layer (layer_of (self, room, i), room->pressure);
	}
}

/* Heavy air over light air changes places.  Two layers that lie the wrong way
 * round exchange equal volumes at the speed of a gravity current,
 * 0.5 sqrt (g' h) (Benjamin 1968, Turner 1979), where g' is of the two of them
 * and h the thinner one.  Whatever is still the wrong way round then goes on
 * with the next pair in the next step, so that gas which is let out high sinks
 * from layer to layer and takes air with it on the way (entrainment), and gas
 * that is lighter than air climbs the same way to the ceiling.  Equal volumes
 * change places, so nothing is lost. */
static void
overturn_room (LrgAirLayers *self,
               Room         *room,
               gdouble       dt)
{
	guint j;

	for (j = room->n; j-- > 1u;)
	{
		Layer        *b = layer_of (self, room, j);
		Layer        *a = layer_of (self, room, j - 1u);
		const gdouble middle = 0.5 * (a->potential + b->potential);
		const gdouble thick = MIN (a->high - a->low, b->high - b->low);
		gdouble       speed;
		gdouble       area;
		gdouble       give;

		if (!(b->potential > a->potential) || !(middle > 0.0) || !(thick > 0.0))
			continue;
		speed = FRONT * sqrt (self->gravity * (b->potential - a->potential) / middle * thick);
		area = MIN (a->volume, b->volume) / thick;
		/* the volume that changes places in this step */
		give = MIN (speed * area * dt, MIN (a->volume, b->volume));
		swap_shares (a, b, give / MAX (a->volume, SMALL), give / MAX (b->volume, SMALL));
		settle_in (room, a);
		settle_in (room, b);
	}
}

/* Diffusion, and what is stirred up.  A storm mixes more in one part than half of what
 * two layers differ by, which takes several passes. */
static void
mix_room (LrgAirLayers *self,
          Room         *room,
          gdouble       dt)
{
	const gdouble spread = DIFFUSION + MAX (self->mixing, 0.0) + (room->stir_left > 0.0 ? room->stir : 0.0);
	gdouble       share[MOST_LAYERS];
	gdouble       most = 0.0;
	guint         passes;
	guint         i;
	guint         s;

	for (i = 0; i + 1u < room->n; i++)
	{
		const Layer  *a = layer_of (self, room, i);
		const Layer  *b = layer_of (self, room, i + 1u);
		const gdouble thick = MAX (0.5 * (a->high - a->low + b->high - b->low), SMALL);
		const gdouble area = MIN (a->volume, b->volume) / thick;

		share[i] = spread * area / thick * dt / MAX (MIN (a->volume, b->volume), SMALL);
		most = MAX (most, share[i]);
	}
	passes = (guint) ceil (CLAMP (2.0 * most, 1.0, (gdouble) MOST_PASSES));
	while (passes-- > 0)
		for (i = 0; i + 1u < room->n; i++)
		{
			Layer        *a = layer_of (self, room, i);
			Layer        *b = layer_of (self, room, i + 1u);
			const gdouble now = MIN (share[i], 0.5);
			guint         k;

			share[i] -= now;
			/* with what the other pairs have given them */
			for (k = i; k <= i + 1u; k++)
			{
				Layer *layer = layer_of (self, room, k);

				for (layer->total = 0.0, s = 0; s < LRG_AIR_N_SPECIES; s++)
					layer->total += layer->mass[s];
				if (layer->total > 0.0)
					layer->enthalpy = (layer->energy + (room->mean + layer->above) * layer->volume) / layer->total;
			}
			mix_pair (a, b, now);
		}
	for (i = 0; i < room->n; i++)
		settle_in (room, layer_of (self, room, i));
	room->stir_left = MAX (room->stir_left - dt, 0.0);
}

/* ==========================================================================
 * Flames that run through a layer
 * ========================================================================== */

static void
read_layer (const Layer  *layer,
            guint         room,
            LrgAirSample *out)
{
	guint s;

	memset (out, 0, sizeof *out);
	out->room = room;
	out->pressure = layer->pressure;
	out->temperature = (gfloat) layer->temperature;
	out->density = (gfloat) layer->density;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		out->content[s] = (gfloat) (layer->volume > 0.0 ? layer->mass[s] / layer->volume : 0.0);
}

/* Whether a flame can go through a layer. */
static gboolean
can_burn (const Layer *layer,
          guint        room)
{
	LrgAirSample air;
	gboolean     rich;

	read_layer (layer, room, &air);
	return lrg_air_sample_get_flammability (&air, &rich) >= 1.0 && !rich;
}

/* How much of a ball of radius @r around the height @at lies between @low and
 * @high: pi integral (r^2 - u^2) du. */
static gdouble
ball_in_slab (gdouble r,
              gdouble at,
              gdouble low,
              gdouble high)
{
	const gdouble a = MAX (low - at, -r);
	const gdouble b = MIN (high - at, r);

	if (!(b > a) || !(r > 0.0))
		return 0.0;
	return G_PI * ((r * r * b - b * b * b / 3.0) - (r * r * a - a * a * a / 3.0));
}

/* The flame of lrg_air_layers_ignite(): a ball that grows at the speed of the
 * mixture it goes through, 7.5 times as fast as the flame itself because what
 * burns blows up (as LrgAirGas has it).  It catches every layer beside the ones
 * it has that can burn, and goes on through those until their fuel or their
 * oxygen is gone, whatever burning them does to the mixture that is left: the
 * front meets the gas that is still there, which a layer cannot tell apart from
 * what is behind it.  What it burns stays in the layer it was in. */
static void
burn_room (LrgAirLayers *self,
           Room         *room,
           gdouble       dt)
{
	gdouble burnt = 0.0;
	gdouble speed;
	gdouble radius;
	guint   i;

	if (room->flame < 0.0 || room->n == 0)
		return;
	room->burn_from = MIN (room->burn_from, room->n - 1u);
	room->burn_to = CLAMP (room->burn_to, room->burn_from, room->n - 1u);
	/* what it reaches next */
	while (room->burn_from > 0 && can_burn (layer_of (self, room, room->burn_from - 1u), room->room))
		room->burn_from--;
	while (room->burn_to + 1u < room->n && can_burn (layer_of (self, room, room->burn_to + 1u), room->room))
		room->burn_to++;
	speed = 7.5 * _lrg_air_flame_speed (layer_of (self, room, room->burn_from)->mass);
	if (!(speed > 0.0))
		speed = 7.5 * _lrg_air_flame_speed (layer_of (self, room, room->burn_to)->mass);
	if (!(speed > 0.0))
		speed = 3.0;
	radius = room->flame + speed * dt;
	for (i = room->burn_from; i <= room->burn_to; i++)
	{
		Layer        *layer = layer_of (self, room, i);
		const gdouble before = ball_in_slab (room->flame, room->flame_at, layer->low, layer->high);
		const gdouble now = ball_in_slab (radius, room->flame_at, layer->low, layer->high);
		gdouble       mass[LRG_AIR_N_SPECIES];
		gdouble       energy;
		gdouble       part;

		if (layer->volume <= 0.0 || !(now > before))
			continue;
		/* of what the ball has not reached yet */
		part = (now - before) / MAX (layer->volume - MIN (before, layer->volume), SMALL);
		memcpy (mass, layer->mass, sizeof mass);
		energy = layer->energy;
		burnt += _lrg_air_burn_mixture (layer->mass, &layer->energy, CLAMP (part, 0.0, 1.0));
		_lrg_air_gas_burnt_in (self->gas, mass, energy, layer->mass, layer->energy);
		settle_layer (layer, room->pressure);
	}
	room->burn_low = layer_of (self, room, room->burn_from)->low;
	room->burn_high = layer_of (self, room, room->burn_to)->high;
	room->flame = radius;
	/* when it has been through the room, or there is nothing left to burn */
	if (radius > 2.0 * pow (MAX (room->volume, SMALL), 1.0 / 3.0) + (room->burn_high - room->burn_low)
	    || (burnt <= 0.0 && radius > 0.25))
		room->flame = -1.0;
}

gboolean
lrg_air_layers_ignite (LrgAirLayers *self,
                       guint         room,
                       gdouble       height)
{
	Room *found;
	guint at;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self) && isfinite (height), FALSE);

	found = room_of (self, room);
	if (found == NULL || found->n == 0)
		return FALSE;
	at = layer_at (self, found, height);
	if (at >= found->n || !can_burn (layer_of (self, found, at), room))
		return FALSE;
	if (found->flame < 0.0)
	{
		found->flame = 0.0;
		found->flame_at = height;
		found->burn_from = found->burn_to = at;
		found->burn_low = layer_of (self, found, at)->low;
		found->burn_high = layer_of (self, found, at)->high;
	}
	return TRUE;
}

gboolean
lrg_air_layers_get_burning (LrgAirLayers *self,
                            guint         room,
                            gdouble      *out_low,
                            gdouble      *out_high)
{
	const Room *found;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self), FALSE);

	found = room_of (self, room);
	if (out_low != NULL)
		*out_low = found != NULL ? found->burn_low : 0.0;
	if (out_high != NULL)
		*out_high = found != NULL ? found->burn_high : 0.0;
	return found != NULL && found->flame >= 0.0;
}

/* ==========================================================================
 * The step
 * ========================================================================== */

static void
read_rooms (LrgAirLayers *self)
{
	guint i;

	for (i = 0; i < self->rooms->len; i++)
	{
		Room        *room = &g_array_index (self->rooms, Room, i);
		LrgAirSample air;

		if (lrg_air_gas_get_room (self->gas, room->room, &air) && air.pressure > 0.0)
			room->pressure = air.pressure;
	}
}

static void
write_room (LrgAirLayers *self,
            const Room   *room)
{
	gdouble mass[LRG_AIR_N_SPECIES];
	gdouble energy;

	room_total (self, room, mass, &energy);
	_lrg_air_gas_set_room_state (self->gas, room->room, mass, energy);
}

static void
write_rooms (LrgAirLayers *self)
{
	guint i;

	for (i = 0; i < self->rooms->len; i++)
		write_room (self, &g_array_index (self->rooms, Room, i));
}

static void
one_part (LrgAirLayers *self,
          gdouble       dt,
          gdouble       share,      /* of what the rooms were given that comes now */
          gboolean      later,
          gdouble       given)      /* s in which that came */
{
	LrgAirSample outside;
	guint        i;

	lrg_air_gas_get_outside (self->gas, &outside);
	read_rooms (self);
	for (i = 0; share > 0.0 && i < self->rooms->len; i++)
		if (!g_array_index (self->rooms, Room, i).rushed)
			take_given (self, &g_array_index (self->rooms, Room, i), share, later, given);
	g_array_set_size (self->before, 0);
	g_array_append_vals (self->before, self->layers->data, self->layers->len);
	for (i = 0; i < self->ways->len; i++)
		through_way (self, &g_array_index (self->ways, Way, i), &outside, dt);
	/* what is blown in through a way stirs the room it comes into: the whole
	 * of the kinetic energy of that jet becomes turbulence of the size of the
	 * opening.  Only what a fan, the wind or a pressure difference drives
	 * through counts, which is the net: the exchange that the weight of the
	 * air itself drives is a gravity current that lies down where it belongs
	 * instead of mixing the room (that is what keeps the rooms of Brown and
	 * Solvason's doorway apart). */
	for (i = 0; i < self->ways->len; i++)
	{
		const Way *way = &g_array_index (self->ways, Way, i);
		guint      side;

		for (side = 0; side < 2; side++)
		{
			Room        *into = room_of (self, way->way.room[side]);
			const gdouble kg = side == 0 ? MAX (-way->way.net, 0.0) : MAX (way->way.net, 0.0);
			const Layer *layer;
			gdouble      speed;

			if (into == NULL || !(kg > 0.0) || !(way->way.area > 0.0))
				continue;
			layer = layer_of (self, into, layer_at (self, into, 0.5 * (way->way.low + way->way.high)));
			if (!(layer->density > 0.0))
				continue;
			speed = kg / (layer->density * way->way.area);
			churn (self, into, 0.5 * kg * speed * speed, sqrt (way->way.area), layer->density);
		}
	}
	for (i = 0; i < self->rooms->len; i++)
	{
		Room *room = &g_array_index (self->rooms, Room, i);
		guint k;

		if (room->rushed)
			continue;
		for (k = 0; k < room->n; k++)
			settle_layer (layer_of (self, room, k), room->pressure);
		balance_room (self, room);
		find_mean (self, room, TRUE);
		overturn_room (self, room, dt);
		mix_room (self, room, dt);
		burn_room (self, room, dt);
		if (room->flame >= 0.0)
			find_mean (self, room, FALSE);
	}
}

void
lrg_air_layers_take_from_gas (LrgAirLayers *self)
{
	gdouble had[LRG_AIR_N_SPECIES];
	gdouble has[LRG_AIR_N_SPECIES];
	gdouble was;
	gdouble now;
	guint   i;
	guint   s;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self));

	sum_layers (self->layers, had, &was);
	for (i = 0; i < self->rooms->len; i++)
	{
		Room *room = &g_array_index (self->rooms, Room, i);

		room->pressure = room->pressure > 0.0 ? room->pressure : 101325.0;
		follow_liquid (self, room);
		forget_given (self, room);
		match_gas (self, room);
	}
	/* what a saved game or a host put there is no loss of ours */
	sum_layers (self->layers, has, &now);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		self->lost_mass[s] += had[s] - has[s];
	self->lost_energy += was - now;
}

/* The s that a part of a step may take for what goes through the rooms.  Where
 * much air rushes through a small room a layer could not give in one part what
 * leaves it, and what comes in instead would pile up.  When a step of @whole
 * seconds begins (@begin), a room whose air changes so often that nobody could
 * follow it is @rushed: such a draught has mixed it anyway, and it is as the
 * gas has it. */
static gdouble
longest_part (LrgAirLayers *self,
              gdouble       whole,
              gboolean      begin)
{
	gdouble longest = G_MAXDOUBLE;
	guint   i;
	guint   k;

	for (i = 0; i < self->rooms->len; i++)
	{
		Room *room = &g_array_index (self->rooms, Room, i);

		room->in = room->out = 0.0;
	}
	for (i = 0; i < self->ways->len; i++)
	{
		const AirGasWay *way = &g_array_index (self->ways, Way, i).way;

		for (k = 0; k < 2; k++)
		{
			Room         *room = side_of (self, way, k);
			const gdouble away = k == 0 ? way->net : -way->net;
			gdouble       both = 0.0;

			if (room == NULL || !isfinite (away))
				continue;
			/* a doorway that air goes through both ways empties a room too: as much as
			 * it did in the last part */
			if (whole > LONGEST)
				both = MIN (g_array_index (self->ways, Way, i).ab, g_array_index (self->ways, Way, i).ba);
			room->out += MAX (away, 0.0) + both;
			room->in += MAX (-away, 0.0) + both;
		}
	}
	for (i = 0; i < self->rooms->len; i++)
	{
		Room         *room = &g_array_index (self->rooms, Room, i);
		const gdouble through = MAX (room->in, room->out);
		gdouble       air = 0.0;

		for (k = 0; k < room->n; k++)
			air += layer_of (self, room, k)->total;
		if (begin && whole > LONGEST && through * whole > MOST_RUSHING * MOST_THROUGH * air)
		{
			gdouble mass[LRG_AIR_N_SPECIES];
			gdouble energy;
			gdouble volume;
			gdouble height;
			gdouble now = 0.0;

			/* or had it next to nothing before, and has now? */
			if (_lrg_air_gas_get_room_state (self->gas, room->room, mass, &energy, &volume, &height))
				for (k = 0; k < LRG_AIR_N_SPECIES; k++)
					now += mass[k];
			if (through * whole > MOST_RUSHING * MOST_THROUGH * now)
			{
				room->rushed = TRUE;
				continue;
			}
		}
		if (through > 0.0)
			longest = MIN (longest, MOST_THROUGH * air / through);
	}
	return longest;
}

/* Gives the rooms whose air changed too often the air that the gas has for them: what
 * that is more or less than their layers had is what went through them. */
static void
rush_through (LrgAirLayers *self)
{
	guint i;
	guint s;

	for (i = 0; i < self->rooms->len; i++)
	{
		Room   *room = &g_array_index (self->rooms, Room, i);
		gdouble had[LRG_AIR_N_SPECIES];
		gdouble has[LRG_AIR_N_SPECIES];
		gdouble was;
		gdouble now;

		if (!room->rushed)
			continue;
		room_total (self, room, had, &was);
		fill_from_gas (self, room);
		room_total (self, room, has, &now);
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			self->lost_mass[s] += had[s] - has[s];
		self->lost_energy += was - now;
		room->n_hot = 0;
	}
}

void
lrg_air_layers_step (LrgAirLayers *self,
                     gdouble       dt)
{
	const gdouble  whole = MIN (dt, LRG_AIR_GAS_LONGEST_STEP);
	const gboolean later = whole > LONGEST;
	gdouble        share = 1.0;
	guint          i;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));

	(void) _lrg_air_gas_get_ways (self->gas, self->raw);
	g_array_set_size (self->ways, 0);
	for (i = 0; i < self->raw->len; i++)
	{
		Way fresh;

		memset (&fresh, 0, sizeof fresh);
		fresh.way = g_array_index (self->raw, AirGasWay, i);
		fresh.neutral = 0.5 * (fresh.way.low + fresh.way.high);
		g_array_append_val (self->ways, fresh);
	}
	self->gravity = _lrg_air_gas_get_gravity (self->gas);
	if (self->rooms->len == 0)
		return;
	for (i = 0; i < self->rooms->len; i++)
		g_array_index (self->rooms, Room, i).rushed = FALSE;
	dt = whole;
	(void) longest_part (self, whole, TRUE);
	for (i = 0; i < self->rooms->len; i++)
	{
		Room *room = &g_array_index (self->rooms, Room, i);

		follow_liquid (self, room);
		collect_given (self, room, later && !room->rushed);
	}
	read_rooms (self);
	rush_through (self);
	if (dt <= 0.0)
	{
		one_part (self, 0.0, 1.0, FALSE, 0.0);
		write_rooms (self);
		return;
	}
	while (dt > 1e-9)
	{
		/* the first part finds out what goes both ways through the doors */
		const gdouble calm = dt < whole ? CLAMP (whole / MOST_PARTS, LONGEST, LONGEST_CALM) : LONGEST;
		gdouble       longest = longest_part (self, whole, FALSE);
		gdouble       step;

		/* a part longer than usual is one in which little goes through */
		if (longest > LONGEST)
			longest = MAX (longest * FEW, LONGEST);
		step = MIN (dt, MIN (calm, MAX (longest, whole / (later ? MOST_RUSHING : MOST_PARTS))));

		/* a flame goes through a room in a tenth of a second */
		for (i = 0; i < self->rooms->len; i++)
			if (g_array_index (self->rooms, Room, i).flame >= 0.0)
				step = MIN (step, 0.005);
		if (later)
			share = step / whole;
		one_part (self, step, share, later, later ? step : whole);
		if (!later)
			share = 0.0;
		dt -= step;
	}
	for (i = 0; i < self->rooms->len; i++)
		g_array_index (self->rooms, Room, i).n_hot = 0;
	write_rooms (self);
}

/* ==========================================================================
 * Reading and changing
 * ========================================================================== */

LrgAirGas *
lrg_air_layers_get_gas (LrgAirLayers *self)
{
	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self), NULL);
	return self->gas;
}

guint
lrg_air_layers_get_n_layers (LrgAirLayers *self,
                             guint         room)
{
	const Room *found;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self), 0);
	found = room_of (self, room);
	return found != NULL ? found->n : 0;
}

gboolean
lrg_air_layers_get_layer (LrgAirLayers *self,
                          guint         room,
                          guint         index,
                          LrgAirSample *out_air,
                          gdouble      *out_low,
                          gdouble      *out_high,
                          gdouble      *out_volume)
{
	const Room  *found;
	const Layer *layer;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self), FALSE);
	found = room_of (self, room);
	if (found == NULL || index >= found->n)
		return FALSE;
	layer = layer_of (self, found, index);
	if (out_air != NULL)
		read_layer (layer, room, out_air);
	if (out_low != NULL)
		*out_low = layer->low;
	if (out_high != NULL)
		*out_high = layer->high;
	if (out_volume != NULL)
		*out_volume = layer->volume;
	return TRUE;
}

/* Between the middles of the layers above and below a height. */
static void
read_between (LrgAirLayers *self,
              const Room   *room,
              gdouble       height,
              LrgAirSample *out)
{
	const guint  at = layer_at (self, room, height);
	const Layer *here = layer_of (self, room, at);
	const Layer *there = here;
	gdouble      middle = 0.5 * (here->low + here->high);
	gdouble      part = 0.0;
	LrgAirSample other;
	guint        s;

	read_layer (here, room->room, out);
	if (height < middle && at > 0)
		there = layer_of (self, room, at - 1u);
	else if (height > middle && at + 1u < room->n)
		there = layer_of (self, room, at + 1u);
	if (there != here)
	{
		const gdouble to = 0.5 * (there->low + there->high);

		part = CLAMP (fabs (height - middle) / MAX (fabs (to - middle), SMALL), 0.0, 1.0) * 0.5;
	}
	if (part <= 0.0)
		return;
	read_layer (there, room->room, &other);
	out->temperature += (gfloat) part * (other.temperature - out->temperature);
	out->pressure += part * (other.pressure - out->pressure);
	out->density = 0.0f;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		out->content[s] += (gfloat) part * (other.content[s] - out->content[s]);
		out->density += out->content[s];
	}
}

gboolean
lrg_air_layers_get_at (LrgAirLayers *self,
                       guint         room,
                       gdouble       height,
                       LrgAirSample *out_air)
{
	const Room *found;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self) && out_air != NULL, FALSE);
	found = room_of (self, room);
	if (found == NULL || found->n == 0 || !isfinite (height))
		return FALSE;
	read_between (self, found, height, out_air);
	return TRUE;
}

gboolean
lrg_air_layers_sample (LrgAirLayers *self,
                       const gfloat *point,
                       LrgAirSample *out_air)
{
	guint room;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self) && point != NULL && out_air != NULL, FALSE);
	if (self->snap == NULL || !isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
		return FALSE;
	room = lrg_air_snapshot_get_room_at (self->snap, point);
	return room != 0 && lrg_air_layers_get_at (self, room, (gdouble) point[1], out_air);
}

gdouble
lrg_air_layers_release (LrgAirLayers  *self,
                        guint          room,
                        gdouble        height,
                        LrgAirSpecies  species,
                        gdouble        mass,
                        gdouble        temperature)
{
	Room   *found;
	Layer  *layer;
	gdouble before;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self) && (guint) species < LRG_AIR_N_SPECIES, 0.0);
	g_return_val_if_fail (isfinite (mass) && isfinite (height)
	                      && (mass <= 0.0 || (temperature > 0.0 && isfinite (temperature))), 0.0);

	found = room_of (self, room);
	if (found == NULL || found->n == 0)
		return 0.0;
	layer = layer_of (self, found, layer_at (self, found, height));
	/* what comes in rises or sinks to the height where it belongs; what is
	 * taken away is taken where it was */
	if (mass > 0.0)
	{
		const gdouble potential = parcel_potential (found, species, temperature);

		if (potential > 0.0)
			layer = layer_of (self, found, settles_at (self, found, layer_at (self, found, height), potential));
	}
	before = layer->mass[species];
	if (mass < 0.0)
	{
		mass = MAX (mass, -before);
		temperature = layer->temperature;
	}
	layer->mass[species] = MAX (before + mass, 0.0);
	layer->energy += (layer->mass[species] - before) * _lrg_air_species_energy (species, MIN (temperature, HOTTEST));
	/* soot is no gas and lies where it is, unless heat that is given at the same
	 * height takes it along in the next step */
	if (mass > 0.0 && _lrg_air_species_molar (species) <= 0.0)
	{
		gdouble with[LRG_AIR_N_SPECIES] = { 0.0 };

		with[species] = layer->mass[species] - before;
		let_rise (found, height, with, with[species] * _lrg_air_species_energy (species, MIN (temperature, HOTTEST)));
	}
	settle_layer (layer, found->pressure);
	/* the gas is told at once, so that its pressure knows of it */
	write_room (self, found);
	return layer->mass[species] - before;
}

void
lrg_air_layers_heat (LrgAirLayers *self,
                     guint         room,
                     gdouble       height,
                     gdouble       joules)
{
	Room   *found;
	Layer  *layer;
	gdouble least;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self) && isfinite (joules) && isfinite (height));

	found = room_of (self, room);
	if (found == NULL || found->n == 0)
		return;
	layer = layer_of (self, found, layer_at (self, found, height));
	/* cold is held at 50 K, as the gas holds it */
	least = MIN (0.0, layer->energy * (50.0 / MAX (layer->temperature, 50.0) - 1.0));
	joules = MAX (joules, least);
	layer->energy = MAX (layer->energy + joules, 0.0);
	if (joules != 0.0)
		let_rise (found, height, NULL, joules);
	settle_layer (layer, found->pressure);
	write_room (self, found);
}

gdouble
lrg_air_layers_burn (LrgAirLayers *self,
                     guint         room,
                     gdouble       height,
                     gdouble       joules,
                     gdouble       soot)
{
	Room   *found;
	Layer  *layer;
	gdouble mass[LRG_AIR_N_SPECIES];
	gdouble made[LRG_AIR_N_SPECIES];
	gdouble energy;
	guint   s;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self) && isfinite (joules) && isfinite (soot) && isfinite (height), 0.0);

	found = room_of (self, room);
	if (found == NULL || found->n == 0)
		return joules;              /* no room of ours: there is air enough */
	layer = layer_of (self, found, layer_at (self, found, height));
	memcpy (mass, layer->mass, sizeof mass);
	energy = layer->energy;
	joules = _lrg_air_burn_solid (layer->mass, &layer->energy, joules, soot, _lrg_air_gas_get_least (self->gas, layer->temperature));
	/* into the books before it leaves the layer */
	_lrg_air_gas_burnt_in (self->gas, mass, energy, layer->mass, layer->energy);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		made[s] = layer->mass[s] - mass[s];
	if (joules > 0.0)
		let_rise (found, height, made, layer->energy - energy);
	settle_layer (layer, found->pressure);
	write_room (self, found);
	return joules;
}

void
lrg_air_layers_stir (LrgAirLayers *self,
                     guint         room,
                     gdouble       strength)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self) && isfinite (strength) && strength >= 0.0);

	for (i = 0; i < self->rooms->len; i++)
	{
		Room *found = &g_array_index (self->rooms, Room, i);

		if (room != 0 && found->room != room)
			continue;
		found->stir = MAX (found->stir_left > 0.0 ? found->stir : 0.0, strength);
		found->stir_left = STIR_TIME;
	}
}

gboolean
lrg_air_layers_get_flow (LrgAirLayers *self,
                         guint         opening,
                         gdouble      *out_a_to_b,
                         gdouble      *out_b_to_a,
                         gdouble      *out_neutral)
{
	gboolean found = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_AIR_LAYERS (self), FALSE);

	if (out_a_to_b != NULL)
		*out_a_to_b = 0.0;
	if (out_b_to_a != NULL)
		*out_b_to_a = 0.0;
	if (out_neutral != NULL)
		*out_neutral = 0.0;
	for (i = 0; i < self->ways->len; i++)
	{
		const Way *way = &g_array_index (self->ways, Way, i);

		if (way->way.kind != AIR_WAY_OPENING || way->way.source != opening)
			continue;
		if (out_a_to_b != NULL)
			*out_a_to_b = way->ab;
		if (out_b_to_a != NULL)
			*out_b_to_a = way->ba;
		if (out_neutral != NULL)
			*out_neutral = way->neutral;
		found = TRUE;
	}
	return found;
}

void
lrg_air_layers_get_total (LrgAirLayers *self,
                          gdouble      *out_mass,
                          gdouble      *out_energy)
{
	guint i;
	guint s;

	g_return_if_fail (LRG_IS_AIR_LAYERS (self));

	if (out_mass != NULL)
		memcpy (out_mass, self->lost_mass, sizeof self->lost_mass);
	if (out_energy != NULL)
		*out_energy = self->lost_energy;
	for (i = 0; i < self->layers->len; i++)
	{
		const Layer *layer = &g_array_index (self->layers, Layer, i);

		for (s = 0; out_mass != NULL && s < LRG_AIR_N_SPECIES; s++)
			out_mass[s] += layer->mass[s];
		if (out_energy != NULL)
			*out_energy += layer->energy;
	}
}

void
lrg_air_layers_get_handover (LrgAirLayers *self,
                             gdouble      *out_mass,
                             gdouble      *out_energy)
{
	g_return_if_fail (LRG_IS_AIR_LAYERS (self));
	if (out_mass != NULL)
		*out_mass = self->over_mass;
	if (out_energy != NULL)
		*out_energy = self->over_energy;
}

/* ==========================================================================
 * The picture for other threads
 * ========================================================================== */

AirLayerState *
_lrg_air_layer_state_new (LrgAirLayers *self)
{
	AirLayerState *state = g_new0 (AirLayerState, 1);
	guint          i;
	guint          k;

	for (i = 0; i < self->rooms->len; i++)
		state->n_index = MAX (state->n_index, g_array_index (self->rooms, Room, i).room + 1u);
	state->first = g_new0 (guint, state->n_index + 1u);
	state->count = g_new0 (guint, state->n_index + 1u);
	state->n_layers = self->layers->len;
	state->air = g_new0 (LrgAirSample, state->n_layers + 1u);
	state->low = g_new0 (gfloat, state->n_layers + 1u);
	state->high = g_new0 (gfloat, state->n_layers + 1u);
	for (i = 0; i < self->rooms->len; i++)
	{
		const Room *room = &g_array_index (self->rooms, Room, i);

		state->first[room->room] = room->first + 1u;
		state->count[room->room] = room->n;
		for (k = 0; k < room->n; k++)
		{
			const Layer *layer = layer_of (self, room, k);

			read_layer (layer, room->room, &state->air[room->first + k]);
			state->low[room->first + k] = (gfloat) layer->low;
			state->high[room->first + k] = (gfloat) layer->high;
		}
	}
	return state;
}

guint
_lrg_air_layers_get_profile (LrgAirLayers *self,
                             guint         room,
                             gfloat       *out)
{
	const Room *found = room_of (self, room);
	guint       i;
	guint       s;

	for (i = 0; found != NULL && i < found->n; i++)
	{
		const Layer *layer = layer_of (self, found, i);
		gfloat      *v = out + i * AIR_PROFILE_FLOATS;

		v[0] = (gfloat) layer->low;
		v[1] = (gfloat) layer->high;
		v[2] = (gfloat) layer->temperature;
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			v[3u + s] = (gfloat) (layer->volume > 0.0 ? layer->mass[s] / layer->volume : 0.0);
	}
	return found != NULL ? found->n : 0;
}

gboolean
_lrg_air_layers_set_profile (LrgAirLayers *self,
                             guint         room,
                             const gfloat *numbers,
                             guint         n)
{
	Room   *found = room_of (self, room);
	gdouble had[LRG_AIR_N_SPECIES];
	gdouble has[LRG_AIR_N_SPECIES];
	gdouble was;
	gdouble now;
	guint   i;
	guint   k;
	guint   s;

	if (found == NULL || found->n == 0 || n == 0 || n > MOST_LAYERS)
		return FALSE;
	/* a file may be damaged */
	for (k = 0; k < n; k++)
	{
		const gfloat *v = numbers + k * AIR_PROFILE_FLOATS;

		if (!(v[1] >= v[0]) || !(v[2] >= 2.7f && v[2] <= (gfloat) HOTTEST))
			return FALSE;
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (!(v[3u + s] >= 0.0f && v[3u + s] <= 1e3f))
				return FALSE;
	}
	sum_layers (self->layers, had, &was);
	for (i = 0; i < found->n; i++)
	{
		Layer        *layer = layer_of (self, found, i);
		const gdouble middle = 0.5 * (layer->low + layer->high);
		gdouble       temperature = 0.0;
		gdouble       all = 0.0;
		gdouble       nearest = G_MAXDOUBLE;
		guint         best = 0;

		memset (layer->mass, 0, sizeof layer->mass);
		/* each that reaches into it by as much as it does, or the nearest one */
		for (k = 0; k <= n; k++)
		{
			const gfloat *v = numbers + (k < n ? k : best) * AIR_PROFILE_FLOATS;
			gdouble       part = MAX (MIN (layer->high, (gdouble) v[1]) - MAX (layer->low, (gdouble) v[0]), 0.0);

			if (k < n)
			{
				const gdouble apart = fabs (0.5 * ((gdouble) v[0] + (gdouble) v[1]) - middle);

				if (apart < nearest)
				{
					nearest = apart;
					best = k;
				}
			}
			else if (all > 0.0)
				break;
			else
				part = 1.0;
			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				layer->mass[s] += part * (gdouble) v[3u + s];
			temperature += part * (gdouble) v[2];
			all += part;
		}
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			layer->mass[s] *= layer->volume / all;
		layer->energy = _lrg_air_energy_of (layer->mass, temperature / all);
	}
	found->n_hot = 0;
	match_gas (self, found);
	/* that is no loss of ours */
	sum_layers (self->layers, has, &now);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		self->lost_mass[s] += had[s] - has[s];
	self->lost_energy += was - now;
	return TRUE;
}

void
_lrg_air_layer_state_free (AirLayerState *self)
{
	if (self == NULL)
		return;
	g_free (self->first);
	g_free (self->count);
	g_free (self->air);
	g_free (self->low);
	g_free (self->high);
	g_free (self);
}

gboolean
_lrg_air_layer_state_at (const AirLayerState *self,
                         guint                room,
                         gfloat               height,
                         LrgAirSample        *out)
{
	const LrgAirSample *here;
	const LrgAirSample *there;
	guint               first;
	guint               n;
	guint               at;
	gfloat              middle;
	gfloat              part = 0.0f;
	guint               s;

	if (room == 0 || room >= self->n_index || self->first[room] == 0 || !isfinite (height))
		return FALSE;
	first = self->first[room] - 1u;
	n = self->count[room];
	for (at = 0; at + 1u < n; at++)
		if (height < self->high[first + at])
			break;
	here = &self->air[first + at];
	there = here;
	middle = 0.5f * (self->low[first + at] + self->high[first + at]);
	if (height < middle && at > 0)
		there = &self->air[first + at - 1u];
	else if (height > middle && at + 1u < n)
		there = &self->air[first + at + 1u];
	if (there != here)
	{
		const guint  other = (guint) (there - self->air);
		const gfloat to = 0.5f * (self->low[other] + self->high[other]);

		part = 0.5f * CLAMP (fabsf (height - middle) / MAX (fabsf (to - middle), 1e-6f), 0.0f, 1.0f);
	}
	out->pressure = here->pressure + (gdouble) part * (there->pressure - here->pressure);
	out->temperature = here->temperature + part * (there->temperature - here->temperature);
	out->density = 0.0f;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		out->content[s] = here->content[s] + part * (there->content[s] - here->content[s]);
		out->density += out->content[s];
	}
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_air_layers_finalize (GObject *object)
{
	LrgAirLayers *self = LRG_AIR_LAYERS (object);

	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	_lrg_air_gas_drop_look (self->gas, self);
	g_clear_object (&self->gas);
	g_array_unref (self->layers);
	g_array_unref (self->before);
	g_array_unref (self->rooms);
	g_array_unref (self->index);
	g_array_unref (self->ways);
	g_array_unref (self->raw);
	G_OBJECT_CLASS (lrg_air_layers_parent_class)->finalize (object);
}

static void
lrg_air_layers_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgAirLayers *self = LRG_AIR_LAYERS (object);

	switch (prop_id)
	{
	case PROP_GAS:
		g_value_set_object (value, self->gas);
		break;
	case PROP_THICKNESS:
		g_value_set_double (value, self->thickness);
		break;
	case PROP_MIXING:
		g_value_set_double (value, self->mixing);
		break;
	case PROP_STIRRING:
		g_value_set_double (value, self->stirring);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_layers_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgAirLayers *self = LRG_AIR_LAYERS (object);

	switch (prop_id)
	{
	case PROP_GAS:
		self->gas = g_value_dup_object (value);
		break;
	case PROP_THICKNESS:
		self->thickness = g_value_get_double (value);
		break;
	case PROP_MIXING:
		self->mixing = g_value_get_double (value);
		break;
	case PROP_STIRRING:
		self->stirring = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* For who takes air out of a room at a height (AirLookFunc). */
static gboolean
look_at (guint     room,
         gdouble   height,
         gdouble  *out_part,
         gdouble  *out_enthalpy,
         gpointer  data)
{
	LrgAirLayers *self = data;
	const Room   *found = room_of (self, room);
	const Layer  *layer;
	guint         s;

	if (found == NULL || found->n == 0)
		return FALSE;
	layer = layer_of (self, found, layer_at (self, found, height));
	if (!(layer->total > 0.0))
		return FALSE;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		out_part[s] = layer->mass[s] / layer->total;
	*out_enthalpy = layer->enthalpy;
	return TRUE;
}

static void
lrg_air_layers_constructed (GObject *object)
{
	LrgAirLayers *self = LRG_AIR_LAYERS (object);

	G_OBJECT_CLASS (lrg_air_layers_parent_class)->constructed (object);
	/* a script makes objects by their type and may leave it out */
	if (self->gas == NULL)
		self->gas = lrg_air_gas_new (NULL);
	_lrg_air_gas_set_look (self->gas, look_at, self);
}

static void
lrg_air_layers_class_init (LrgAirLayersClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->constructed = lrg_air_layers_constructed;
	object_class->finalize = lrg_air_layers_finalize;
	object_class->get_property = lrg_air_layers_get_property;
	object_class->set_property = lrg_air_layers_set_property;

	/**
	 * LrgAirLayers:gas:
	 *
	 * The rooms whose air this divides by height.  Without one it makes an
	 * empty #LrgAirGas for itself.
	 *
	 * Since: 0.36
	 */
	properties[PROP_GAS] = g_param_spec_object ("gas", NULL, "The air of the rooms", LRG_TYPE_AIR_GAS,
	                                            flags | G_PARAM_CONSTRUCT_ONLY);

	/**
	 * LrgAirLayers:thickness:
	 *
	 * How thick a layer is in metres.  A room gets as many as its height needs,
	 * at most %LRG_AIR_MOST_LAYERS.  It counts from the next
	 * lrg_air_layers_set_snapshot().
	 *
	 * Since: 0.36
	 */
	properties[PROP_THICKNESS] = g_param_spec_double ("thickness", NULL, "m of a layer", 0.25, 100.0, 0.6, flags);

	/**
	 * LrgAirLayers:mixing:
	 *
	 * m2/s that always mixes the layers of every room, besides diffusion and
	 * what lrg_air_layers_stir() says.  0 leaves gas lying as long as the
	 * physics does.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MIXING] = g_param_spec_double ("mixing", NULL, "m2/s everywhere", 0.0, 10.0, 0.0, flags);

	/**
	 * LrgAirLayers:stirring:
	 *
	 * How much what moves in a room (people, doors, cars, anything that
	 * lrg_air_flow_set_mover() says) and what blows into it through its
	 * openings stirs its layers: 1 as the turbulence of it says, 0 to leave
	 * the layers to themselves, more to mix a room faster.
	 *
	 * Since: 0.36
	 */
	properties[PROP_STIRRING] = g_param_spec_double ("stirring", NULL, "What moves mixes the layers", 0.0, 100.0, 1.0,
	                                                 flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_layers_init (LrgAirLayers *self)
{
	self->layers = g_array_new (FALSE, TRUE, sizeof (Layer));
	self->before = g_array_new (FALSE, FALSE, sizeof (Layer));
	self->rooms = g_array_new (FALSE, TRUE, sizeof (Room));
	self->index = g_array_new (FALSE, TRUE, sizeof (gint));
	self->ways = g_array_new (FALSE, TRUE, sizeof (Way));
	self->raw = g_array_new (FALSE, TRUE, sizeof (AirGasWay));
	self->thickness = 0.6;
	self->stirring = 1.0;
	self->gravity = 9.81;
}

LrgAirLayers *
lrg_air_layers_new (LrgAirGas *gas)
{
	g_return_val_if_fail (LRG_IS_AIR_GAS (gas), NULL);

	return g_object_new (LRG_TYPE_AIR_LAYERS, "gas", gas, NULL);
}
