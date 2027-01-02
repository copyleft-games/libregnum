/* lrg-bond.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBond: vessels, ways and the books; what lives between liquid and air is in
 * lrg-bond-life.c.
 *
 * A step finds what flows through all ways together.  Each has a law x = f (dp),
 * kg/s for the pressures at its ends when the step is over, and those follow from
 * all the x: gas is pressed together, surfaces rise.  Newton's method solves that,
 * for in a full vessel a drop more makes bars.  Then what flows is taken from one
 * side and given to the other as the same number.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-bond-private.h"
#include "../air/lrg-air-grid-private.h"
#include "../liquid/lrg-liquid-private.h"

#define STEP        (1.0 / 120.0)   /* s, the longest part of a step */
#define MOST_STEPS  1000            /* parts of a step; longer ones for more than 8 s */
#define HOLE_LOSS   2.687           /* 1 / 0.61^2 */
#define PIPE_LOSS   1.5             /* a sharp entry and the speed that is lost at the end */
#define STIFF       2e8             /* Pa: what a full vessel that is pressed together has against it */
#define MOST_PRESSURE 1e11          /* Pa: a saved game with more is a damaged one */
#define MOST_DENSITY  1e6           /* kg/m3 of gas: the same */
#define SOFT        1e-3            /* Pa, below which flow is linear */
#define LEAST       1e-12           /* kg */

G_DEFINE_FINAL_TYPE (LrgBond, lrg_bond, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgBondWay, lrg_bond_way, lrg_bond_way_copy, lrg_bond_way_free)
G_DEFINE_BOXED_TYPE (LrgBondFlow, lrg_bond_flow, lrg_bond_flow_copy, lrg_bond_flow_free)
G_DEFINE_BOXED_TYPE (LrgBondVessel, lrg_bond_vessel, lrg_bond_vessel_copy, lrg_bond_vessel_free)
G_DEFINE_BOXED_TYPE (LrgBondSlick, lrg_bond_slick, lrg_bond_slick_copy, lrg_bond_slick_free)
G_DEFINE_BOXED_TYPE (LrgBondLedger, lrg_bond_ledger, lrg_bond_ledger_copy, lrg_bond_ledger_free)

LrgBondWay *
lrg_bond_way_copy (const LrgBondWay *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_bond_way_free (LrgBondWay *self)
{
	g_free (self);
}

LrgBondFlow *
lrg_bond_flow_copy (const LrgBondFlow *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_bond_flow_free (LrgBondFlow *self)
{
	g_free (self);
}

LrgBondVessel *
lrg_bond_vessel_copy (const LrgBondVessel *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_bond_vessel_free (LrgBondVessel *self)
{
	g_free (self);
}

LrgBondSlick *
lrg_bond_slick_copy (const LrgBondSlick *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_bond_slick_free (LrgBondSlick *self)
{
	g_free (self);
}

LrgBondLedger *
lrg_bond_ledger_copy (const LrgBondLedger *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_bond_ledger_free (LrgBondLedger *self)
{
	g_free (self);
}

void
lrg_bond_way_init (LrgBondWay   *way,
                   guint         from,
                   const gfloat *from_point,
                   guint         to,
                   const gfloat *to_point,
                   gfloat        diameter,
                   gfloat        length)
{
	g_return_if_fail (way != NULL && from_point != NULL && to_point != NULL);

	memset (way, 0, sizeof *way);
	way->from = from;
	way->to = to;
	memcpy (way->from_point, from_point, sizeof way->from_point);
	memcpy (way->to_point, to_point, sizeof way->to_point);
	way->area = 0.25f * (gfloat) G_PI * diameter * diameter;
	way->length = length;
	way->roughness = 1.5e-6f;
	way->open = 1.0f;
}

/* ==========================================================================
 * Liquids
 * ========================================================================== */

gdouble
_lrg_bond_enthalpy (LrgBond *self,
                    guint    liquid,
                    gdouble  temperature)
{
	const BondLiquid *l = &self->liquids[liquid];

	return l->base + l->vol->heat_capacity * temperature;
}

gdouble
_lrg_bond_capacity (LrgBond       *self,
                    const gdouble *mass)
{
	gdouble sum = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
		sum += mass[k] * self->liquids[k].vol->heat_capacity;
	return sum;
}

void
_lrg_bond_mix_in (LrgBond       *self,
                  gdouble       *into,
                  gdouble       *temperature,
                  const gdouble *mass,
                  gdouble        with)
{
	const gdouble had = _lrg_bond_capacity (self, into);
	const gdouble more = _lrg_bond_capacity (self, mass);
	guint         k;

	if (had + more > 0.0)
		*temperature = (had * *temperature + more * with) / (had + more);
	for (k = 0; k < self->n_liquids; k++)
		into[k] += mass[k];
}

static gdouble
volume_of (LrgBond       *self,
           const gdouble *mass)
{
	gdouble sum = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
		sum += mass[k] / bond_density (self, k);
	return sum;
}

static gdouble
mass_of (LrgBond       *self,
         const gdouble *mass)
{
	gdouble sum = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
		sum += mass[k];
	return sum;
}

gint
lrg_bond_find_liquid (LrgBond     *self,
                      const gchar *name)
{
	g_autoptr(LrgLiquid) liquid = NULL;
	BondLiquid          *l;
	guint                k;

	g_return_val_if_fail (LRG_IS_BOND (self), -1);

	if (name == NULL)
		name = "water";
	for (k = 0; k < self->n_liquids; k++)
		if (strcmp (self->liquids[k].name, name) == 0)
			return (gint) k;
	liquid = lrg_liquid_new_preset (name);
	if (liquid == NULL || self->n_liquids == BOND_K)
		return -1;
	l = &self->liquids[self->n_liquids];
	l->vol = lrg_volatility_new_preset (name);
	if (l->vol == NULL)
		return -1;
	l->name = g_strdup (name);
	l->liquid = g_steal_pointer (&liquid);
	l->base = l->vol->vapour >= 0 ? _lrg_air_species_enthalpy ((guint) l->vol->vapour, l->vol->boiling_point) - l->vol->latent_heat
	                                - l->vol->heat_capacity * l->vol->boiling_point : 0.0;
	return (gint) self->n_liquids++;
}

const gchar *
lrg_bond_get_liquid_name (LrgBond *self,
                          guint    liquid)
{
	g_return_val_if_fail (LRG_IS_BOND (self), NULL);
	return liquid < self->n_liquids ? self->liquids[liquid].name : NULL;
}

/* Liquids that mix are one layer, and the heavier lies below. */
typedef struct
{
	guint   mask;
	gdouble mass;
	gdouble volume;
	gdouble rho;
} Layer;

static guint
find_layers (LrgBond       *self,
             const gdouble *mass,
             Layer         *out)
{
	guint n = 0;
	gint  mixed = -1;
	guint k;
	guint i;

	for (k = 0; k < self->n_liquids; k++)
	{
		guint at = n;

		if (mass[k] <= 0.0)
			continue;
		if (self->liquids[k].vol->mixes)
		{
			if (mixed >= 0)
				at = (guint) mixed;
			else
				mixed = (gint) n;
		}
		if (at == n)
		{
			memset (&out[n], 0, sizeof out[n]);
			n++;
		}
		out[at].mask |= 1u << k;
		out[at].mass += mass[k];
		out[at].volume += mass[k] / bond_density (self, k);
	}
	for (k = 0; k < n; k++)
		out[k].rho = out[k].mass / out[k].volume;
	for (k = 1; k < n; k++)
		for (i = k; i > 0 && out[i].rho > out[i - 1u].rho; i--)
		{
			const Layer one = out[i];

			out[i] = out[i - 1u];
			out[i - 1u] = one;
		}
	return n;
}

gdouble
_lrg_bond_flow_mass (LrgBond *self)
{
	return self->flow != NULL ? lrg_liquid_flow_get_volume (self->flow) * bond_density (self, (guint) self->flow_liquid) : 0.0;
}

/* ==========================================================================
 * Vessels
 * ========================================================================== */

static gint
index_of (LrgBond *self,
          guint    id)
{
	guint i;

	for (i = 0; id != 0 && i < self->vessels->len; i++)
		if (bond_vessel (self, (gint) i)->id == id)
			return (gint) i;
	return -1;
}

/* What follows from the masses in it.  The gas takes the room that the liquid
 * leaves, and the work that is done on it. */
void
_lrg_bond_settle (LrgBond    *self,
                  BondVessel *v)
{
	const gdouble before = v->mix.volume;
	gdouble       room;
	gdouble       full;

	v->wet = volume_of (self, v->liquid);
	/* nothing is in liquid that is not there */
	full = v->wet > 0.0 ? v->wet + v->sunk : 0.0;
	v->swell = v->wet > 0.0 ? full / v->wet : 1.0;
	room = MAX (v->volume - full, BOND_LEAST_GAS * v->volume);
	v->over = MAX (full - (1.0 - BOND_LEAST_GAS) * v->volume, 0.0) / v->volume * STIFF;
	v->surface = v->at[1] + MIN (full / v->area, v->height);
	if (before > 0.0 && before != room && v->mix.pressure > 0.0)
	{
		const gdouble had = v->energy;

		v->energy *= pow (before / room, v->mix.gamma - 1.0);
		self->work += v->energy - had;
	}
	_lrg_air_mix (v->gas, v->energy, room, &v->mix);
	v->mix.height = 0.5 * (v->surface + v->at[1] + v->height);
}

/* As it is after its gas has been changed by hand. */
static void
fill_gas (LrgBond    *self,
          BondVessel *v,
          const AirMix *with)
{
	guint i;

	v->mix.volume = 0.0;
	_lrg_bond_settle (self, v);
	for (i = 0; i < BOND_N; i++)
		v->gas[i] = with->mass[i] / with->volume * v->mix.volume;
	v->energy = with->energy / with->volume * v->mix.volume;
	v->mix.volume = 0.0;
	_lrg_bond_settle (self, v);
}

/* ==========================================================================
 * Places
 * ========================================================================== */

static guint
room_at (LrgBond      *self,
         const gfloat *point)
{
	return self->place != NULL ? lrg_air_snapshot_get_room_at (self->place, point) : 0;
}

/* The gas around @point: that of its room, or of the outside. */
static void
gas_at (LrgBond      *self,
        const gfloat *point,
        BondEnd      *out)
{
	static const gfloat beside[7][3] = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.2f, 0.0f }, { 0.2f, 0.0f, 0.0f }, { -0.2f, 0.0f, 0.0f },
		                                 { 0.0f, 0.0f, 0.2f }, { 0.0f, 0.0f, -0.2f }, { 0.0f, -0.2f, 0.0f } };
	guint               i;
	guint               k;

	out->room = 0;
	for (i = 0; self->place != NULL && i < G_N_ELEMENTS (beside) && out->room == 0; i++)
	{
		gfloat p[3];

		for (k = 0; k < 3; k++)
			p[k] = point[k] + beside[i][k];
		out->room = room_at (self, p);
	}
	if (self->gas == NULL)
	{
		out->mix = self->outside;
		out->middle = 0.0;
		out->finite = FALSE;
		return;
	}
	out->finite = _lrg_air_gas_get_mix (self->gas, out->room, &out->mix);
	if (!out->finite)
		out->room = 0;
	else
	{
		const BondTie *tie = g_hash_table_lookup (self->ties, GUINT_TO_POINTER (out->room));

		out->give = tie != NULL ? tie->give : 0.0;
	}
	out->middle = out->finite ? out->mix.height : 0.0;
}

void
_lrg_bond_find_end (LrgBond      *self,
                    guint         vessel,
                    const gfloat *point,
                    BondEnd      *out)
{
	guint i;
	guint k;

	memset (out, 0, sizeof *out);
	out->vessel = index_of (self, vessel);
	out->liquid = -1;
	out->surface = out->head = BOND_DRY;
	if (out->vessel >= 0)
	{
		const BondVessel *v = bond_vessel (self, out->vessel);

		for (k = 0; k < 3; k++)
			out->point[k] = v->at[k] + point[k];
		out->mix = v->mix;
		out->middle = v->mix.height;
		out->finite = TRUE;
		if (v->wet > 1e-9 * v->volume)
		{
			out->surface = out->head = v->surface;
			out->area = v->area;
		}
		return;
	}
	memcpy (out->point, point, sizeof out->point);
	if (self->flow != NULL && _lrg_liquid_flow_get_head (self->flow, point, &out->surface, &out->head, &out->area))
		out->liquid = self->flow_liquid;
	for (i = 0; i < self->waters->len; i++)
	{
		LrgLiquidSample s;

		if (!lrg_liquid_field_sample (g_ptr_array_index (self->waters, i), point, &s) || !isfinite (s.surface)
		    || point[1] < s.floor - 0.5f || (out->liquid >= 0 && s.surface <= out->surface))
			continue;
		out->liquid = g_array_index (self->water_liquid, gint, i);
		out->surface = out->head = s.surface;
		out->area = 0.0;
		out->sea = TRUE;
	}
	if (out->liquid >= 0)
		out->rho = bond_density (self, (guint) out->liquid);
	if (out->surface > point[1])
	{
		/* the air that presses on it is over it */
		gfloat over[3];

		memcpy (over, point, sizeof over);
		over[1] = (gfloat) out->surface + 0.05f;
		gas_at (self, over, out);
	}
	else
		gas_at (self, point, out);
}

gdouble
_lrg_bond_gas_pressure (LrgBond       *self,
                        const BondEnd *end,
                        gdouble        y)
{
	return MAX (end->mix.pressure - end->mix.density * self->gravity * (y - end->middle), 0.0);
}

gdouble
_lrg_bond_pressure_at (LrgBond       *self,
                       const BondEnd *end,
                       gdouble        y)
{
	gdouble p;

	if (!(y < end->surface))
		return _lrg_bond_gas_pressure (self, end, y);
	p = _lrg_bond_gas_pressure (self, end, end->surface);
	if (end->vessel >= 0)
	{
		const BondVessel *v = bond_vessel (self, end->vessel);
		Layer             layers[BOND_K];
		guint             n = find_layers (self, v->liquid, layers);
		gdouble           top = v->surface;

		p += v->over;
		for (; n > 0 && top > y; n--)
		{
			const gdouble deep = MIN (layers[n - 1u].volume * v->swell / v->area, top - y);

			p += layers[n - 1u].rho * self->gravity * deep;
			top -= deep;
		}
		return p;
	}
	return p + end->rho * self->gravity * (end->head - y);
}

/* The density of the liquid at @y, and what it is of. */
static gdouble
liquid_at (LrgBond       *self,
           const BondEnd *end,
           gdouble        y,
           gdouble       *out_share)
{
	guint k;

	memset (out_share, 0, BOND_K * sizeof *out_share);
	if (end->vessel >= 0)
	{
		const BondVessel *v = bond_vessel (self, end->vessel);
		Layer             layers[BOND_K];
		const guint       n = find_layers (self, v->liquid, layers);
		gdouble           top = v->at[1];
		guint             i;

		for (i = 0; i < n; i++)
		{
			top += layers[i].volume * v->swell / v->area;
			if (y < top || i + 1u == n)
				break;
		}
		if (n == 0)
			return 0.0;
		for (k = 0; k < self->n_liquids; k++)
			if (layers[i].mask & 1u << k)
				out_share[k] = v->liquid[k] / layers[i].mass;
		return layers[i].rho;
	}
	if (end->liquid < 0)
		return 0.0;
	out_share[end->liquid] = 1.0;
	return end->rho;
}

/* ==========================================================================
 * Giving and taking
 * ========================================================================== */

void
_lrg_bond_give_gas (LrgBond       *self,
                    const BondEnd *end,
                    const gdouble *mass,
                    gdouble        energy)
{
	guint i;

	if (end->vessel >= 0)
	{
		BondVessel *v = bond_vessel (self, end->vessel);

		for (i = 0; i < BOND_N; i++)
			v->gas[i] = MAX (v->gas[i] + mass[i], 0.0);
		v->energy = MAX (v->energy + energy, 0.0);
		_lrg_bond_settle (self, v);
		return;
	}
	if (self->gas != NULL)
	{
		/* its books have what goes outside */
		(void) _lrg_air_gas_exchange (self->gas, end->room, MAX ((gdouble) end->point[1], end->surface), mass, energy);
		return;
	}
	for (i = 0; i < BOND_N; i++)
		self->gas_left[i] += mass[i];
	self->energy_left += energy;
}

static void
leave (LrgBond       *self,
       const gdouble *mass,
       gdouble        temperature)
{
	guint k;

	for (k = 0; k < self->n_liquids; k++)
	{
		self->liquid_left[k] += mass[k];
		self->energy_left += mass[k] * _lrg_bond_enthalpy (self, k, temperature);
	}
}

/* Tells the air of a room that liquid came to it. */
void
_lrg_bond_flood_room (LrgBond *self,
                      guint    room,
                      gdouble  volume)
{
	AirMix mix;

	if (self->gas != NULL && room != 0 && _lrg_air_gas_get_mix (self->gas, room, &mix))
	{
		BondTie *tie = g_hash_table_lookup (self->ties, GUINT_TO_POINTER (room));

		self->work += _lrg_air_gas_set_liquid (self->gas, room, mix.liquid + volume);
		if (tie != NULL)
			tie->vacancy -= volume;
	}
}

/* Mass that came to the floors at @temperature. */
static void
warm_flow (LrgBond *self,
           gdouble  mass,
           gdouble  temperature)
{
	const gdouble all = _lrg_bond_flow_mass (self);

	if (mass > 0.0 && all > 0.0)
		self->flow_temperature += (temperature - self->flow_temperature) * MIN (mass / all, 1.0);
}

void
_lrg_bond_give_liquid (LrgBond       *self,
                       const BondEnd *end,
                       const gdouble *mass,
                       gdouble        temperature,
                       gdouble        radius,
                       const gfloat  *velocity)
{
	gdouble one[BOND_K];
	guint   k;

	if (end->vessel >= 0)
	{
		BondVessel *v = bond_vessel (self, end->vessel);

		_lrg_bond_mix_in (self, v->liquid, &v->temperature, mass, temperature);
		_lrg_bond_settle (self, v);
		return;
	}
	for (k = 0; k < self->n_liquids; k++)
	{
		const gboolean joins = end->liquid >= 0 ? (gint) k == end->liquid || (self->liquids[k].vol->mixes
		                                                                   && self->liquids[end->liquid].vol->mixes)
		                                        : self->flow != NULL && ((gint) k == self->flow_liquid || (self->liquids[k].vol->mixes
		                                                                 && self->liquids[self->flow_liquid].vol->mixes));

		if (mass[k] <= 0.0)
			continue;
		if (!joins && (self->flow != NULL || end->liquid >= 0) && !self->liquids[k].vol->mixes)
		{
			_lrg_bond_add_slick (self, end->point, k, mass[k], temperature, end->liquid >= 0);
			continue;
		}
		if (self->flow != NULL && !end->sea && joins)
		{
			const gdouble rho = bond_density (self, (guint) self->flow_liquid);
			const gdouble done = _lrg_liquid_flow_exchange (self->flow, end->point, radius, mass[k] / rho, velocity);

			if (done > 0.0)
			{
				self->flow_given += done;
				if ((gint) k != self->flow_liquid)
				{
					/* it counts as what flows there from now on */
					self->flow_mixed[k] += done * rho;
					self->liquid_made[k] -= done * rho;
					self->liquid_made[self->flow_liquid] += done * rho;
					self->heat += done * rho * (_lrg_bond_enthalpy (self, (guint) self->flow_liquid, temperature)
					                            - _lrg_bond_enthalpy (self, k, temperature));
				}
				warm_flow (self, done * rho, temperature);
				_lrg_bond_flood_room (self, end->room, done);
				continue;
			}
		}
		/* nothing holds it */
		memset (one, 0, sizeof one);
		one[k] = mass[k];
		leave (self, one, temperature);
	}
}

/* Takes up to @kg of what is at @y, on floors from within @radius; returns how much, of what and how warm. */
static gdouble
take_liquid (LrgBond       *self,
             const BondEnd *end,
             gdouble        y,
             gdouble        kg,
             gdouble        radius,
             gdouble       *out_mass,
             gdouble       *out_temperature)
{
	gdouble share[BOND_K];
	guint   k;

	(void) liquid_at (self, end, y, share);
	memset (out_mass, 0, BOND_K * sizeof *out_mass);
	if (end->vessel >= 0)
	{
		BondVessel *v = bond_vessel (self, end->vessel);
		gdouble     has = 0.0;

		for (k = 0; k < self->n_liquids; k++)
			if (share[k] > 0.0)
				has += v->liquid[k];
		if (has <= 0.0)
			return 0.0;
		kg = MIN (kg, has);
		for (k = 0; k < self->n_liquids; k++)
		{
			out_mass[k] = MIN (share[k] * kg, v->liquid[k]);
			v->liquid[k] -= out_mass[k];
			if (v->liquid[k] < LEAST)
			{
				out_mass[k] += v->liquid[k];
				v->liquid[k] = 0.0;
			}
		}
		*out_temperature = v->temperature;
		_lrg_bond_settle (self, v);
		return mass_of (self, out_mass);
	}
	if (end->liquid < 0)
		return 0.0;
	if (end->sea)
	{
		out_mass[end->liquid] = kg;
		*out_temperature = self->liquids[end->liquid].liquid->temperature;
		self->liquid_left[end->liquid] -= kg;
		self->energy_left -= kg * _lrg_bond_enthalpy (self, (guint) end->liquid, *out_temperature);
		return kg;
	}
	{
		const gdouble done = -_lrg_liquid_flow_exchange (self->flow, end->point, radius, -kg / end->rho, NULL);

		self->flow_given -= done;
		out_mass[end->liquid] = done * end->rho;
		*out_temperature = self->flow_temperature;
		_lrg_bond_flood_room (self, end->room, -done);
		return out_mass[end->liquid];
	}
}

/* ==========================================================================
 * What flows through a way
 * ========================================================================== */

/* One stream through a way, of one kind. */
typedef struct
{
	guint    way;
	guint    slice;
	gboolean gas;
	gboolean pipe;
	guint    end[2];             /* into the ends */
	gint     space[2];           /* -1: does not change */
	gboolean under[2];           /* whether that end is in the liquid of its side */
	gdouble  y[2];
	gdouble  area;
	gdouble  rho;                /* of what flows */
	gdouble  gamma;
	gdouble  viscosity;
	gdouble  p[2];
	gdouble  drop;               /* Pa at the start of the step, with the weight in the pipe */
	gdouble  loss;
	gdouble  length;             /* of what rubs */
	gdouble  inertia;            /* Pa s / (kg/s) */
	gdouble  had;                /* kg/s before */
	gdouble  low;                /* what x may be */
	gdouble  high;
	gdouble  share[BOND_K];      /* what it is of when it comes from a side */
	gdouble  late;               /* how much of the change in the step it feels */
	gdouble  x;
	gdouble  slope;
} Stream;

/* Darcy's factor: laminar, Haaland's formula for Colebrook's from 4000 on, and between. */
static gdouble
friction (gdouble reynolds,
          gdouble rough)
{
	gdouble turbulent;
	gdouble root;

	if (reynolds < 1.0)
		return 64.0;
	if (reynolds < 2300.0)
		return 64.0 / reynolds;
	root = -1.8 * log10 (pow (rough / 3.7, 1.11) + 6.9 / MAX (reynolds, 4000.0));
	turbulent = 1.0 / (root * root);
	if (reynolds >= 4000.0)
		return turbulent;
	return 64.0 / 2300.0 + (turbulent - 64.0 / 2300.0) * (reynolds - 2300.0) / 1700.0;
}

gdouble
_lrg_bond_root (gdouble  a,
                gdouble  b,
                gdouble  c,
                gdouble *out_slope)
{
	const gdouble x = 2.0 * c / (b + sqrt (b * b + 4.0 * a * fabs (c)));

	*out_slope = 1.0 / (b + 2.0 * a * fabs (x));
	return x;
}

gdouble
_lrg_bond_nozzle (gdouble p,
                  gdouble rho,
                  gdouble gamma,
                  gdouble drop)
{
	const gdouble choked = pow (2.0 / (gamma + 1.0), gamma / (gamma - 1.0));
	const gdouble part = drop / p;
	const gdouble r = MAX (1.0 - part, choked);

	/* the difference of two powers has no digits there */
	if (part < 1e-5)
		return sqrt (2.0 * rho * drop * (1.0 - 1.5 * part / gamma));
	return sqrt (2.0 * gamma / (gamma - 1.0) * p * rho * (pow (r, 2.0 / gamma) - pow (r, (gamma + 1.0) / gamma)));
}

/* kg/s of liquid when the pressures at the ends are @drop apart, and its slope. */
static gdouble
liquid_law (const Stream   *s,
            const BondPipe *pipe,
            gdouble         drop,
            gdouble         dt,
            gdouble        *out_slope)
{
	const gdouble pump = pipe->w.pump_flow > 0.0f ? pipe->w.pump_pressure : 0.0;
	gdouble       guess = s->x != 0.0 ? s->x : s->had;
	gdouble       x = 0.0;
	gdouble       a = 0.0;
	gdouble       b = 0.0;
	guint         turn;

	drop += pump;
	for (turn = 0; turn < 12; turn++)
	{
		const gdouble speed = fabs (guess) / (s->rho * s->area);
		const gdouble reynolds = s->rho * speed * pipe->diameter / s->viscosity;
		gdouble       c;

		a = 0.5 * s->loss / (s->rho * s->area * s->area);
		b = s->inertia / dt;
		if (s->length > 0.0 && reynolds < 2300.0)
			b += 32.0 * s->viscosity * s->length / (pipe->diameter * pipe->diameter * s->rho * s->area);
		else if (s->length > 0.0)
			a += 0.5 * friction (reynolds, pipe->w.roughness / pipe->diameter) * s->length / pipe->diameter / (s->rho * s->area * s->area);
		if (pump > 0.0)
			a += pump / (s->rho * pipe->w.pump_flow * s->rho * pipe->w.pump_flow);
		b = MAX (b, 2.0 * sqrt (a * SOFT));
		c = drop + s->inertia / dt * s->had;
		x = _lrg_bond_root (a, b, c, out_slope);
		if (s->length <= 0.0 || fabs (x - guess) < 1e-7 * fabs (x) + 1e-15)
			break;
		guess = turn < 4 ? x : 0.5 * (x + guess);
	}
	if (x < s->low || x > s->high)
	{
		*out_slope = 0.0;
		return CLAMP (x, s->low, s->high);
	}
	return x;
}

/* kg/s of gas from @p to @p - @drop. */
static gdouble
gas_flow (const Stream   *s,
          const BondPipe *pipe,
          gdouble         p,
          gdouble         drop)
{
	const gdouble soft = sqrt (drop / (drop + 10.0 * SOFT));
	gdouble       loss = s->loss;
	gdouble       flux;
	guint         turn;

	if (p <= 0.0 || drop <= 0.0)
		return 0.0;
	if (s->length <= 0.0)
		return soft * s->area / sqrt (loss) * _lrg_bond_nozzle (p, s->rho, s->gamma, drop);
	/* a pipe as warm as its surroundings:
	 * p1^2 - p2^2 = G^2 p1 / rho1 (f L / D + K + 2 ln (p1 / p2)) */
	flux = sqrt (2.0 * s->rho * drop / (loss + 0.02 * s->length / pipe->diameter));
	for (turn = 0; turn < 6; turn++)
	{
		const gdouble all = loss + friction (flux * pipe->diameter / s->viscosity, pipe->w.roughness / pipe->diameter)
		                           * s->length / pipe->diameter;
		gdouble       ratio = p / MAX (p - drop, 1e-9 * p);
		gdouble       low = 1.0;
		gdouble       high = ratio;
		guint         i;

		/* where the speed of sound is reached at the end: r^2 - 1 - 2 ln r = all */
		if (ratio * ratio - 1.0 - 2.0 * log (ratio) > all)
		{
			for (i = 0; i < 40; i++)
			{
				const gdouble r = 0.5 * (low + high);

				if (r * r - 1.0 - 2.0 * log (r) > all)
					high = r;
				else
					low = r;
			}
			ratio = low;
		}
		flux = sqrt (p * s->rho * (1.0 - 1.0 / (ratio * ratio)) / (all + 2.0 * log (ratio)));
	}
	return soft * flux * s->area;
}

static gdouble
gas_law (const Stream   *s,
         const BondPipe *pipe,
         gdouble         drop,
         gdouble        *out_slope)
{
	const gdouble sign = drop >= 0.0 ? 1.0 : -1.0;
	gdouble       x;

	if (pipe->w.pump_flow > 0.0f && pipe->w.pump_pressure > 0.0f)
	{
		/* a blower: it moves less the more there is against it */
		const gdouble a = 0.5 * s->loss / (s->rho * s->area * s->area);
		const gdouble b = pipe->w.pump_pressure / (s->rho * pipe->w.pump_flow);
		const gdouble c = drop + pipe->w.pump_pressure;

		x = _lrg_bond_root (a, b, c, out_slope);
	}
	else
	{
		const gdouble p = s->p[drop >= 0.0 ? 0 : 1];
		const gdouble far = MAX (1e-4 * fabs (drop), 0.01 * SOFT);

		x = sign * gas_flow (s, pipe, p, fabs (drop));
		*out_slope = MAX ((gas_flow (s, pipe, p, fabs (drop) + far) - fabs (x)) / far, 0.0);
		/* even at the speed of sound more pressure brings more */
		*out_slope = MAX (*out_slope, p > 0.0 ? 0.5 * fabs (x) / p : 0.0);
	}
	if (x < s->low || x > s->high)
	{
		*out_slope = 0.0;
		return CLAMP (x, s->low, s->high);
	}
	return x;
}

/* How far x is from what @drop makes: the step to it (kg/s) in @out_step, the
 * slope of the law, and as the return value the Pa that are left over.
 *
 * The law of an opening is a root, whose slope at 0 has no end: Newton's method goes
 * from one side to the other for ever.  Turned round it is a square, and there it is
 * fast; so the slope is that at x, not that at @drop. */
static gdouble
miss (LrgBond *self,
      Stream  *s,
      gdouble  drop,
      gdouble  dt,
      gdouble *out_step,
      gdouble *out_slope)
{
	const BondPipe *pipe = &g_array_index (self->pipes, BondPipe, s->way);
	const gdouble   x = s->gas ? gas_law (s, pipe, drop, out_slope) : liquid_law (s, pipe, drop, dt, out_slope);

	if (*out_slope <= 0.0)
	{
		/* as much as may be */
		*out_step = x - s->x;
		return fabs (*out_step) > 1e-9 * fabs (x) + 1e-15 ? G_MAXDOUBLE * 1e-10 : 0.0;
	}
	if (s->inertia > 0.0 || (pipe->w.pump_flow > 0.0f && pipe->w.pump_pressure > 0.0f) || fabs (x) < 1e-15)
	{
		*out_step = x - s->x;
		return fabs (*out_step) / *out_slope;
	}
	{
		const gdouble now = s->x / x;
		const gdouble rest = drop * (1.0 - now * fabs (now));

		*out_slope = 1.0 / (fabs (drop / x) * 2.0 * MAX (fabs (now), 0.02));
		*out_step = rest * *out_slope;
		return fabs (rest);
	}
}

/* The height of a pipe @along it. */
static gdouble
height_at (const BondPipe *pipe,
           gdouble         ya,
           gdouble         yb,
           gdouble         along)
{
	const gdouble length = pipe->w.length;
	const gdouble top = MAX (ya, yb) + MAX (pipe->w.crest, 0.0f);
	const gdouble up = top - ya;
	const gdouble down = top - yb;
	const gdouble bend = up + down > 0.0 ? length * up / (up + down) : 0.0;

	if (pipe->w.crest <= 0.0f)
		return ya + (yb - ya) * along / length;
	return along < bend ? ya + up * along / bend : top - down * (along - bend) / MAX (length - bend, 1e-9);
}

/* Vapour pressure of what is in the pipe. */
static gdouble
tears_at (LrgBond       *self,
          const gdouble *mass,
          gdouble        temperature)
{
	gdouble most = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
		if (mass[k] > 0.0)
			most = MAX (most, lrg_volatility_get_pressure (self->liquids[k].vol, temperature));
	return most;
}

static void
set_gas_side (Stream        *s,
              const BondEnd *from)
{
	s->rho = from->mix.density;
	s->gamma = from->mix.gamma;
	/* of air; the others are not far from it */
	s->viscosity = 1.81e-5 * pow (MAX (from->mix.temperature, 50.0) / 293.15, 0.7);
}

static void
set_liquid_side (LrgBond *self,
                 Stream  *s)
{
	guint k;

	s->viscosity = 0.0;
	for (k = 0; k < self->n_liquids; k++)
		s->viscosity += s->share[k] * self->liquids[k].liquid->viscosity;
	s->viscosity = MAX (s->viscosity, 1e-6);
}

/* What is at the beginning (0) or the end (1) of a way. */
static void
find_way_end (LrgBond          *self,
              const LrgBondWay *w,
              guint             side,
              BondEnd          *out)
{
	const guint vessel = side == 0 ? w->from : w->to;
	const gint  other = index_of (self, side == 0 ? w->to : w->from);
	gfloat      at[3];
	guint       i;

	memcpy (at, side == 0 ? w->from_point : w->to_point, sizeof at);
	for (i = 0; i < 3 && w->follows && vessel == 0 && other >= 0; i++)
		at[i] += bond_vessel (self, other)->at[i];
	_lrg_bond_find_end (self, vessel, at, out);
}

/* What there can be through way @number. */
static void
add_streams (LrgBond *self,
             guint    number,
             GArray  *ends,
             GArray  *streams)
{
	BondPipe      *pipe = &g_array_index (self->pipes, BondPipe, number);
	const LrgBondWay *w = &pipe->w;
	BondEnd        end[2];
	Stream         s;
	gdouble        open = CLAMP (w->open, 0.0f, 1.0f);
	guint          first = ends->len;
	guint          n;
	guint          i;
	guint          k;

	pipe->drop = 0.0;
	for (k = 0; k < 2; k++)
	{
		find_way_end (self, w, k, &end[k]);
	}
	g_array_append_vals (ends, end, 2);
	if (open < 1e-4 || w->area <= 0.0f)
	{
		pipe->speed = 0.0;
		return;
	}
	memset (&s, 0, sizeof s);
	s.way = number;
	s.end[0] = first;
	s.end[1] = first + 1u;
	s.area = w->area;
	s.low = w->check ? 0.0 : -G_MAXDOUBLE;
	s.high = G_MAXDOUBLE;
	if (w->length <= 0.0f)
	{
		n = w->tall > 0.0f ? BOND_SLICES : 1u;
		s.area = w->area * open / n;
		s.loss = w->loss > 0.0f ? w->loss : HOLE_LOSS;
		for (i = 0; i < n; i++)
		{
			const gdouble off = w->tall * ((i + 0.5) / n - 0.5);
			gdouble       drop;
			guint         from;

			for (k = 0; k < 2; k++)
			{
				s.y[k] = end[k].point[1] + off;
				s.under[k] = s.y[k] < end[k].surface;
				s.p[k] = _lrg_bond_pressure_at (self, &end[k], s.y[k]);
			}
			s.slice = i;
			drop = s.p[0] - s.p[1];
			/* a hole has one height: what is between its two points is in the wall */
			from = drop + (w->pump_flow > 0.0f ? w->pump_pressure : 0.0f) >= 0.0 ? 0u : 1u;
			s.gas = !s.under[from];
			s.drop = drop;
			s.low = w->check || from == 0 ? 0.0 : -G_MAXDOUBLE;
			s.high = from == 0 ? G_MAXDOUBLE : 0.0;
			pipe->drop += drop / n;
			if (s.gas)
				set_gas_side (&s, &end[from]);
			else
			{
				s.rho = liquid_at (self, &end[from], s.y[from], s.share);
				set_liquid_side (self, &s);
			}
			if (s.rho > 0.0 && s.low < s.high)
				g_array_append_val (streams, s);
		}
		return;
	}
	/* a pipe */
	{
		const gdouble volume = volume_of (self, pipe->content);
		const gdouble has = volume / w->area;
		const gdouble mass = mass_of (self, pipe->content);
		const gdouble pump = w->pump_flow > 0.0f ? w->pump_pressure : 0.0;
		gdouble       vapour;
		gdouble       top;

		s.pipe = TRUE;
		s.loss = (w->loss > 0.0f ? w->loss : PIPE_LOSS) + HOLE_LOSS * (1.0 / (open * open) - 1.0);
		for (k = 0; k < 2; k++)
		{
			s.y[k] = end[k].point[1];
			s.under[k] = s.y[k] < end[k].surface;
			s.p[k] = _lrg_bond_pressure_at (self, &end[k], s.y[k]);
		}
		s.drop = s.p[0] - s.p[1];
		pipe->drop = s.drop;
		if (mass < LEAST)
		{
			const guint from = s.drop + pump >= 0.0 ? 0u : 1u;

			if (!s.under[from])
			{
				/* only gas in it */
				s.gas = TRUE;
				set_gas_side (&s, &end[from]);
				s.length = w->length;
				s.low = w->check || from == 0 ? 0.0 : -G_MAXDOUBLE;
				s.high = from == 0 ? G_MAXDOUBLE : 0.0;
				pipe->speed = 0.0;
				if (s.rho > 0.0 && s.low < s.high)
					g_array_append_val (streams, s);
				return;
			}
			s.rho = liquid_at (self, &end[from], s.y[from], s.share);
			pipe->start = from == 0 ? 0.0 : w->length;
		}
		else
		{
			s.rho = mass / volume;
			for (k = 0; k < self->n_liquids; k++)
				s.share[k] = pipe->content[k] / mass;
		}
		set_liquid_side (self, &s);
		s.drop += s.rho * self->gravity * (height_at (pipe, s.y[0], s.y[1], pipe->start)
		                                   - height_at (pipe, s.y[0], s.y[1], MIN (pipe->start + has, w->length)));
		s.length = MAX (has, 0.1 * w->length);
		s.inertia = MAX (has, MAX (0.1 * w->length, pipe->diameter)) / w->area;
		s.had = pipe->speed;
		if (mass < LEAST && !s.under[0])
			s.high = 0.0;
		if (mass < LEAST && !s.under[1])
			s.low = 0.0;
		/* no liquid is drawn over a crest where it would boil */
		if (w->crest > 0.0f && has > 0.5 * w->length)
		{
			const gdouble draw[2] = { s.p[0] + pump, s.p[1] };

			vapour = tears_at (self, s.share, pipe->temperature);
			top = MAX (s.y[0], s.y[1]) + w->crest;
			for (k = 0; k < 2; k++)
			{
				const gdouble left = draw[k] + s.rho * self->gravity * (s.y[k] - top) - vapour;
				/* half of what rubs is before the crest */
				const gdouble most = left > 0.0 ? s.area * sqrt (2.0 * s.rho * left / (0.5 * s.loss + 0.01 * w->length / pipe->diameter)) : 0.0;

				if (k == 0)
					s.high = MIN (s.high, most);
				else
					s.low = MAX (s.low, -most);
			}
		}
		if (s.rho > 0.0 && s.low < s.high)
			g_array_append_val (streams, s);
		else
			pipe->speed = 0.0;
	}
}

/* The volume of gas that would be as soft as a place is: in a room over water that is
 * joined to other water, that rises into it as its air goes, so that what is left of the
 * air does not stand alone against what flows. */
static inline gdouble
yields (const BondEnd *end,
        gdouble        dt)
{
	return end->mix.volume + end->give * dt * end->mix.gamma * MAX (end->mix.pressure, 1.0);
}

/* Pa that a kg of stream @of more in the place at its side adds to the pressure
 * at the side of stream @on that is in the same place. */
static gdouble
press (LrgBond       *self,
       const BondEnd *end,
       const Stream  *of,
       const Stream  *on,
       guint          on_side,
       gboolean       same_pool,
       gdouble        dt)
{
	const gdouble gas = end->finite && end->mix.volume > 0.0 ? end->mix.gamma * MAX (end->mix.pressure, 1.0) / yields (end, dt) : 0.0;
	gdouble       sum = gas / of->rho;

	if (!of->gas && on->under[on_side] && same_pool && end->area > 0.0)
	{
		sum += self->gravity / end->area;
		if (end->vessel >= 0 && bond_vessel (self, end->vessel)->over > 0.0)
			sum += STIFF / bond_vessel (self, end->vessel)->volume / of->rho;
	}
	return sum;
}

/* Solves A x = b of size @n in place; @a has rows of n. */
static void
solve_dense (gdouble *a,
             gdouble *b,
             guint    n)
{
	guint c;
	guint r;
	guint k;

	for (c = 0; c < n; c++)
	{
		guint best = c;

		for (r = c + 1u; r < n; r++)
			if (fabs (a[r * n + c]) > fabs (a[best * n + c]))
				best = r;
		if (fabs (a[best * n + c]) < 1e-300)
		{
			b[c] = 0.0;
			a[c * n + c] = 1.0;
			continue;
		}
		if (best != c)
		{
			for (k = c; k < n; k++)
			{
				const gdouble t = a[c * n + k];

				a[c * n + k] = a[best * n + k];
				a[best * n + k] = t;
			}
			{
				const gdouble t = b[c];

				b[c] = b[best];
				b[best] = t;
			}
		}
		for (r = c + 1u; r < n; r++)
		{
			const gdouble f = a[r * n + c] / a[c * n + c];

			if (f == 0.0)
				continue;
			for (k = c; k < n; k++)
				a[r * n + k] -= f * a[c * n + k];
			b[r] -= f * b[c];
		}
	}
	for (c = n; c > 0; c--)
	{
		gdouble sum = b[c - 1u];

		for (k = c; k < n; k++)
			sum -= a[(c - 1u) * n + k] * b[k];
		b[c - 1u] = sum / a[(c - 1u) * n + c - 1u];
	}
}

/* All streams that hang together, by Newton's method. */
static void
solve_group (LrgBond *self,
             GArray  *ends,
             Stream **s,
             guint    n,
             gdouble  dt)
{
	g_autofree gdouble *m = g_new0 (gdouble, (gsize) n * n);
	g_autofree gdouble *a = g_new (gdouble, (gsize) n * n);
	g_autofree gdouble *rest = g_new (gdouble, n);
	g_autofree gdouble *had = g_new (gdouble, n);
	g_autofree gdouble *slope = g_new (gdouble, n);
	gdouble             error = 0.0;
	guint               turn;
	guint               i;
	guint               j;
	guint               p;
	guint               q;

	for (i = 0; i < n; i++)
	{
		gdouble sum = 0.0;

		for (j = 0; j < n; j++)
			for (p = 0; p < 2; p++)
				for (q = 0; q < 2; q++)
				{
					const BondEnd *here = &g_array_index (ends, BondEnd, s[i]->end[p]);
					const BondEnd *there = &g_array_index (ends, BondEnd, s[j]->end[q]);

					/* two points of one pool are one when they are the same column */
					if (s[i]->space[p] != s[j]->space[q])
						continue;
					if (s[i]->space[p] < 0 && s[i]->end[p] != s[j]->end[q])
						continue;
					m[i * n + j] += (p == q ? 1.0 : -1.0)
					                * press (self, here, s[j], s[i], p, here->vessel >= 0 || s[i]->end[p] == s[j]->end[q], dt);
					(void) there;
				}
		for (j = 0; j < n; j++)
			sum += fabs (m[i * n + j]);
		/* what swings slowly is followed without damping, the rest by its end */
		s[i]->late = s[i]->inertia > 0.0 && dt * dt * sum / s[i]->inertia < 0.05 ? 0.0 : 1.0;
		s[i]->x = CLAMP (g_array_index (self->pipes, BondPipe, s[i]->way).guess[s[i]->slice], s[i]->low, s[i]->high);
	}
	for (turn = 0; turn < 24; turn++)
	{
		gdouble step = 1.0;
		guint   half;
		gdouble now = 0.0;
		gboolean done = TRUE;

		error = 0.0;
		for (i = 0; i < n; i++)
		{
			gdouble drop = s[i]->drop;
			gdouble left;

			for (j = 0; j < n; j++)
				drop -= s[i]->late * m[i * n + j] * s[j]->x * dt;
			left = miss (self, s[i], drop, dt, &rest[i], &slope[i]);
			error += left;
			done = done && left < 1e-3 + 1e-7 * fabs (s[i]->drop);
			had[i] = s[i]->x;
		}
		if (done)
			break;
		for (i = 0; i < n; i++)
			for (j = 0; j < n; j++)
				a[i * n + j] = (i == j ? 1.0 : 0.0) + slope[i] * s[i]->late * m[i * n + j] * dt;
		solve_dense (a, rest, n);
		for (half = 0; half < 6; half++, step *= 0.5)
		{
			now = 0.0;

			for (i = 0; i < n; i++)
				s[i]->x = CLAMP (had[i] + step * rest[i], s[i]->low, s[i]->high);
			for (i = 0; i < n; i++)
			{
				gdouble drop = s[i]->drop;
				gdouble unused[2];

				for (j = 0; j < n; j++)
					drop -= s[i]->late * m[i * n + j] * s[j]->x * dt;
				now += miss (self, s[i], drop, dt, &unused[0], &unused[1]);
			}
			if (now < (1.0 - 0.1 * step) * error)
				break;
		}
		/* it goes round a corner of one of the laws: what is left comes in the next part */
		if (half == 6 && now > 0.9 * error && turn > 4)
			break;
	}
	for (i = 0; i < n; i++)
	{
		if (!isfinite (s[i]->x))
			s[i]->x = 0.0;
		g_array_index (self->pipes, BondPipe, s[i]->way).guess[s[i]->slice] = s[i]->x;
	}
}

static gint
root_of (gint *parent,
         gint  i)
{
	while (parent[i] != i)
		i = parent[i] = parent[parent[i]];
	return i;
}

/* How much of @dt can go by before a place has too much or too little in it. */
static gdouble
limit_step (LrgBond *self,
            GArray  *ends,
            GArray  *streams,
            guint    n_spaces,
            gdouble  dt)
{
	g_autofree gdouble *gas = g_new0 (gdouble, n_spaces + 1u);
	g_autofree gdouble *liquid = g_new0 (gdouble, n_spaces + 1u);
	gdouble             part = 1.0;
	guint               i;
	guint               k;

	for (i = 0; i < streams->len; i++)
	{
		const Stream *s = &g_array_index (streams, Stream, i);

		for (k = 0; k < 2; k++)
			if (s->space[k] >= 0)
			{
				const gdouble in = (k == 0 ? -s->x : s->x) * dt;

				if (s->gas)
					gas[s->space[k]] += in;
				else
					liquid[s->space[k]] += in / s->rho;
			}
	}
	for (i = 0; i < streams->len; i++)
	{
		const Stream *s = &g_array_index (streams, Stream, i);

		for (k = 0; k < 2; k++)
		{
			const BondEnd *e = &g_array_index (ends, BondEnd, s->end[k]);
			const gint     at = s->space[k];
			gdouble        whole;

			if (at < 0)
				continue;
			whole = e->mix.volume + (e->vessel >= 0 ? bond_vessel (self, e->vessel)->wet * bond_vessel (self, e->vessel)->swell : 0.0);
			/* the last trace of a room's air counts for nothing */
			if (gas[at] < 0.0 && e->mix.pressure > 10.0 && (e->vessel >= 0 || e->mix.volume > 1e-3 * e->mix.liquid))
				part = MIN (part, 0.3 * e->mix.total / -gas[at]);
			/* the last of the gas is pressed together in steps */
			if (liquid[at] > 0.0 && e->mix.volume > 3.0 * BOND_LEAST_GAS * whole)
				part = MIN (part, MAX (0.4 * yields (e, dt), BOND_LEAST_GAS * whole) / liquid[at]);
		}
	}
	return part;
}

/* kg in a vessel that are above an opening, with what has come to it in this part. */
static gdouble
stands_over (LrgBond       *self,
             const BondEnd *end,
             gdouble        y,
             gdouble        rho)
{
	const BondVessel *v;

	if (end->vessel < 0)
		return G_MAXDOUBLE;
	v = bond_vessel (self, end->vessel);
	return MAX (v->wet - (y - v->at[1]) * v->area / v->swell, 0.0) * rho;
}

/* How large a part of what there is a stream takes. */
static gdouble
greed (LrgBond      *self,
       GArray       *ends,
       const Stream *s)
{
	const BondEnd *from = &g_array_index (ends, BondEnd, s->end[s->x >= 0.0 ? 0 : 1]);

	if (from->vessel < 0)
		return 0.0;
	return fabs (s->x) / MAX (s->gas ? from->mix.total : bond_vessel (self, from->vessel)->wet * s->rho, 1e-30);
}

/* Moves what stream @s carries in @dt. */
static void
carry (LrgBond *self,
       GArray  *ends,
       Stream  *s,
       gdouble  dt)
{
	BondPipe     *pipe = &g_array_index (self->pipes, BondPipe, s->way);
	const guint   from = s->x >= 0.0 ? 0u : 1u;
	const guint   to = 1u - from;
	const gdouble sign = s->x >= 0.0 ? 1.0 : -1.0;
	BondEnd      *a = &g_array_index (ends, BondEnd, s->end[from]);
	BondEnd      *b = &g_array_index (ends, BondEnd, s->end[to]);
	const gdouble kg = fabs (s->x) * dt;
	const gdouble radius = sqrt (s->area / G_PI);
	gfloat        velocity[3];
	gdouble       moved[BOND_K];
	gdouble       temperature = 293.15;
	gdouble       speed;
	gdouble       length = 0.0;
	guint         k;

	if (s->pipe && !s->gas)
		pipe->speed = s->x;
	if (kg <= 0.0)
		return;
	speed = fabs (s->x) / (s->rho * s->area);
	pipe->fast = MAX (pipe->fast, speed);
	/* a jet draws together behind a sharp edge */
	if (!s->pipe)
		speed *= sqrt (s->loss);
	for (k = 0; k < 3; k++)
	{
		velocity[k] = from == 0 ? pipe->w.direction[k] : 0.0f;
		length += velocity[k] * velocity[k];
	}
	for (k = 0; k < 3 && length <= 0.0; k++)
		velocity[k] = b->point[k] - a->point[k];
	length = sqrt (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
	for (k = 0; k < 3; k++)
		velocity[k] = length > 1e-6 ? (gfloat) (velocity[k] / length * speed) : 0.0f;

	if (s->gas)
	{
		AirMix  mix;
		gdouble part;
		gdouble heat;
		gdouble mass[BOND_N];
		gdouble less[BOND_N];

		if (a->vessel >= 0)
			mix = bond_vessel (self, a->vessel)->mix;
		else if (self->gas != NULL)
			(void) _lrg_air_gas_get_mix (self->gas, a->room, &mix);
		else
			mix = self->outside;
		if (mix.total <= 0.0)
			return;
		part = kg / mix.total;
		if (a->finite)
			part = MIN (part, 0.6);
		if (a->vessel < 0 && a->finite && mix.volume < BOND_FILM * mix.liquid)
			return;
		for (k = 0; k < BOND_N; k++)
			mass[k] = part * mix.mass[k];
		heat = part * mix.total * mix.enthalpy;
		/* out of a room goes what is at that height */
		if (a->vessel < 0 && self->gas != NULL)
			heat = _lrg_air_gas_look_at (self->gas, a->room, s->y[from], part * mix.total, mass);
		for (k = 0; k < BOND_N; k++)
			less[k] = -mass[k];
		_lrg_bond_give_gas (self, a, less, -heat);
		if (s->under[to] && b->vessel < 0)
			_lrg_bond_add_cloud (self, b, mass, heat, 0.0);
		else
			_lrg_bond_give_gas (self, b, mass, heat);
		pipe->gas += sign * part * mix.total;
		for (k = 0; k < 3; k++)
			self->impulse[k] += part * mix.total * velocity[k];
		return;
	}
	if (!s->pipe)
	{
		gdouble got;

		got = take_liquid (self, a, s->y[from], MIN (kg, stands_over (self, a, s->y[from], s->rho)), radius, moved, &temperature);
		if (got <= 0.0)
			return;
		_lrg_bond_give_liquid (self, b, moved, temperature, radius, velocity);
		pipe->liquid += sign * volume_of (self, moved);
		for (k = 0; k < 3; k++)
			self->impulse[k] += got * velocity[k];
		return;
	}
	{
		const gdouble area = pipe->w.area;
		const gdouble whole = pipe->w.length;
		gdouble       in = 0.0;
		gdouble       has;
		gdouble       over;

		if (s->under[from])
			in = take_liquid (self, a, s->y[from], MIN (kg, stands_over (self, a, s->y[from], s->rho)), radius, moved, &temperature);
		if (in > 0.0)
		{
			/* what gas there was before it is pushed through */
			has = volume_of (self, pipe->content) / area;
			_lrg_bond_mix_in (self, pipe->content, &pipe->temperature, moved, temperature);
			pipe->start = from == 0 ? 0.0 : whole - volume_of (self, pipe->content) / area;
			(void) has;
		}
		else
			pipe->start += sign * kg / (s->rho * area);
		has = volume_of (self, pipe->content) / area;
		over = from == 0 ? pipe->start + has - whole : -pipe->start;
		if (in > 0.0 && has > whole)
			over = has - whole;
		if (over > 0.0 && has > 0.0)
		{
			const gdouble part = MIN (over / has, 1.0);

			for (k = 0; k < BOND_K; k++)
			{
				moved[k] = part * pipe->content[k];
				pipe->content[k] -= moved[k];
			}
			if (part > 1.0 - 1e-9)
				memset (pipe->content, 0, sizeof pipe->content);
			_lrg_bond_give_liquid (self, b, moved, pipe->temperature, radius, velocity);
			for (k = 0; k < 3; k++)
				self->impulse[k] += mass_of (self, moved) * velocity[k];
		}
		has = volume_of (self, pipe->content) / area;
		pipe->start = CLAMP (pipe->start, 0.0, MAX (whole - has, 0.0));
		pipe->liquid += s->x * dt / s->rho;
	}
}

/* Liquid over a hole in a bottom and gas under it change places, when the hole is
 * wider than a drop can hang in: a cylinder without a bottom is empty after
 * 3.0 L / sqrt (g D), a bottle after (D / d)^2.5 of that (Clanet and Searby 2004). */
static void
gurgle (LrgBond        *self,
        GArray         *ends,
        const BondPipe *pipe,
        const Stream   *s,
        gdouble         dt)
{
	const LrgBondWay *w = &pipe->w;
	guint             up;

	if (s->pipe || w->tall > 0.0f || w->check || fabsf (w->direction[1]) < 0.7f)
		return;
	/* the direction is from @from to @to */
	up = w->direction[1] < 0.0f ? 0u : 1u;
	if (s->under[up] && !s->under[1u - up])
	{
		BondEnd      *a = &g_array_index (ends, BondEnd, s->end[up]);
		BondEnd      *b = &g_array_index (ends, BondEnd, s->end[1u - up]);
		gdouble       share[BOND_K];
		const gdouble rho = liquid_at (self, a, s->y[up], share);
		const gdouble d = pipe->diameter * sqrt (CLAMP (w->open, 0.0f, 1.0f));
		gdouble       tension = 0.0;
		gdouble       still;
		gdouble       volume;
		gdouble       moved[BOND_K];
		gdouble       temperature;
		gdouble       heat;
		AirMix        mix;
		gdouble       mass[BOND_N];
		gdouble       less[BOND_N];
		gdouble       part;
		guint         k;

		for (k = 0; k < self->n_liquids; k++)
			tension += share[k] * self->liquids[k].liquid->surface_tension;
		if (a->vessel < 0 || rho <= 0.0 || d < 3.68 * sqrt (tension / (rho * self->gravity)))
			return;
		/* not while one of them streams */
		still = 1.0 - fabs (s->p[0] - s->p[1]) / (rho * self->gravity * d);
		if (still <= 0.0)
			return;
		volume = still * 0.25 * G_PI / 3.0 * pow (d, 2.5) * sqrt (self->gravity) * dt;
		volume = take_liquid (self, a, s->y[up], volume * rho, 0.5 * d, moved, &temperature) / rho;
		if (volume <= 0.0)
			return;
		_lrg_bond_give_liquid (self, b, moved, temperature, 0.5 * d, NULL);
		if (b->vessel >= 0)
			mix = bond_vessel (self, b->vessel)->mix;
		else if (self->gas != NULL)
			(void) _lrg_air_gas_get_mix (self->gas, b->room, &mix);
		else
			mix = self->outside;
		part = MIN (volume / mix.volume, b->finite ? 0.5 : 1e9);
		for (k = 0; k < BOND_N; k++)
			mass[k] = part * mix.mass[k];
		heat = part * mix.total * mix.enthalpy;
		if (b->vessel < 0 && self->gas != NULL)
			heat = _lrg_air_gas_look_at (self->gas, b->room, b->point[1], part * mix.total, mass);
		for (k = 0; k < BOND_N; k++)
			less[k] = -mass[k];
		_lrg_bond_give_gas (self, b, less, -heat);
		_lrg_bond_give_gas (self, a, mass, heat);
		((BondPipe *) pipe)->liquid += (up == 0 ? 1.0 : -1.0) * volume;
		((BondPipe *) pipe)->gas -= (up == 0 ? 1.0 : -1.0) * part * mix.total;
	}
}

/* Water follows the air that has left a room, or gives way to what came, as far as it can
 * in @dt: LrgLiquidFlow does it, this is what the ways of the next part feel of it.  It
 * changes neither the entropy of the air nor how much water there is, and by those alone
 * the floors find the pressure. */
static void
ease_rooms (LrgBond *self,
            GArray  *ends,
            GArray  *streams,
            gdouble  dt)
{
	guint i;
	guint k;

	for (i = 0; i < streams->len; i++)
		for (k = 0; k < 2; k++)
		{
			const Stream  *s = &g_array_index (streams, Stream, i);
			BondEnd       *e = &g_array_index (ends, BondEnd, s->end[k]);
			AirMix         mix;
			gdouble        v;
			guint          turn;

			if (e->vessel >= 0 || !e->finite || e->give <= 0.0 || self->gas == NULL)
				continue;
			(void) _lrg_air_gas_get_mix (self->gas, e->room, &mix);
			if (!(mix.pressure > 1.0) || !(mix.volume > 0.0))
				continue;
			/* v + give dt (p0 - p (v)) = what it had: Newton, from below */
			v = mix.volume;
			for (turn = 0; turn < 30; turn++)
			{
				const gdouble p = mix.pressure * pow (mix.volume / v, mix.gamma);
				const gdouble miss = v - mix.volume - e->give * dt * (p - e->mix.pressure);
				const gdouble step = miss / (1.0 + e->give * dt * mix.gamma * p / v);

				v = MAX (v - step, 0.2 * v);
				if (fabs (step) < 1e-9 * v)
					break;
			}
			self->work += _lrg_air_gas_set_liquid (self->gas, e->room, mix.liquid + mix.volume - v);
			/* once */
			e->give = 0.0;
		}
	(void) ends;
}

/* Lets everything flow for up to @dt; returns for how long. */
static gdouble
flow_all (LrgBond *self,
          gdouble  dt,
          gboolean hurry)
{
	g_autoptr(GArray)  ends = g_array_new (FALSE, FALSE, sizeof (BondEnd));
	g_autoptr(GArray)  streams = g_array_new (FALSE, FALSE, sizeof (Stream));
	g_autoptr(GArray)  rooms = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree gint   *parent = NULL;
	g_autofree Stream **group = NULL;
	g_autofree guint  *order = NULL;
	guint              n_spaces;
	guint              tries;
	guint              i;
	guint              k;

	for (i = 0; i < self->pipes->len; i++)
		add_streams (self, i, ends, streams);
	if (streams->len == 0)
		return dt;
	for (i = 0; i < streams->len; i++)
	{
		Stream *s = &g_array_index (streams, Stream, i);

		for (k = 0; k < 2; k++)
		{
			const BondEnd *e = &g_array_index (ends, BondEnd, s->end[k]);
			guint          at;

			s->space[k] = -1;
			if (e->vessel >= 0)
				s->space[k] = e->vessel;
			else if (e->finite)
			{
				for (at = 0; at < rooms->len && g_array_index (rooms, guint, at) != e->room; at++)
					;
				if (at == rooms->len)
					g_array_append_val (rooms, e->room);
				s->space[k] = (gint) (self->vessels->len + at);
			}
		}
	}
	n_spaces = self->vessels->len + rooms->len;
	/* what has no place in common is worked out apart; slices of a way have their
	 * ends in common */
	parent = g_new (gint, n_spaces + self->pipes->len);
	for (i = 0; i < n_spaces + self->pipes->len; i++)
		parent[i] = (gint) i;
	for (i = 0; i < streams->len; i++)
	{
		const Stream *s = &g_array_index (streams, Stream, i);

		for (k = 0; k < 2; k++)
			if (s->space[k] >= 0)
				parent[root_of (parent, s->space[k])] = root_of (parent, (gint) (n_spaces + s->way));
	}
	group = g_new (Stream *, streams->len);
	for (tries = 0;; tries++)
	{
		gdouble part;

		for (i = 0; i < self->pipes->len; i++)
		{
			const gint root = (gint) (n_spaces + i);
			guint      n = 0;

			/* once for each group: by its first way */
			for (k = 0; k < i; k++)
				if (root_of (parent, (gint) (n_spaces + k)) == root_of (parent, root))
					break;
			if (k < i)
				continue;
			for (k = 0; k < streams->len; k++)
			{
				Stream *s = &g_array_index (streams, Stream, k);

				if (root_of (parent, (gint) (n_spaces + s->way)) == root_of (parent, root))
					group[n++] = s;
			}
			if (n > 0)
				solve_group (self, ends, group, n, dt);
		}
		part = hurry ? 1.0 : limit_step (self, ends, streams, n_spaces, dt);
		if (part >= 1.0 || tries >= 6 || dt < 1e-6)
			break;
		dt *= CLAMP (0.9 * part, 0.05, 0.9);
	}
	/* a small junction passes on what comes to it in the same part: those that take
	 * little of what there is go first */
	order = g_new (guint, streams->len);
	for (i = 0; i < streams->len; i++)
	{
		const gdouble own = greed (self, ends, &g_array_index (streams, Stream, i));

		for (k = i; k > 0 && greed (self, ends, &g_array_index (streams, Stream, order[k - 1u])) > own; k--)
			order[k] = order[k - 1u];
		order[k] = i;
	}
	for (i = 0; i < streams->len; i++)
	{
		Stream *s = &g_array_index (streams, Stream, order[i]);

		carry (self, ends, s, dt);
		gurgle (self, ends, &g_array_index (self->pipes, BondPipe, s->way), s, dt);
	}
	ease_rooms (self, ends, streams, dt);
	return dt;
}

/* ==========================================================================
 * Rooms and floors
 * ========================================================================== */

static BondRoom *
room_of (LrgBond *self,
         guint    room)
{
	guint    at = GPOINTER_TO_UINT (g_hash_table_lookup (self->room_index, GUINT_TO_POINTER (room)));
	BondRoom fresh;

	if (at != 0)
		return &g_array_index (self->rooms, BondRoom, at - 1u);
	memset (&fresh, 0, sizeof fresh);
	fresh.room = room;
	g_array_append_val (self->rooms, fresh);
	g_hash_table_insert (self->room_index, GUINT_TO_POINTER (room), GUINT_TO_POINTER (self->rooms->len));
	return &g_array_index (self->rooms, BondRoom, self->rooms->len - 1u);
}

/* The mark of a column is the number of its room, or with this bit the first of its
 * storeys. */
#define STOREYS 0x80000000u

/* Which rooms a column goes through.  Nearly always it is one. */
static guint32
mark_column (LrgBond            *self,
             const LiquidColumn *c)
{
	const gfloat high = MIN (c->room, 4.0f);
	const gfloat at[3] = { c->floor + MIN (0.1f, 0.5f * high), c->floor + 0.5f * high, c->floor + high - MIN (0.1f, 0.5f * high) };
	guint        room = 0;
	guint        i;

	for (i = 0; i < 3; i++)
	{
		const gfloat p[3] = { c->point[0], at[i], c->point[2] };
		const guint  here = room_at (self, p);

		if (here == 0 || here >= STOREYS || (i > 0 && here != room))
			break;
		room = here;
	}
	/* what goes on further up than was looked */
	if (i == 3 && c->room > 4.0f)
	{
		const LrgAirRoom *r = lrg_air_snapshot_find_room (self->place, room);

		if (r == NULL || !r->outside)
			i = 0;
	}
	if (i == 3)
		return room;
	{
		/* cell by cell: a room begins and ends with one */
		const guint   first = self->storeys->len;
		const gfloat  cell = lrg_air_snapshot_get_cell_size (self->place, 0);
		gfloat        origin[3];
		guint         n[3];
		gfloat        top;
		gint          y;
		BondStorey    one = { G_MAXFLOAT, 0 };

		lrg_air_snapshot_get_origin (self->place, origin);
		lrg_air_snapshot_get_n_cells (self->place, 0, n);
		top = MIN (c->floor + c->room, origin[1] + (gfloat) n[1] * cell);
		for (y = (gint) floorf ((c->floor - origin[1]) / cell + 0.01f); origin[1] + (gfloat) y * cell < top - 0.01f * cell; y++)
		{
			const gfloat p[3] = { c->point[0], origin[1] + ((gfloat) y + 0.5f) * cell, c->point[2] };
			const guint  here = room_at (self, p);

			if (here == 0 || here == one.room)
				continue;
			if (one.room != 0)
			{
				one.top = origin[1] + (gfloat) y * cell;
				g_array_append_val (self->storeys, one);
			}
			one.room = here;
		}
		one.top = G_MAXFLOAT;
		g_array_append_val (self->storeys, one);
		return STOREYS | first;
	}
}

/* The room of a column at a height. */
guint
_lrg_bond_storey_at (LrgBond *self,
                     guint32  mark,
                     gfloat   y)
{
	const BondStorey *s;

	if ((mark & STOREYS) == 0)
		return mark;
	for (s = &g_array_index (self->storeys, BondStorey, mark & ~STOREYS); y > s->top; s++)
		;
	return s->room;
}

static void
count_surface (BondRoom           *r,
               const LiquidColumn *c)
{
	if (c->full)
		return;
	r->area += c->area;
	if (c->area * (c->point[1] - c->floor) > r->most)
	{
		r->most = c->area * (c->point[1] - c->floor);
		r->point[0] = c->point[0];
		r->point[1] = c->point[1];
		r->point[2] = c->point[2];
	}
}

static gdouble
count_column (const LiquidColumn *c,
              gpointer            data)
{
	LrgBond *self = data;
	guint    over;

	if (*c->mark == 0)
		*c->mark = mark_column (self, c);
	if ((*c->mark & STOREYS) == 0)
	{
		BondRoom *r = room_of (self, *c->mark);

		r->liquid += c->volume;
		r->sunk += c->sunk;
		count_surface (r, c);
		return 0.0;
	}
	over = _lrg_bond_storey_at (self, *c->mark, c->point[1]);
	if (over == 0)
		return 0.0;
	count_surface (room_of (self, over), c);
	room_of (self, over)->sunk += c->sunk;
	/* through a hatch: each has what is in it, and the one on top what is too much */
	{
		const BondStorey *s = &g_array_index (self->storeys, BondStorey, *c->mark & ~STOREYS);
		gdouble           left = c->volume;
		gfloat            from = c->floor;

		for (; s->top < c->point[1]; s++)
		{
			const gdouble has = c->area * MAX (s->top - from, 0.0f);

			room_of (self, s->room)->liquid += has;
			left -= has;
			from = s->top;
		}
		room_of (self, s->room)->liquid += left;
	}
	return 0.0;
}

static guint
pocket_at (const gfloat *point,
           guint32       mark,
           gpointer      data)
{
	LrgBond    *self = data;
	const guint room = mark != 0 ? _lrg_bond_storey_at (self, mark, point[1]) : room_at (self, point);
	const guint at = room != 0 ? GPOINTER_TO_UINT (g_hash_table_lookup (self->room_index, GUINT_TO_POINTER (room))) : 0;

	return at != 0 ? g_array_index (self->rooms, BondRoom, at - 1u).pocket : 0;
}

static BondTie *
tie_of (LrgBond *self,
        guint    room)
{
	BondTie *tie = g_hash_table_lookup (self->ties, GUINT_TO_POINTER (room));

	if (tie == NULL)
	{
		tie = g_new0 (BondTie, 1);
		g_hash_table_insert (self->ties, GUINT_TO_POINTER (room), tie);
	}
	return tie;
}

/* The floors have flowed: the air is as they left it. */
static void
floors_pressed (const LiquidPocket *pockets,
                guint               n,
                gpointer            data)
{
	LrgBond *self = data;
	guint    i;

	for (i = 0; i < self->rooms->len && self->gas != NULL; i++)
	{
		const BondRoom *r = &g_array_index (self->rooms, BondRoom, i);
		BondTie        *tie;
		AirMix          mix;

		if (r->pocket == 0 || r->pocket > n || !_lrg_air_gas_get_mix (self->gas, r->room, &mix))
			continue;
		tie = tie_of (self, r->room);
		tie->give = pockets[r->pocket - 1u].give;
		tie->vacancy = pockets[r->pocket - 1u].vacancy - pockets[r->pocket - 1u].gained;
		tie->known = TRUE;
		self->work += _lrg_air_gas_set_liquid (self->gas, r->room, mix.liquid + mix.volume - pockets[r->pocket - 1u].left);
	}
}

/* What rooms hold, by the floors in them. */
static gdouble
count_space (const LiquidColumn *c,
             gpointer            data)
{
	LrgBond          *self = data;
	const BondStorey *s;
	gfloat            from = c->floor;

	if (*c->mark == 0)
		*c->mark = mark_column (self, c);
	if ((*c->mark & STOREYS) == 0)
	{
		tie_of (self, *c->mark)->space += c->volume;
		return 0.0;
	}
	for (s = &g_array_index (self->storeys, BondStorey, *c->mark & ~STOREYS); from < c->point[1]; s++)
	{
		const gfloat top = MIN (s->top, c->point[1]);

		if (s->room != 0)
			tie_of (self, s->room)->space += c->area * MAX (top - from, 0.0f);
		from = MAX (from, top);
		if (s->top >= c->point[1])
			break;
	}
	return 0.0;
}

/* m3 of what bodies take in the liquid of a room that its air does not feel.  Bodies are no
 * walls to the air: a crate had its room of it before it fell into the water, and nothing
 * is pressed together when it does.  Once the room is nearly full there is only what the
 * floors count, and it comes to that by and by. */
static gdouble
had_before (gdouble whole,
            gdouble liquid,
            gdouble sunk)
{
	return CLAMP (((whole - liquid) / MAX (whole, 1e-9) - 0.1) / 0.3, 0.0, 1.0) * MAX (sunk, 0.0);
}

/* m3 that a room has beside its liquid.  The grid of the air and the floors count
 * walls that are off the lattice each in its way: that matters once it is nearly full. */
static gdouble
vacancy_of (LrgBond      *self,
            guint         room,
            const AirMix *mix,
            gdouble       liquid,
            gdouble       sunk)
{
	const gdouble  whole = mix->volume + mix->liquid;
	const BondTie *tie;

	if (whole - liquid > 0.1 * whole)
		return whole - liquid + had_before (whole, liquid, sunk);
	if (!self->counted)
	{
		self->counted = TRUE;
		_lrg_liquid_flow_visit_floors (self->flow, count_space, self);
	}
	tie = tie_of (self, room);
	return fabs (tie->space - whole) < 0.1 * whole ? tie->space - liquid : whole - liquid;
}

static gdouble
flood_at (const gfloat *center,
          const gfloat *normal,
          gdouble       low,
          gdouble       high,
          gdouble      *out_wet,
          gpointer      data)
{
	LrgBond *self = data;
	gdouble  weight = 0.0;
	guint    side;
	guint    i;
	guint    k;

	for (side = 0; side < 2; side++)
	{
		gfloat          p[3];
		gdouble         surface;
		gdouble         head;
		gdouble         area;
		LrgLiquidSample s;

		for (k = 0; k < 3; k++)
			p[k] = center[k] + (side == 0 ? -0.3f : 0.3f) * normal[k];
		out_wet[side] = -G_MAXDOUBLE;
		if (self->flow != NULL && _lrg_liquid_flow_get_head (self->flow, p, &surface, &head, &area) && head > low)
		{
			out_wet[side] = head;
			weight = MAX (weight, bond_density (self, (guint) self->flow_liquid) * self->gravity);
		}
		for (i = 0; i < self->waters->len; i++)
		{
			const gint k_water = g_array_index (self->water_liquid, gint, i);
			BondEnd    end;

			/* open water is not in rooms */
			gas_at (self, p, &end);
			if (end.finite || !lrg_liquid_field_sample (g_ptr_array_index (self->waters, i), p, &s) || !(s.surface > low))
				continue;
			out_wet[side] = MAX (out_wet[side], (gdouble) s.surface);
			weight = MAX (weight, bond_density (self, (guint) k_water) * self->gravity);
		}
	}
	(void) high;
	return weight;
}

/* kg that taps, drains, rain and open sides moved without asking, those that went counted
 * above 0. */
static gdouble
strayed (LrgBond *self)
{
	gdouble added;
	gdouble left;
	gdouble spilled;

	if (self->flow == NULL)
		return 0.0;
	lrg_liquid_flow_get_passed_volume (self->flow, &added, &left, &spilled);
	return (left + spilled - added + self->flow_given) * bond_density (self, (guint) self->flow_liquid);
}

/* Another picture of the place: what is known of a room holds as long as it is as large as it
 * was.  Something moves in most levels all the time, and in a room that is nearly full what
 * the walls count is not the air there is: water under some bars gives in as well. */
static void
forget_changed (LrgBond *self)
{
	GHashTableIter iter;
	gpointer       room;
	gpointer       value;

	g_hash_table_iter_init (&iter, self->ties);
	while (g_hash_table_iter_next (&iter, &room, &value))
	{
		BondTie *tie = value;
		AirMix   mix;

		if (lrg_air_snapshot_find_room (self->place, GPOINTER_TO_UINT (room)) == NULL
		    || !_lrg_air_gas_get_mix (self->gas, GPOINTER_TO_UINT (room), &mix)
		    || fabs (mix.volume + mix.liquid - tie->whole) > 1e-6 * tie->whole)
		{
			g_hash_table_iter_remove (&iter);
			continue;
		}
		/* that is counted again */
		tie->space = 0.0;
	}
}

/* What the liquid on the floors takes of the rooms. */
static void
join_floors (LrgBond *self)
{
	guint i;

	g_array_set_size (self->rooms, 0);
	g_hash_table_remove_all (self->room_index);
	if (self->flow == NULL || self->gas == NULL || self->place == NULL)
		return;
	if (self->marked_flow != self->flow || self->marked_place != _lrg_air_snapshot_get_number (self->place))
	{
		_lrg_liquid_flow_clear_marks (self->flow);
		g_array_set_size (self->storeys, 0);
		if (self->marked_flow != self->flow)
			g_hash_table_remove_all (self->ties);
		forget_changed (self);
		self->counted = FALSE;
		self->marked_flow = self->flow;
		self->marked_place = _lrg_air_snapshot_get_number (self->place);
	}
	_lrg_liquid_flow_visit (self->flow, count_column, self);
	/* rooms that ran dry too */
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (self->place); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (self->place, i);
		const guint       at = GPOINTER_TO_UINT (g_hash_table_lookup (self->room_index, GUINT_TO_POINTER (room->id)));
		const gdouble     liquid = at != 0 ? g_array_index (self->rooms, BondRoom, at - 1u).liquid : 0.0;
		const gdouble     sunk = at != 0 ? g_array_index (self->rooms, BondRoom, at - 1u).sunk : 0.0;
		BondTie          *tie;
		AirMix            mix;
		gdouble           vacancy;

		if (room->outside || !_lrg_air_gas_get_mix (self->gas, room->id, &mix))
			continue;
		tie = g_hash_table_lookup (self->ties, GUINT_TO_POINTER (room->id));
		if (at == 0 && tie == NULL)
		{
			self->work += _lrg_air_gas_set_liquid (self->gas, room->id, 0.0);
			continue;
		}
		vacancy = vacancy_of (self, room->id, &mix, liquid, sunk);
		tie = tie_of (self, room->id);
		/* what came and went since, taps and rain; how much air there is is known */
		self->work += _lrg_air_gas_set_liquid (self->gas, room->id, mix.liquid + mix.volume
		                                       - (tie->known ? MAX (mix.volume + vacancy - tie->vacancy, 1e-3 * mix.volume) : vacancy));
		tie->vacancy = vacancy;
		tie->whole = mix.volume + mix.liquid;
		tie->known = TRUE;
	}
}

/* The closed rooms press on the floors; one that nothing flows in yet will when it
 * does. */
static void
press_floors (LrgBond *self)
{
	g_autoptr(GArray) pockets = NULL;
	guint             i;

	if (self->flow == NULL)
		return;
	if (self->gas == NULL || self->place == NULL)
	{
		_lrg_liquid_flow_set_pockets (self->flow, NULL, NULL, NULL, NULL, 0);
		return;
	}
	pockets = g_array_new (FALSE, TRUE, sizeof (LiquidPocket));
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (self->place) && lrg_liquid_flow_get_n_wet (self->flow, NULL) > 0; i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (self->place, i);
		const BondTie    *tie;
		LiquidPocket      p;
		AirMix            mix;
		AirMix            out;

		if (room->outside || !_lrg_air_gas_get_mix (self->gas, room->id, &mix) || pockets->len >= G_MAXUINT16 - 1u)
			continue;
		(void) _lrg_air_gas_get_mix (self->gas, 0, &out);
		memset (&p, 0, sizeof p);
		/* where it is empty its walls hold it, and no air */
		p.pressure = MAX (mix.pressure, 1.0);
		p.excess = p.pressure - (out.pressure - out.density * self->gravity * mix.height);
		p.volume = mix.volume;
		p.gamma = mix.gamma;
		tie = g_hash_table_lookup (self->ties, GUINT_TO_POINTER (room->id));
		p.vacancy = tie != NULL && tie->known ? tie->vacancy : mix.volume;
		g_array_append_val (pockets, p);
		room_of (self, room->id)->pocket = pockets->len;
	}
	_lrg_liquid_flow_set_pockets (self->flow, pocket_at, floors_pressed, self, (const LiquidPocket *) (gpointer) pockets->data, pockets->len);
}

/* Vessels take room in the liquid around them, full or empty: what is in them is not
 * in it. */
static void
float_vessels (LrgBond *self)
{
	guint i;

	for (i = 0; i < self->vessels->len; i++)
	{
		BondVessel     *v = bond_vessel (self, (gint) i);
		LrgLiquidField *field = NULL;
		LrgLiquidSample s;
		gdouble         surface = BOND_DRY;
		guint           k;

		if (self->flow != NULL && !v->apart && lrg_liquid_field_sample (LRG_LIQUID_FIELD (self->flow), v->at, &s)
		    && v->at[1] > s.floor - 0.05f)
		{
			field = LRG_LIQUID_FIELD (self->flow);
			surface = s.surface;
		}
		for (k = 0; k < self->waters->len && !v->apart; k++)
			if (lrg_liquid_field_sample (g_ptr_array_index (self->waters, k), v->at, &s) && s.surface > surface)
			{
				field = g_ptr_array_index (self->waters, k);
				surface = s.surface;
			}
		if (field == NULL || surface <= v->at[1])
			_lrg_liquid_room_leave (&v->room);
		else
			_lrg_liquid_room_tell (&v->room, field, v->at, (gfloat) sqrt (v->area / G_PI), NULL,
			                       MIN (surface - v->at[1], v->height) * v->area);
	}
}

void
lrg_bond_step (LrgBond *self,
               gdouble  dt)
{
	gdouble left = dt;
	gdouble longest;
	guint   most;
	guint   i;

	g_return_if_fail (LRG_IS_BOND (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));

	if (dt <= 0.0)
		return;
	g_array_set_size (self->bursts, 0);
	g_clear_pointer (&self->place, lrg_air_snapshot_unref);
	if (self->gas != NULL)
		self->place = _lrg_air_gas_ref_snapshot (self->gas);
	float_vessels (self);
	join_floors (self);
	/* taps and drains of others change how much there is, not how warm it is */
	if (self->flow != NULL)
	{
		const gdouble now = strayed (self);

		self->energy_left += (now - self->flow_strayed) * _lrg_bond_enthalpy (self, (guint) self->flow_liquid, self->flow_temperature);
		self->flow_strayed = now;
	}
	for (i = 0; i < self->pipes->len; i++)
	{
		BondPipe *p = &g_array_index (self->pipes, BondPipe, i);

		p->liquid = p->gas = p->fast = 0.0;
	}
	longest = MAX (dt / MOST_STEPS, STEP);
	/* from some number on parts are as long as they are asked for: that is still stable */
	most = 16u + 2u * (guint) (dt / longest);
	for (i = 0; left > 1e-12; i++)
		left -= flow_all (self, self->pipes->len > 0 ? MIN (left, longest) : left, i > most);
	for (i = 0; i < self->pipes->len; i++)
	{
		BondPipe *p = &g_array_index (self->pipes, BondPipe, i);

		p->last.liquid = p->liquid / dt;
		p->last.gas = p->gas / dt;
		p->last.speed = p->fast;
		p->last.drop = p->drop;
		p->last.fill = p->w.length > 0.0f && p->w.area > 0.0f
		               ? MIN (volume_of (self, p->content) / (p->w.length * p->w.area), 1.0) : p->liquid != 0.0;
	}
	_lrg_bond_live (self, dt);
	press_floors (self);
	if (self->gas != NULL)
		_lrg_air_gas_flood (self->gas, self->flow != NULL || self->waters->len > 0 ? flood_at : NULL, self);
}

/* ==========================================================================
 * Making and changing it
 * ========================================================================== */

/* What hulls have, all together. */
static void
sum_books (LrgBond   *self,
           BondBooks *out)
{
	GHashTableIter iter;
	gpointer       data;
	gpointer       func;

	memset (out, 0, sizeof *out);
	g_hash_table_iter_init (&iter, self->books);
	while (g_hash_table_iter_next (&iter, &data, &func))
		((BondBooksFunc) func) (out, data);
}

/* What the sums of the ledger are less, or more, than before counts as gone, or as come
 * from outside: they stay what they were. */
static void
book_change (LrgBond             *self,
             const LrgBondLedger *before)
{
	LrgBondLedger now;
	guint         k;

	lrg_bond_get_ledger (self, &now);
	for (k = 0; k < BOND_K; k++)
		self->liquid_left[k] += before->liquid[k] - now.liquid[k] + (before->liquid_left[k] - now.liquid_left[k])
		                        - (before->liquid_made[k] - now.liquid_made[k]);
	for (k = 0; k < BOND_N; k++)
		self->gas_left[k] += before->gas[k] - now.gas[k] + (before->gas_left[k] - now.gas_left[k]) - (before->gas_made[k] - now.gas_made[k]);
	self->energy_left += before->energy - now.energy + (before->energy_left - now.energy_left) - (before->heat - now.heat)
	                     - (before->work - now.work);
}

void
lrg_bond_set_air (LrgBond   *self,
                  LrgAirGas *gas)
{
	g_return_if_fail (LRG_IS_BOND (self) && (gas == NULL || LRG_IS_AIR_GAS (gas)));

	if (gas == self->gas)
		return;
	if (self->gas != NULL)
	{
		LrgBondLedger before;

		/* its rooms go, with the fog in them and the water on their walls */
		lrg_bond_get_ledger (self, &before);
		_lrg_air_gas_flood (self->gas, NULL, NULL);
		g_clear_object (&self->gas);
		self->film = 0.0;
		g_hash_table_remove_all (self->fog);
		book_change (self, &before);
	}
	g_set_object (&self->gas, gas);
	self->marked_flow = NULL;
	g_clear_pointer (&self->place, lrg_air_snapshot_unref);
	if (gas != NULL)
		self->place = _lrg_air_gas_ref_snapshot (gas);
}

/* No vessel is in it any more. */
static void
leave_field (LrgBond        *self,
             LrgLiquidField *field)
{
	guint i;

	for (i = 0; i < self->vessels->len; i++)
		if (bond_vessel (self, (gint) i)->room.field == field)
			_lrg_liquid_room_leave (&bond_vessel (self, (gint) i)->room);
}

void
lrg_bond_set_flow (LrgBond       *self,
                   LrgLiquidFlow *flow,
                   const gchar   *liquid)
{
	LrgBondLedger before;
	gint          number;

	g_return_if_fail (LRG_IS_BOND (self) && (flow == NULL || LRG_IS_LIQUID_FLOW (flow)));

	number = lrg_bond_find_liquid (self, liquid);
	g_return_if_fail (number >= 0);
	if (flow == self->flow && number == self->flow_liquid)
		return;
	if (self->flow != NULL)
	{
		/* the floors go, with what is in their water */
		lrg_bond_get_ledger (self, &before);
		_lrg_liquid_flow_set_pockets (self->flow, NULL, NULL, NULL, NULL, 0);
		leave_field (self, LRG_LIQUID_FIELD (self->flow));
		g_clear_object (&self->flow);
		memset (self->flow_solved, 0, sizeof self->flow_solved);
		book_change (self, &before);
	}
	g_set_object (&self->flow, flow);
	self->flow_liquid = number;
	/* what hulls count as the liquid of the floors is another one from now on */
	if (flow != NULL && self->books != NULL && number != 0)
	{
		BondBooks books;

		sum_books (self, &books);
		self->liquid_left[0] += books.water + books.water_left;
		self->liquid_left[number] -= books.water + books.water_left;
	}
	self->flow_temperature = self->liquids[number].liquid->temperature;
	memset (self->flow_mixed, 0, sizeof self->flow_mixed);
	self->flow_given = flow != NULL ? lrg_liquid_flow_get_volume (flow) : 0.0;
	if (flow != NULL)
	{
		gdouble added;
		gdouble left;
		gdouble spilled;

		lrg_liquid_flow_get_passed_volume (flow, &added, &left, &spilled);
		self->flow_given = added - left - spilled;
		self->flow_strayed = 0.0;
	}
}

void
lrg_bond_add_water (LrgBond        *self,
                    LrgLiquidField *field,
                    const gchar    *liquid)
{
	gint number;

	g_return_if_fail (LRG_IS_BOND (self) && LRG_IS_LIQUID_FIELD (field));

	number = lrg_bond_find_liquid (self, liquid);
	g_return_if_fail (number >= 0);
	lrg_bond_remove_water (self, field);
	g_ptr_array_add (self->waters, g_object_ref (field));
	g_array_append_val (self->water_liquid, number);
}

void
lrg_bond_remove_water (LrgBond        *self,
                       LrgLiquidField *field)
{
	guint at;

	g_return_if_fail (LRG_IS_BOND (self));

	if (!g_ptr_array_find (self->waters, field, &at))
		return;
	leave_field (self, field);
	g_ptr_array_remove_index (self->waters, at);
	g_array_remove_index (self->water_liquid, at);
}

guint
lrg_bond_add_vessel (LrgBond            *self,
                     const gfloat       *position,
                     gdouble             area,
                     gdouble             height,
                     const LrgAirSample *air)
{
	BondVessel v;
	AirMix     with;
	guint      i;

	g_return_val_if_fail (LRG_IS_BOND (self) && position != NULL && liquid_is_finite3 (position), 0);
	g_return_val_if_fail (area > 1e-8 && area <= 1e8 && height > 1e-4 && height <= 1e5, 0);

	memset (&v, 0, sizeof v);
	memcpy (v.at, position, sizeof v.at);
	v.area = area;
	v.height = height;
	v.volume = area * height;
	v.wall = 5.0;
	if (air != NULL)
	{
		gdouble mass[BOND_N];
		gdouble energy = 0.0;

		g_return_val_if_fail (air->temperature > 0.0f && isfinite (air->temperature), 0);
		for (i = 0; i < BOND_N; i++)
		{
			g_return_val_if_fail (air->content[i] >= 0.0f && air->content[i] <= 1e4f, 0);
			mass[i] = air->content[i];
			energy += mass[i] * _lrg_air_species_energy (i, air->temperature);
		}
		_lrg_air_mix (mass, energy, 1.0, &with);
	}
	else
	{
		BondEnd here;

		_lrg_bond_find_end (self, 0, position, &here);
		with = here.mix;
	}
	v.temperature = with.temperature > 100.0 ? with.temperature : 293.15;
	v.id = ++self->next_id;
	fill_gas (self, &v, &with);
	g_array_append_val (self->vessels, v);
	return v.id;
}

void
lrg_bond_remove_vessel (LrgBond *self,
                        guint    vessel)
{
	const gint at = LRG_IS_BOND (self) ? index_of (self, vessel) : -1;
	BondVessel *v;
	guint       i;

	g_return_if_fail (LRG_IS_BOND (self));

	if (at < 0)
		return;
	/* what is in its pipes may run into it */
	for (i = self->pipes->len; i > 0; i--)
	{
		const BondPipe *p = &g_array_index (self->pipes, BondPipe, i - 1u);

		if (p->w.from == vessel || p->w.to == vessel)
			lrg_bond_remove_way (self, p->id);
	}
	v = bond_vessel (self, at);
	_lrg_liquid_room_leave (&v->room);
	leave (self, v->liquid, v->temperature);
	for (i = 0; i < BOND_N; i++)
	{
		self->gas_left[i] += v->gas[i] + v->solved[i];
		self->energy_left += v->solved[i] * _lrg_air_species_energy (i, BOND_COLD);
	}
	self->energy_left += v->energy;
	for (i = 0; i < self->clouds->len; i++)
	{
		BondCloud *c = &g_array_index (self->clouds, BondCloud, i);

		if (c->vessel == at)
			c->vessel = -1;
		else if (c->vessel > at)
			c->vessel--;
	}
	g_array_remove_index (self->vessels, (guint) at);
	g_hash_table_remove (self->keys, GUINT_TO_POINTER (vessel));
}

void
lrg_bond_move_vessel (LrgBond      *self,
                      guint         vessel,
                      const gfloat *position)
{
	gint        at;
	BondVessel *v;

	g_return_if_fail (LRG_IS_BOND (self) && position != NULL);

	at = index_of (self, vessel);
	if (at < 0 || !liquid_is_finite3 (position))
		return;
	v = bond_vessel (self, at);
	memcpy (v->at, position, sizeof v->at);
	_lrg_bond_settle (self, v);
}

void
lrg_bond_set_vessel_displaces (LrgBond *self,
                               guint    vessel,
                               gboolean displaces)
{
	gint at;

	g_return_if_fail (LRG_IS_BOND (self));
	at = index_of (self, vessel);
	if (at >= 0)
		bond_vessel (self, at)->apart = !displaces;
}

void
_lrg_bond_hide_vessel (LrgBond *self,
                       guint    vessel,
                       gboolean hidden)
{
	const gint at = index_of (self, vessel);

	if (at >= 0)
		bond_vessel (self, at)->hidden = hidden;
}

void
lrg_bond_set_heat (LrgBond *self,
                   guint    vessel,
                   gdouble  watts,
                   gdouble  wall)
{
	gint at;

	g_return_if_fail (LRG_IS_BOND (self) && isfinite (watts) && isfinite (wall));

	at = index_of (self, vessel);
	if (at < 0)
		return;
	bond_vessel (self, at)->watts = CLAMP (watts, -1e12, 1e12);
	bond_vessel (self, at)->wall = CLAMP (wall, 0.0, 1e6);
}

gdouble
lrg_bond_fill (LrgBond *self,
               guint    vessel,
               guint    liquid,
               gdouble  mass,
               gdouble  temperature)
{
	gdouble     more[BOND_K] = { 0.0 };
	BondVessel *v;
	AirMix      with;
	gint        at;

	g_return_val_if_fail (LRG_IS_BOND (self) && liquid < self->n_liquids && isfinite (mass), 0.0);
	g_return_val_if_fail (mass <= 0.0 || (temperature > 1.0 && temperature < 1e5), 0.0);

	at = index_of (self, vessel);
	if (at < 0 || mass == 0.0)
		return 0.0;
	v = bond_vessel (self, at);
	with = v->mix;
	if (mass < 0.0)
	{
		mass = MAX (mass, -v->liquid[liquid]);
		v->liquid[liquid] += mass;
	}
	else
	{
		mass = MIN (mass, MAX ((1.0 - 2.0 * BOND_LEAST_GAS) * v->volume - v->wet - v->sunk, 0.0) * bond_density (self, liquid));
		more[liquid] = mass;
		_lrg_bond_mix_in (self, v->liquid, &v->temperature, more, temperature);
	}
	fill_gas (self, v, &with);
	return mass;
}

gboolean
lrg_bond_get_vessel (LrgBond       *self,
                     guint          vessel,
                     LrgBondVessel *out)
{
	const BondVessel *v;
	BondEnd           around;
	gint              at;
	guint             i;

	g_return_val_if_fail (LRG_IS_BOND (self) && out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	at = index_of (self, vessel);
	if (at < 0)
		return FALSE;
	v = bond_vessel (self, at);
	memcpy (out->position, v->at, sizeof out->position);
	out->area = v->area;
	out->height = v->height;
	out->air.pressure = v->mix.pressure + v->over;
	out->air.temperature = (gfloat) v->mix.temperature;
	out->air.density = (gfloat) v->mix.density;
	for (i = 0; i < BOND_N; i++)
		out->air.content[i] = (gfloat) (v->gas[i] / v->mix.volume);
	out->gas_volume = v->mix.volume;
	memcpy (out->liquid, v->liquid, sizeof out->liquid);
	out->liquid_volume = v->wet;
	out->displaced = v->wet > 0.0 ? v->sunk : 0.0;
	out->surface = v->surface;
	out->temperature = v->temperature;
	out->steam = v->steam;
	out->fire = v->fire;
	/* the pressure on its top and bottom from outside, against what is in it */
	_lrg_bond_find_end (self, 0, v->at, &around);
	if (around.surface > v->at[1])
	{
		const gdouble top = MIN (around.surface, v->at[1] + v->height);

		out->lift = around.rho * self->gravity * v->area * (top - v->at[1]);
	}
	out->lift -= mass_of (self, v->liquid) * self->gravity;
	return TRUE;
}

static gboolean
is_way (LrgBond          *self,
        const LrgBondWay *w)
{
	return liquid_is_finite3 (w->from_point) && liquid_is_finite3 (w->to_point) && w->area >= 0.0f && w->area <= 1e6f && w->tall >= 0.0f
	       && w->tall < 1e4f && w->length >= 0.0f && w->length < 1e7f && w->roughness >= 0.0f && isfinite (w->roughness) && w->loss >= 0.0f
	       && isfinite (w->loss) && isfinite (w->crest) && isfinite (w->open) && w->pump_pressure >= 0.0f && isfinite (w->pump_pressure)
	       && w->pump_flow >= 0.0f && isfinite (w->pump_flow) && liquid_is_finite3 (w->direction)
	       && (w->from == 0 || index_of (self, w->from) >= 0) && (w->to == 0 || index_of (self, w->to) >= 0);
}

guint
lrg_bond_add_way (LrgBond          *self,
                  const LrgBondWay *way,
                  gboolean          primed)
{
	BondPipe p;

	g_return_val_if_fail (LRG_IS_BOND (self) && way != NULL, 0);
	g_return_val_if_fail (is_way (self, way), 0);

	memset (&p, 0, sizeof p);
	p.id = ++self->next_id;
	p.w = *way;
	p.diameter = MAX (2.0 * sqrt (way->area / G_PI), 1e-6);
	p.temperature = 293.15;
	if (primed && way->length > 0.0f && way->area > 0.0f)
	{
		BondEnd from;
		gdouble rho;
		gdouble share[BOND_K];

		find_way_end (self, way, 0, &from);
		rho = liquid_at (self, &from, from.point[1], share);
		if (from.surface > from.point[1] && rho > 0.0)
			(void) take_liquid (self, &from, from.point[1], rho * way->area * way->length, 0.5 * p.diameter, p.content, &p.temperature);
	}
	g_array_append_val (self->pipes, p);
	return p.id;
}

static BondPipe *
find_pipe (LrgBond *self,
           guint    number,
           guint   *out_at)
{
	guint i;

	for (i = 0; i < self->pipes->len; i++)
		if (g_array_index (self->pipes, BondPipe, i).id == number)
		{
			if (out_at != NULL)
				*out_at = i;
			return &g_array_index (self->pipes, BondPipe, i);
		}
	return NULL;
}

/* What does not fit into a pipe any more, or all of it, goes to its end. */
static void
empty_pipe (LrgBond  *self,
            BondPipe *p,
            gdouble   keep)
{
	const gdouble volume = volume_of (self, p->content);
	gdouble       moved[BOND_K];
	BondEnd       to;
	guint         k;

	if (volume <= keep)
		return;
	for (k = 0; k < BOND_K; k++)
	{
		moved[k] = p->content[k] * (1.0 - keep / volume);
		p->content[k] -= moved[k];
	}
	find_way_end (self, &p->w, 1, &to);
	_lrg_bond_give_liquid (self, &to, moved, p->temperature, 0.5 * p->diameter, NULL);
}

void
lrg_bond_set_way (LrgBond          *self,
                  guint             number,
                  const LrgBondWay *way)
{
	BondPipe *p;

	g_return_if_fail (LRG_IS_BOND (self) && way != NULL);
	g_return_if_fail (is_way (self, way));

	p = find_pipe (self, number, NULL);
	if (p == NULL)
		return;
	p->w = *way;
	p->diameter = MAX (2.0 * sqrt (way->area / G_PI), 1e-6);
	empty_pipe (self, p, (gdouble) way->area * way->length);
	p->start = CLAMP (p->start, 0.0, MAX (way->length - (way->area > 0.0f ? volume_of (self, p->content) / way->area : 0.0), 0.0));
}

void
lrg_bond_remove_way (LrgBond *self,
                     guint    number)
{
	BondPipe *p;
	guint     at;

	g_return_if_fail (LRG_IS_BOND (self));

	p = find_pipe (self, number, &at);
	if (p == NULL)
		return;
	empty_pipe (self, p, 0.0);
	g_array_remove_index (self->pipes, at);
	g_hash_table_remove (self->keys, GUINT_TO_POINTER (number));
}

static void
free_key (gpointer data)
{
	BondKey *key = data;

	g_free (key->key);
	g_free (key->name);
	g_free (key);
}

void
lrg_bond_set_key (LrgBond     *self,
                  guint        number,
                  const gchar *key,
                  const gchar *name)
{
	BondKey *now;
	gboolean is_pane = FALSE;
	guint    i;

	g_return_if_fail (LRG_IS_BOND (self));

	for (i = 0; i < self->panes->len && !is_pane; i++)
		is_pane = g_array_index (self->panes, BondPane, i).id == number;
	if (!is_pane && index_of (self, number) < 0 && find_pipe (self, number, NULL) == NULL)
		return;
	if (key == NULL && name == NULL)
	{
		g_hash_table_remove (self->keys, GUINT_TO_POINTER (number));
		return;
	}
	now = g_new0 (BondKey, 1);
	now->key = g_strdup (key);
	now->name = g_strdup (name);
	g_hash_table_insert (self->keys, GUINT_TO_POINTER (number), now);
}

gboolean
lrg_bond_get_flow (LrgBond     *self,
                   guint        number,
                   LrgBondFlow *out)
{
	const BondPipe *p;

	g_return_val_if_fail (LRG_IS_BOND (self) && out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	p = find_pipe (self, number, NULL);
	if (p == NULL)
		return FALSE;
	*out = p->last;
	return TRUE;
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

gdouble
lrg_bond_get_pressure (LrgBond      *self,
                       const gfloat *point,
                       gboolean     *out_wet)
{
	BondEnd end;

	g_return_val_if_fail (LRG_IS_BOND (self) && point != NULL, 0.0);

	if (out_wet != NULL)
		*out_wet = FALSE;
	if (!liquid_is_finite3 (point))
		return 0.0;
	_lrg_bond_find_end (self, 0, point, &end);
	if (out_wet != NULL)
		*out_wet = point[1] < end.surface;
	return _lrg_bond_pressure_at (self, &end, point[1]);
}

gdouble
_lrg_bond_find_load (LrgBond      *self,
                     const gfloat *center,
                     const gfloat *normal,
                     const gfloat *up,
                     gdouble       width,
                     gdouble       height,
                     gdouble       reach,
                     gboolean      liquid,
                     gfloat       *out_center)
{
	const guint rows = 32;
	gdouble     sum = 0.0;
	gdouble     lever = 0.0;
	gdouble     large = 0.0;
	guint       i;
	guint       k;

	if (out_center != NULL)
		memcpy (out_center, center, 3 * sizeof *out_center);
	if (!liquid_is_finite3 (center) || !liquid_is_finite3 (normal) || !liquid_is_finite3 (up) || !(width > 0.0) || !(height > 0.0)
	    || !isfinite (width) || !isfinite (height) || !isfinite (reach))
		return 0.0;
	for (i = 0; i < rows; i++)
	{
		const gdouble along = ((i + 0.5) / rows - 0.5) * height;
		gdouble       p[2];
		guint         side;

		for (side = 0; side < 2; side++)
		{
			gfloat  at[3];
			BondEnd end;

			for (k = 0; k < 3; k++)
				at[k] = (gfloat) (center[k] + along * up[k] + (side == 0 ? -reach : reach) * normal[k]);
			_lrg_bond_find_end (self, 0, at, &end);
			/* at the height of the row, on a door that lies as well */
			p[side] = _lrg_bond_pressure_at (self, &end, at[1]);
			if (liquid)
				p[side] -= _lrg_bond_gas_pressure (self, &end, at[1]);
		}
		sum += p[0] - p[1];
		lever += (p[0] - p[1]) * along;
		large += fabs (p[0] - p[1]);
	}
	if (out_center != NULL && fabs (sum) > 1e-6 * large)
	{
		const gdouble along = CLAMP (lever / sum, -0.5 * height, 0.5 * height);

		for (k = 0; k < 3; k++)
			out_center[k] = (gfloat) (center[k] + along * up[k]);
	}
	return sum / rows * width * height;
}

gdouble
lrg_bond_get_load (LrgBond      *self,
                   const gfloat *center,
                   const gfloat *normal,
                   const gfloat *up,
                   gdouble       width,
                   gdouble       height,
                   gdouble       reach,
                   gfloat       *out_center)
{
	g_return_val_if_fail (LRG_IS_BOND (self) && center != NULL && normal != NULL && up != NULL, 0.0);

	return _lrg_bond_find_load (self, center, normal, up, width, height, reach, FALSE, out_center);
}

void
_lrg_bond_set_books (LrgBond       *self,
                     gpointer       data,
                     BondBooksFunc  func)
{
	LrgBondLedger before;

	if (self->books == NULL)
		self->books = g_hash_table_new (NULL, NULL);
	if (func != NULL)
	{
		g_hash_table_insert (self->books, data, func);
		return;
	}
	/* what it has leaves with it */
	lrg_bond_get_ledger (self, &before);
	if (g_hash_table_remove (self->books, data))
		book_change (self, &before);
}

void
lrg_bond_get_ledger (LrgBond       *self,
                     LrgBondLedger *out)
{
	GHashTableIter iter;
	gpointer       value;
	guint          i;
	guint          k;

	g_return_if_fail (LRG_IS_BOND (self) && out != NULL);

	memset (out, 0, sizeof *out);
	memcpy (out->liquid_left, self->liquid_left, sizeof out->liquid_left);
	memcpy (out->liquid_made, self->liquid_made, sizeof out->liquid_made);
	memcpy (out->gas_left, self->gas_left, sizeof out->gas_left);
	memcpy (out->gas_made, self->gas_made, sizeof out->gas_made);
	out->energy_left = self->energy_left;
	out->heat = self->heat;
	out->work = self->work;
	memcpy (out->impulse, self->impulse, sizeof out->impulse);
	for (i = 0; i < self->vessels->len; i++)
	{
		const BondVessel *v = bond_vessel (self, (gint) i);

		for (k = 0; k < BOND_N; k++)
		{
			out->gas[k] += v->gas[k] + v->solved[k];
			out->energy += v->solved[k] * _lrg_air_species_energy (k, BOND_COLD);
		}
		out->energy += v->energy;
		for (k = 0; k < self->n_liquids; k++)
		{
			out->liquid[k] += v->liquid[k];
			out->energy += v->liquid[k] * _lrg_bond_enthalpy (self, k, v->temperature);
		}
	}
	for (i = 0; i < self->pipes->len; i++)
	{
		const BondPipe *p = &g_array_index (self->pipes, BondPipe, i);

		for (k = 0; k < self->n_liquids; k++)
		{
			out->liquid[k] += p->content[k];
			out->energy += p->content[k] * _lrg_bond_enthalpy (self, k, p->temperature);
		}
	}
	for (i = 0; i < self->clouds->len; i++)
	{
		const BondCloud *c = &g_array_index (self->clouds, BondCloud, i);

		for (k = 0; k < BOND_N; k++)
		{
			out->gas[k] += c->gas[k];
			out->energy += c->gas[k] * _lrg_air_species_enthalpy (k, c->temperature);
		}
	}
	for (i = 0; i < self->slicks->len; i++)
	{
		const BondSlick *s = &g_array_index (self->slicks, BondSlick, i);

		out->liquid[s->liquid] += s->mass + s->sprayed;
		out->energy += (s->mass + s->sprayed) * _lrg_bond_enthalpy (self, s->liquid, s->temperature);
	}
	for (i = 0; i < self->panes->len; i++)
	{
		const BondPane *p = &g_array_index (self->panes, BondPane, i);

		out->liquid[0] += p->dew * p->area;
		/* the pane itself belongs to what heat goes into */
		out->energy += p->dew * p->area * _lrg_bond_enthalpy (self, 0, BOND_COLD);
	}
	out->liquid[0] += self->film;
	out->energy += self->film * _lrg_bond_enthalpy (self, 0, BOND_COLD);
	g_hash_table_iter_init (&iter, self->fog);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		out->liquid[0] += ((BondFog *) value)->mass;
		out->energy += ((BondFog *) value)->mass * _lrg_bond_enthalpy (self, 0, BOND_COLD);
	}
	for (k = 0; k < BOND_N; k++)
	{
		out->gas[k] += self->flow_solved[k];
		out->energy += self->flow_solved[k] * _lrg_air_species_energy (k, BOND_COLD);
	}
	if (self->flow != NULL)
	{
		const gdouble mass = _lrg_bond_flow_mass (self);
		const gdouble own = strayed (self);

		out->liquid[self->flow_liquid] += mass;
		out->liquid_left[self->flow_liquid] += own;
		out->energy += mass * _lrg_bond_enthalpy (self, (guint) self->flow_liquid, self->flow_temperature);
		out->energy_left += (own - self->flow_strayed) * _lrg_bond_enthalpy (self, (guint) self->flow_liquid, self->flow_temperature);
	}
	if (self->books != NULL)
	{
		BondBooks books;

		sum_books (self, &books);
		/* it is the water of the floors, where there are any */
		k = self->flow != NULL ? (guint) self->flow_liquid : 0u;
		out->liquid[k] += books.water;
		out->liquid_left[k] += books.water_left;
		for (k = 0; k < BOND_N; k++)
		{
			out->gas[k] += books.gas[k];
			out->gas_left[k] += books.gas_left[k];
		}
		out->energy += books.energy;
		out->energy_left += books.energy_left;
	}
	if (self->gas != NULL)
	{
		gdouble mass[BOND_N];
		gdouble energy;

		gdouble burnt[BOND_N];
		gdouble heat;
		gdouble fuel = 0.0;

		lrg_air_gas_get_total (self->gas, mass, &energy);
		_lrg_air_gas_get_burnt (self->gas, burnt, &heat);
		for (k = 0; k < BOND_N; k++)
		{
			out->gas[k] += mass[k];
			out->gas_made[k] += burnt[k];
			fuel += burnt[k];
		}
		out->energy += energy;
		out->heat += heat;
		/* what solid things gave to it when they burnt came from outside */
		out->gas_made[LRG_AIR_CARBON_DIOXIDE] -= fuel;
		out->gas_left[LRG_AIR_CARBON_DIOXIDE] -= fuel;
	}
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static void
write_number (GString *out,
              gdouble  value)
{
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append_c (out, ' ');
	g_string_append (out, g_ascii_formatd (text, sizeof text, "%.17g", value));
}

static void
write_numbers (GString       *out,
               const gdouble *v,
               guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
		write_number (out, v[i]);
}

/* A key as one word, "=" for none. */
void
_lrg_bond_write_word (GString     *out,
                      const gchar *word)
{
	g_autofree gchar *safe = word != NULL ? g_uri_escape_string (word, NULL, FALSE) : NULL;

	g_string_append_c (out, ' ');
	g_string_append (out, safe != NULL ? safe : "=");
}

static void
write_key (LrgBond *self,
           GString *out,
           guint    number)
{
	const BondKey *key = g_hash_table_lookup (self->keys, GUINT_TO_POINTER (number));

	_lrg_bond_write_word (out, key != NULL ? key->key : NULL);
	_lrg_bond_write_word (out, key != NULL ? key->name : NULL);
}

gchar *
lrg_bond_save (LrgBond *self)
{
	GString       *out;
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;
	guint          i;
	guint          k;

	g_return_val_if_fail (LRG_IS_BOND (self), NULL);

	out = g_string_new ("bond 1");
	for (k = 0; k < self->n_liquids; k++)
		g_string_append_printf (out, "\nliquid %s", self->liquids[k].name);
	for (i = 0; i < self->vessels->len; i++)
	{
		const BondVessel *v = bond_vessel (self, (gint) i);

		g_string_append (out, "\nvessel");
		write_key (self, out, v->id);
		for (k = 0; k < 3; k++)
			write_number (out, v->at[k]);
		write_number (out, v->energy);
		write_number (out, v->temperature);
		write_number (out, v->watts);
		write_number (out, v->wall);
		write_number (out, v->burning ? 1.0 : 0.0);
		write_numbers (out, v->gas, BOND_N);
		write_numbers (out, v->solved, BOND_N);
		write_numbers (out, v->liquid, BOND_K);
	}
	for (i = 0; i < self->pipes->len; i++)
	{
		const BondPipe *p = &g_array_index (self->pipes, BondPipe, i);

		g_string_append (out, "\nway");
		write_key (self, out, p->id);
		write_number (out, p->w.open);
		write_number (out, p->w.pump_pressure);
		write_number (out, p->w.pump_flow);
		write_number (out, p->temperature);
		write_number (out, p->start);
		write_number (out, p->speed);
		write_numbers (out, p->content, BOND_K);
	}
	for (i = 0; i < self->panes->len; i++)
	{
		const BondPane *p = &g_array_index (self->panes, BondPane, i);

		g_string_append (out, "\npane");
		write_key (self, out, p->id);
		write_number (out, p->temperature);
		write_number (out, p->dew);
	}
	for (i = 0; i < self->clouds->len; i++)
	{
		const BondCloud *c = &g_array_index (self->clouds, BondCloud, i);

		g_string_append (out, "\ncloud");
		for (k = 0; k < 3; k++)
			write_number (out, c->at[k]);
		write_number (out, c->temperature);
		write_number (out, c->diameter);
		write_number (out, c->pressure);
		write_number (out, c->spread);
		write_number (out, c->age);
		write_number (out, c->vessel);
		write_numbers (out, c->gas, BOND_N);
	}
	for (i = 0; i < self->slicks->len; i++)
	{
		const BondSlick *s = &g_array_index (self->slicks, BondSlick, i);

		g_string_append (out, "\nslick");
		for (k = 0; k < 3; k++)
			write_number (out, s->at[k]);
		write_number (out, s->liquid);
		write_number (out, s->mass + s->sprayed);
		write_number (out, s->temperature);
		write_number (out, s->radius);
		write_number (out, s->burning ? 1.0 : 0.0);
		write_number (out, s->on_water ? 1.0 : 0.0);
	}
	g_string_append (out, "\nfloors");
	write_number (out, self->flow_temperature);
	write_number (out, self->film);
	write_numbers (out, self->flow_solved, BOND_N);
	g_hash_table_iter_init (&iter, self->fog);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		g_string_append (out, "\nfog");
		write_number (out, GPOINTER_TO_UINT (key));
		write_number (out, ((BondFog *) value)->mass);
	}
	g_string_append_c (out, '\n');
	return g_string_free (out, FALSE);
}

/* Reads exactly @n numbers of at most 1e15. */
static gboolean
read_numbers (const gchar *text,
              gdouble     *out,
              guint        n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		gchar *end;

		out[i] = g_ascii_strtod (text, &end);
		if (end == text || !(fabs (out[i]) <= 1e15))
			return FALSE;
		text = end;
	}
	while (g_ascii_isspace (*text))
		text++;
	return *text == '\0';
}

static gboolean
none_below_0 (const gdouble *v,
              guint          n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (v[i] < 0.0)
			return FALSE;
	return TRUE;
}

gboolean
_lrg_bond_read_word (const gchar **at,
                     gchar       **out)
{
	const gchar *end;

	g_clear_pointer (out, g_free);
	while (**at == ' ')
		(*at)++;
	end = *at + strcspn (*at, " \n");
	if (end == *at)
		return FALSE;
	if (!(end - *at == 1 && **at == '='))
	{
		*out = g_uri_unescape_segment (*at, end, NULL);
		if (*out == NULL)
			return FALSE;
	}
	*at = end;
	return TRUE;
}

/* What a text has of a vessel, way or pane. */
typedef struct
{
	BondKey key;
	gint    to;                     /* which one here it is, -1: none */
	gdouble v[8 + 2 * BOND_N + BOND_K];
} SavedThing;

typedef enum
{
	SAVED_VESSEL,
	SAVED_WAY,
	SAVED_PANE,
	N_SAVED
} SavedKind;

static const struct
{
	const gchar *word;
	guint        n;                 /* numbers */
} saved_kinds[N_SAVED] = {
	{ "vessel", 8 + 2 * BOND_N + BOND_K },
	{ "way", 6 + BOND_K },
	{ "pane", 2 }
};

typedef struct
{
	GArray  *things[N_SAVED];       /* SavedThing */
	GArray  *clouds;
	GArray  *slicks;
	GArray  *fogs;                  /* gdouble, two each */
	gint     number[BOND_K];        /* of its liquids, here */
	guint    n_liquids;
	gdouble  floors[2 + BOND_N];
	gboolean has_floors;
} BondSave;

static void
clear_thing (gpointer data)
{
	SavedThing *thing = data;

	g_free (thing->key.key);
	g_free (thing->key.name);
}

static void
clear_save (BondSave *save)
{
	guint i;

	for (i = 0; i < N_SAVED; i++)
		g_clear_pointer (&save->things[i], g_array_unref);
	g_clear_pointer (&save->clouds, g_array_unref);
	g_clear_pointer (&save->slicks, g_array_unref);
	g_clear_pointer (&save->fogs, g_array_unref);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (BondSave, clear_save)

static gboolean
is_warm (gdouble temperature)
{
	return temperature > 0.0 && temperature < 1e5;
}

static gboolean
read_thing (const gchar *line,
            SavedKind    kind,
            SavedThing  *out)
{
	const gdouble *v = out->v;

	if (!_lrg_bond_read_word (&line, &out->key.key) || !_lrg_bond_read_word (&line, &out->key.name)
	    || !read_numbers (line, out->v, saved_kinds[kind].n))
		return FALSE;
	switch (kind)
	{
	case SAVED_VESSEL:
		return none_below_0 (v + 8, 2 * BOND_N + BOND_K) && v[3] >= 0.0 && is_warm (v[4]) && v[6] >= 0.0;
	case SAVED_WAY:
		return none_below_0 (v, 3) && is_warm (v[3]) && none_below_0 (v + 6, BOND_K);
	default:
		return is_warm (v[0]) && v[1] >= 0.0;
	}
}

/* Reads all of it and changes nothing here. */
static gboolean
read_save (LrgBond     *self,
           const gchar *text,
           BondSave    *out)
{
	g_auto(GStrv) lines = NULL;
	gdouble       v[9 + BOND_N];
	guint         i;
	guint         k;

	memset (out, 0, sizeof *out);
	for (k = 0; k < N_SAVED; k++)
	{
		out->things[k] = g_array_new (FALSE, TRUE, sizeof (SavedThing));
		g_array_set_clear_func (out->things[k], clear_thing);
	}
	out->clouds = g_array_new (FALSE, TRUE, sizeof (BondCloud));
	out->slicks = g_array_new (FALSE, TRUE, sizeof (BondSlick));
	out->fogs = g_array_new (FALSE, FALSE, 2 * sizeof (gdouble));
	if (text == NULL || !g_str_has_prefix (text, "bond 1\n"))
		return FALSE;
	lines = g_strsplit (text, "\n", -1);
	for (i = 1; lines[i] != NULL; i++)
	{
		const gchar *line = lines[i];
		const gsize  word = strcspn (line, " ");

		if (*line == '\0')
			continue;
		for (k = 0; k < N_SAVED; k++)
			if (strlen (saved_kinds[k].word) == word && strncmp (line, saved_kinds[k].word, word) == 0)
				break;
		if (k < N_SAVED)
		{
			SavedThing thing;

			memset (&thing, 0, sizeof thing);
			thing.to = -1;
			if (!read_thing (line + word, k, &thing))
			{
				clear_thing (&thing);
				return FALSE;
			}
			g_array_append_val (out->things[k], thing);
		}
		else if (g_str_has_prefix (line, "liquid "))
		{
			if (out->n_liquids == BOND_K || (out->number[out->n_liquids] = lrg_bond_find_liquid (self, line + 7)) < 0)
				return FALSE;
			out->n_liquids++;
		}
		else if (g_str_has_prefix (line, "cloud "))
		{
			BondCloud c;

			if (!read_numbers (line + 6, v, 9 + BOND_N) || !none_below_0 (v + 3, 5) || !none_below_0 (v + 9, BOND_N) || !is_warm (v[3])
			    || !(v[4] > 0.0) || !(v[5] > 0.0) || v[8] < -1.0 || v[8] >= out->things[SAVED_VESSEL]->len)
				return FALSE;
			memset (&c, 0, sizeof c);
			for (k = 0; k < 3; k++)
				c.at[k] = (gfloat) v[k];
			c.temperature = v[3];
			c.diameter = v[4];
			c.pressure = v[5];
			c.spread = v[6];
			c.age = v[7];
			c.vessel = (gint) v[8];
			memcpy (c.gas, v + 9, sizeof c.gas);
			g_array_append_val (out->clouds, c);
		}
		else if (g_str_has_prefix (line, "slick "))
		{
			BondSlick s;

			if (!read_numbers (line + 6, v, 9) || !none_below_0 (v + 3, 6) || v[3] >= out->n_liquids || !is_warm (v[5]) || !(v[6] > 0.0))
				return FALSE;
			memset (&s, 0, sizeof s);
			for (k = 0; k < 3; k++)
				s.at[k] = (gfloat) v[k];
			s.liquid = (guint) out->number[(guint) v[3]];
			s.mass = v[4];
			s.temperature = v[5];
			s.radius = v[6];
			s.burning = v[7] != 0.0;
			s.on_water = v[8] != 0.0;
			g_array_append_val (out->slicks, s);
		}
		else if (g_str_has_prefix (line, "floors ") && !out->has_floors)
		{
			if (!read_numbers (line + 7, out->floors, 2 + BOND_N) || !none_below_0 (out->floors, 2 + BOND_N) || !is_warm (out->floors[0]))
				return FALSE;
			out->has_floors = TRUE;
		}
		else if (g_str_has_prefix (line, "fog "))
		{
			if (!read_numbers (line + 4, v, 2) || v[0] < 1.0 || v[0] > G_MAXUINT || v[1] < 0.0)
				return FALSE;
			g_array_append_vals (out->fogs, v, 1);
		}
		else
			return FALSE;
	}
	return out->has_floors;
}

gboolean
_lrg_bond_is_save (LrgBond     *self,
                   const gchar *text)
{
	g_auto(BondSave) save = { 0 };

	return read_save (self, text, &save);
}

/* The number of thing @i of a kind. */
static guint
id_of (LrgBond  *self,
       SavedKind kind,
       guint     i)
{
	switch (kind)
	{
	case SAVED_VESSEL: return bond_vessel (self, (gint) i)->id;
	case SAVED_WAY:    return g_array_index (self->pipes, BondPipe, i).id;
	default:           return g_array_index (self->panes, BondPane, i).id;
	}
}

static gchar *
describe (SavedKind      kind,
          const BondKey *key,
          guint          i)
{
	const gchar *name = key == NULL ? NULL : key->name != NULL ? key->name : key->key;

	return name != NULL ? g_strdup_printf ("%s %s", saved_kinds[kind].word, name) : g_strdup_printf ("%s %u", saved_kinds[kind].word, i + 1u);
}

/* Finds out which is which: by key, else by name, and those that have neither one after
 * the other.  What is only on one side gets into @unfit. */
static void
match_things (LrgBond  *self,
              SavedKind kind,
              GArray   *things,
              GPtrArray *unfit)
{
	const guint          n = kind == SAVED_VESSEL ? self->vessels->len : kind == SAVED_WAY ? self->pipes->len : self->panes->len;
	g_autofree gboolean *taken = g_new0 (gboolean, n + 1u);
	guint                pass;
	guint                i;
	guint                k;

	/* all keys first: a name may belong to one that another has the key of */
	for (pass = 0; pass < 3; pass++)
		for (i = 0; i < things->len; i++)
		{
			SavedThing  *thing = &g_array_index (things, SavedThing, i);
			const gchar *want = pass == 0 ? thing->key.key : thing->key.name;

			if (thing->to >= 0 || (pass < 2) != (want != NULL) || (pass == 2 && thing->key.key != NULL))
				continue;
			for (k = 0; k < n && thing->to < 0; k++)
			{
				const BondKey *key = g_hash_table_lookup (self->keys, GUINT_TO_POINTER (id_of (self, kind, k)));

				if (taken[k] || (pass == 2 ? key != NULL : key == NULL || g_strcmp0 (want, pass == 0 ? key->key : key->name) != 0))
					continue;
				thing->to = (gint) k;
				taken[k] = TRUE;
			}
		}
	for (i = 0; i < things->len; i++)
		if (g_array_index (things, SavedThing, i).to < 0)
			g_ptr_array_add (unfit, describe (kind, &g_array_index (things, SavedThing, i).key, i));
	for (k = 0; k < n; k++)
		if (!taken[k])
			g_ptr_array_add (unfit, describe (kind, g_hash_table_lookup (self->keys, GUINT_TO_POINTER (id_of (self, kind, k))), k));
}

/* Puts what a text has of a liquid into @out, no more of it than @volume has room for. */
static void
take_saved (LrgBond        *self,
            const BondSave *save,
            const gdouble  *v,
            gdouble         volume,
            gdouble        *out)
{
	gdouble has;
	guint   k;

	memset (out, 0, BOND_K * sizeof *out);
	for (k = 0; k < save->n_liquids; k++)
		out[save->number[k]] = v[k];
	has = volume_of (self, out);
	for (k = 0; k < BOND_K && has > volume * (1.0 + 1e-6); k++)
		out[k] *= volume / has;
}

/* FALSE when no gas is like that. */
static gboolean
load_vessel (LrgBond        *self,
             const BondSave *save,
             const gdouble  *v,
             BondVessel     *vessel)
{
	BondVessel to = *vessel;
	AirMix     mix;
	gdouble    liquid;
	gdouble    solved = 0.0;
	guint      k;

	for (k = 0; k < 3; k++)
		to.at[k] = (gfloat) v[k];
	to.energy = v[3];
	to.temperature = v[4];
	to.watts = CLAMP (v[5], -1e12, 1e12);
	to.wall = CLAMP (v[6], 0.0, 1e6);
	to.burning = v[7] != 0.0;
	memcpy (to.gas, v + 8, sizeof to.gas);
	memcpy (to.solved, v + 8 + BOND_N, sizeof to.solved);
	take_saved (self, save, v + 8 + 2 * BOND_N, to.volume, to.liquid);
	/* no liquid holds more gas than itself */
	liquid = mass_of (self, to.liquid);
	for (k = 0; k < BOND_N; k++)
		solved += to.solved[k];
	for (k = 0; k < BOND_N && solved > liquid; k++)
		to.solved[k] *= liquid / solved;
	_lrg_air_mix (to.gas, to.energy, MAX (to.volume - volume_of (self, to.liquid), BOND_LEAST_GAS * to.volume), &mix);
	if (mix.total > 0.0 && !(is_warm (mix.temperature) && mix.pressure >= 0.0 && mix.pressure <= MOST_PRESSURE && mix.density <= MOST_DENSITY))
		return FALSE;
	to.mix.volume = 0.0;
	*vessel = to;
	return TRUE;
}

gboolean
lrg_bond_load (LrgBond     *self,
               const gchar *text,
               GStrv       *out_unfit)
{
	g_auto(BondSave)     save = { 0 };
	g_autoptr(GPtrArray) unfit = NULL;
	LrgBondLedger        before;
	gboolean             fine;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_BOND (self), FALSE);

	if (out_unfit != NULL)
		*out_unfit = NULL;
	fine = read_save (self, text, &save);
	if (!fine)
		return FALSE;
	unfit = g_ptr_array_new_with_free_func (g_free);
	lrg_bond_get_ledger (self, &before);
	for (i = 0; i < N_SAVED; i++)
		match_things (self, i, save.things[i], unfit);
	for (i = 0; i < save.things[SAVED_VESSEL]->len; i++)
	{
		SavedThing *thing = &g_array_index (save.things[SAVED_VESSEL], SavedThing, i);

		if (thing->to < 0 || load_vessel (self, &save, thing->v, bond_vessel (self, thing->to)))
			continue;
		g_ptr_array_add (unfit, describe (SAVED_VESSEL, &thing->key, i));
		thing->to = -1;
	}
	for (i = 0; i < save.things[SAVED_WAY]->len; i++)
	{
		const SavedThing *thing = &g_array_index (save.things[SAVED_WAY], SavedThing, i);
		const gdouble    *v = thing->v;
		BondPipe         *to;

		if (thing->to < 0)
			continue;
		to = &g_array_index (self->pipes, BondPipe, thing->to);
		to->w.open = (gfloat) MIN (v[0], 1.0);
		to->w.pump_pressure = (gfloat) v[1];
		to->w.pump_flow = (gfloat) v[2];
		to->temperature = v[3];
		to->speed = v[5];
		take_saved (self, &save, v + 6, (gdouble) to->w.area * to->w.length, to->content);
		to->start = CLAMP (v[4], 0.0, (gdouble) to->w.length);
	}
	for (i = 0; i < save.things[SAVED_PANE]->len; i++)
	{
		const SavedThing *thing = &g_array_index (save.things[SAVED_PANE], SavedThing, i);

		if (thing->to < 0)
			continue;
		g_array_index (self->panes, BondPane, thing->to).temperature = thing->v[0];
		/* what is more than drops that hang there has run down */
		g_array_index (self->panes, BondPane, thing->to).dew = MIN (thing->v[1], 1.0);
	}
	g_array_set_size (self->clouds, 0);
	for (i = 0; i < save.clouds->len; i++)
	{
		BondCloud c = g_array_index (save.clouds, BondCloud, i);

		if (c.vessel >= 0)
			c.vessel = g_array_index (save.things[SAVED_VESSEL], SavedThing, c.vessel).to;
		else
			c.vessel = -2;
		/* bubbles in a vessel that is not here are not here either */
		if (c.vessel == -1)
			continue;
		c.vessel = MAX (c.vessel, -1);
		g_array_append_val (self->clouds, c);
	}
	g_array_set_size (self->slicks, 0);
	for (i = 0; i < save.slicks->len; i++)
	{
		g_array_index (save.slicks, BondSlick, i).id = ++self->next_id;
		g_array_append_val (self->slicks, g_array_index (save.slicks, BondSlick, i));
	}
	self->flow_temperature = save.floors[0];
	self->film = save.floors[1];
	memcpy (self->flow_solved, save.floors + 2, sizeof self->flow_solved);
	g_hash_table_remove_all (self->fog);
	for (i = 0; i < save.fogs->len; i++)
	{
		const gdouble *f = (const gdouble *) (gpointer) save.fogs->data + 2u * i;
		BondFog       *fog = g_new0 (BondFog, 1);

		fog->mass = f[1];
		g_hash_table_insert (self->fog, GUINT_TO_POINTER ((guint) f[0]), fog);
	}
	for (k = 0; k < self->vessels->len; k++)
		_lrg_bond_settle (self, bond_vessel (self, (gint) k));
	/* what was there before has gone, and this has come */
	book_change (self, &before);
	if (out_unfit != NULL && unfit->len > 0)
	{
		g_ptr_array_add (unfit, NULL);
		*out_unfit = (GStrv) g_ptr_array_free (g_steal_pointer (&unfit), FALSE);
	}
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_bond_finalize (GObject *object)
{
	LrgBond *self = LRG_BOND (object);
	guint    k;

	_lrg_bond_drop_tanks (self);
	for (k = 0; k < self->vessels->len; k++)
		_lrg_liquid_room_leave (&bond_vessel (self, (gint) k)->room);
	if (self->gas != NULL)
		_lrg_air_gas_flood (self->gas, NULL, NULL);
	if (self->flow != NULL)
		_lrg_liquid_flow_set_pockets (self->flow, NULL, NULL, NULL, NULL, 0);
	g_clear_object (&self->gas);
	g_clear_object (&self->flow);
	g_clear_pointer (&self->place, lrg_air_snapshot_unref);
	g_ptr_array_unref (self->waters);
	g_array_unref (self->water_liquid);
	g_array_unref (self->vessels);
	g_array_unref (self->pipes);
	g_array_unref (self->clouds);
	g_array_unref (self->slicks);
	g_array_unref (self->panes);
	g_array_unref (self->rooms);
	g_array_unref (self->shown);
	g_array_unref (self->bursts);
	g_clear_pointer (&self->books, g_hash_table_unref);
	g_array_unref (self->listed);
	g_hash_table_unref (self->room_index);
	g_hash_table_unref (self->ties);
	g_array_unref (self->storeys);
	g_hash_table_unref (self->fog);
	g_hash_table_unref (self->keys);
	for (k = 0; k < self->n_liquids; k++)
	{
		g_free (self->liquids[k].name);
		lrg_liquid_free (self->liquids[k].liquid);
		lrg_volatility_free (self->liquids[k].vol);
	}
	G_OBJECT_CLASS (lrg_bond_parent_class)->finalize (object);
}

enum
{
	PROP_0,
	PROP_GRAVITY
};

static void
lrg_bond_get_property (GObject    *object,
                       guint       prop_id,
                       GValue     *value,
                       GParamSpec *pspec)
{
	if (prop_id == PROP_GRAVITY)
		g_value_set_double (value, LRG_BOND (object)->gravity);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_bond_set_property (GObject      *object,
                       guint         prop_id,
                       const GValue *value,
                       GParamSpec   *pspec)
{
	if (prop_id == PROP_GRAVITY)
		LRG_BOND (object)->gravity = g_value_get_double (value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_bond_class_init (LrgBondClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_bond_finalize;
	object_class->get_property = lrg_bond_get_property;
	object_class->set_property = lrg_bond_set_property;

	/**
	 * LrgBond:gravity:
	 *
	 * m/s2, down.  0 in space: no column of water weighs anything.
	 *
	 * Since: 0.36
	 */
	g_object_class_install_property (object_class, PROP_GRAVITY,
	                                 g_param_spec_double ("gravity", NULL, "m/s2", 0.0, 1000.0, 9.81,
	                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_bond_init (LrgBond *self)
{
	LrgAirSample air;
	gdouble      mass[BOND_N];
	gdouble      energy = 0.0;
	guint        i;

	self->waters = g_ptr_array_new_with_free_func (g_object_unref);
	self->water_liquid = g_array_new (FALSE, FALSE, sizeof (gint));
	self->vessels = g_array_new (FALSE, TRUE, sizeof (BondVessel));
	self->pipes = g_array_new (FALSE, TRUE, sizeof (BondPipe));
	self->clouds = g_array_new (FALSE, TRUE, sizeof (BondCloud));
	self->slicks = g_array_new (FALSE, TRUE, sizeof (BondSlick));
	self->panes = g_array_new (FALSE, TRUE, sizeof (BondPane));
	self->rooms = g_array_new (FALSE, TRUE, sizeof (BondRoom));
	self->bursts = g_array_new (FALSE, FALSE, sizeof (BondBurst));
	self->shown = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->listed = g_array_new (FALSE, FALSE, sizeof (LrgBondSlick));
	self->room_index = g_hash_table_new (NULL, NULL);
	self->ties = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->storeys = g_array_new (FALSE, FALSE, sizeof (BondStorey));
	self->fog = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->keys = g_hash_table_new_full (NULL, NULL, NULL, free_key);
	self->gravity = 9.81;
	self->flow_temperature = 293.15;
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.5);
	for (i = 0; i < BOND_N; i++)
	{
		mass[i] = air.content[i];
		energy += mass[i] * _lrg_air_species_energy (i, 293.15);
	}
	_lrg_air_mix (mass, energy, 1.0, &self->outside);
	(void) lrg_bond_find_liquid (self, "water");
}

LrgBond *
lrg_bond_new (void)
{
	return g_object_new (LRG_TYPE_BOND, NULL);
}
