/* lrg-bond-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What goes on between liquid and air without a way: evaporation, boiling, dew,
 * fog, bubbles, solution, and fire on liquids.
 *
 * Whatever changes from one to the other takes its heat along: vapour has the
 * enthalpy of the gas, liquid base + c T, and the difference is the latent heat.
 */

#include "config.h"

#include <complex.h>
#include <math.h>
#include <string.h>

#include "lrg-bond-private.h"
#include "../liquid/lrg-liquid-private.h"

#define GAS_CONSTANT 8314.462618
#define LIFE_STEP    0.1        /* s between looks at floors, walls and slicks */
#define SURFACE_HEAT 5.0        /* W/(m2 K) between liquid and still air */
#define EXCHANGE     5.75e-6    /* m/s: 2.07 cm/h, still lakes (Cole and Caraco 1998) */
#define SPREADS      2e-9       /* m2/s: gas in water */
#define MOST_CLOUDS  512u
#define MOST_DEW     0.1        /* kg/m2: more runs down */
#define FLAME        1710.0     /* K a flame has to be over the air: what cup burners tell, 32 % of nitrogen
                                 * or 21.5 % of carbon dioxide added to air for heptane (NFPA 2001) */
#define THIN         1e-3       /* m: a burning slick on water goes out (Buist, IUPAC 1999) */
#define RADIATES     0.3        /* of the heat of a pool fire: does not go into the air */

static void
to_sample (const AirMix *mix,
           LrgAirSample *out)
{
	guint i;

	memset (out, 0, sizeof *out);
	out->pressure = mix->pressure;
	out->temperature = (gfloat) mix->temperature;
	out->density = (gfloat) mix->density;
	for (i = 0; i < BOND_N; i++)
		out->content[i] = (gfloat) (mix->mass[i] / mix->volume);
}

static gdouble
vapour_pressure_in (const AirMix *mix,
                    guint         species)
{
	return mix->mass[species] / mix->volume * GAS_CONSTANT * mix->temperature / _lrg_air_species_molar (species);
}

/* The gas of a place as it is now. */
static void
renew (LrgBond *self,
       BondEnd *end)
{
	if (end->vessel >= 0)
		end->mix = bond_vessel (self, end->vessel)->mix;
	else if (self->gas != NULL)
		(void) _lrg_air_gas_get_mix (self->gas, end->room, &end->mix);
}

static void
warm_gas (LrgBond       *self,
          const BondEnd *end,
          gdouble        joules)
{
	static const gdouble none[BOND_N] = { 0.0 };

	if (joules != 0.0)
		_lrg_bond_give_gas (self, end, none, joules);
}

/* What the air at @end takes or gives of heat stays in the books: when it is the
 * outside that is what heat went to. */
static void
warm_place (LrgBond       *self,
            const BondEnd *end,
            gboolean       liquid,
            gdouble        joules)
{
	if (liquid && end->liquid >= 0 && !end->sea && _lrg_bond_flow_mass (self) > 0.0)
	{
		self->flow_temperature += joules / (_lrg_bond_flow_mass (self) * self->liquids[self->flow_liquid].vol->heat_capacity);
		return;
	}
	if (!liquid && end->finite)
	{
		warm_gas (self, end, joules);
		return;
	}
	self->heat -= joules;
}

/* ==========================================================================
 * Evaporation and boiling
 * ========================================================================== */

/* Some liquid under some gas. */
typedef struct
{
	gdouble *mass;               /* kg of each liquid */
	gdouble *temperature;
	guint    exposed;            /* bits of those the air touches */
	gdouble  area;
	gdouble  width;
	gdouble  wind;
	BondEnd *over;
	gboolean closed;             /* the gas is no more than is over it: a vessel */
} Surface;

static gdouble
mole_share (LrgBond       *self,
            const gdouble *mass,
            guint          bits,
            guint          k)
{
	/* what gives no vapour counts too: 92 kg/kmol, as glycerol */
	gdouble sum = 0.0;
	gdouble own = 0.0;
	guint   i;

	for (i = 0; i < self->n_liquids; i++)
	{
		const gint    vapour = self->liquids[i].vol->vapour;
		const gdouble moles = bits & 1u << i ? mass[i] / (vapour >= 0 ? _lrg_air_species_molar ((guint) vapour) : 92.0) : 0.0;

		sum += moles;
		if (i == k)
			own = moles;
	}
	return sum > 0.0 ? own / sum : 0.0;
}

/* Turns @kg of liquid @k into vapour, or back. */
static void
turn (LrgBond *self,
      Surface *s,
      guint    k,
      gdouble  kg)
{
	const LrgVolatility *vol = self->liquids[k].vol;
	const guint          vapour = (guint) vol->vapour;
	/* vapour that condenses comes as warm as the gas is */
	const gdouble        with = _lrg_air_species_enthalpy (vapour, kg >= 0.0 ? *s->temperature : s->over->mix.temperature);
	gdouble              gas[BOND_N] = { 0.0 };
	gdouble              capacity;

	/* the last picogram goes along */
	if (s->mass[k] - kg < 1e-12)
		kg = s->mass[k];
	s->mass[k] -= kg;
	capacity = _lrg_bond_capacity (self, s->mass);
	if (capacity > 0.0)
	{
		const gdouble takes = kg * (with - _lrg_bond_enthalpy (self, k, *s->temperature));
		/* the last drop of a pan over a great fire has not that much: the pan gives the rest */
		const gdouble gives = MIN (takes, MAX (*s->temperature - 100.0, 0.0) * capacity);

		*s->temperature -= gives / capacity;
		self->heat += takes - gives;
	}
	else
		/* the last of it: what heat is missing comes from what it lay on */
		self->heat += kg * (with - _lrg_bond_enthalpy (self, k, *s->temperature));
	gas[vapour] = kg;
	_lrg_bond_give_gas (self, s->over, gas, kg * with);
	self->liquid_made[k] -= kg;
	self->gas_made[vapour] += kg;
	renew (self, s->over);
}

/* Lets the surface dry or gain for @dt; returns the kg that evaporated. */
static gdouble
evaporate (LrgBond *self,
           Surface *s,
           gdouble  dt)
{
	gdouble all = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
	{
		LrgVolatility vol = *self->liquids[k].vol;
		LrgAirSample  air;
		gdouble       kg;
		gdouble       room;
		gdouble       have;

		if (vol.vapour < 0 || !(s->exposed & 1u << k) || s->mass[k] <= 0.0 || s->over->mix.pressure < 1.0)
			continue;
		vol.activity *= mole_share (self, s->mass, s->exposed, k);
		to_sample (&s->over->mix, &air);
		kg = lrg_volatility_get_evaporation (&vol, *s->temperature, &air, s->wind, s->width) * s->area * dt;
		have = vapour_pressure_in (&s->over->mix, (guint) vol.vapour);
		if (s->over->finite)
		{
			/* no further than to where the two are even */
			room = (MIN (lrg_volatility_get_pressure (&vol, *s->temperature), 1e9) - have) * s->over->mix.volume
			       * _lrg_air_species_molar ((guint) vol.vapour) / (GAS_CONSTANT * s->over->mix.temperature);
			kg = kg > 0.0 ? MIN (kg, 0.5 * MAX (room, 0.0)) : MAX (kg, 0.5 * MIN (room, 0.0));
		}
		kg = MIN (kg, s->mass[k]);
		/* nor colder than what boils away */
		if (kg > 0.0)
			kg = MIN (kg, MAX (*s->temperature - 200.0, 0.0) * _lrg_bond_capacity (self, s->mass)
			              / lrg_volatility_get_latent_heat (&vol, *s->temperature));
		if (kg == 0.0 || !isfinite (kg))
			continue;
		turn (self, s, k, kg);
		all += kg;
	}
	return all;
}

/* What is hotter than it can be under that pressure boils until it is not. */
static gdouble
boil (LrgBond *self,
      Surface *s,
      gdouble  dt)
{
	gdouble  all = 0.0;
	guint    k;

	for (k = 0; k < self->n_liquids; k++)
	{
		LrgVolatility vol = *self->liquids[k].vol;
		gdouble       capacity;
		gdouble       latent;
		gdouble       rises;
		gdouble       low = 0.0;
		gdouble       high;
		guint         i;

		if (vol.vapour < 0 || s->mass[k] <= 0.0)
			continue;
		vol.activity *= mole_share (self, s->mass, self->liquids[k].vol->mixes ? s->exposed | 1u << k : 1u << k, k);
		if (lrg_volatility_get_pressure (&vol, *s->temperature) <= s->over->mix.pressure)
			continue;
		capacity = _lrg_bond_capacity (self, s->mass);
		latent = lrg_volatility_get_latent_heat (&vol, *s->temperature);
		/* Pa for a kg more in the gas */
		rises = s->over->finite ? GAS_CONSTANT * MAX (*s->temperature, s->over->mix.temperature)
		                          / (_lrg_air_species_molar ((guint) vol.vapour) * s->over->mix.volume) : 0.0;
		high = MIN (s->mass[k], capacity * (*s->temperature - 150.0) / latent);
		for (i = 0; i < 50; i++)
		{
			const gdouble kg = 0.5 * (low + high);
			const gdouble left = capacity - kg * vol.heat_capacity;
			const gdouble t = left > 0.0 ? *s->temperature - kg * latent / left : 0.0;

			if (t > 0.0 && lrg_volatility_get_pressure (&vol, t) > s->over->mix.pressure + kg * rises)
				low = kg;
			else
				high = kg;
		}
		if (low > 0.0)
		{
			turn (self, s, k, low);
			all += low;
		}
	}
	(void) dt;
	return all;
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

/* Whether a flame can live in that air: whether what its oxygen gives makes it hot
 * enough, for all the gas that has to be warmed along. */
static gboolean
feeds_flame (const AirMix *mix)
{
	gdouble moles = 0.0;
	gdouble heat = 0.0;
	guint   i;

	if (mix->pressure < 1e4)
		return FALSE;
	for (i = 0; i < BOND_N; i++)
	{
		const gdouble molar = _lrg_air_species_molar (i);
		const gdouble n = molar > 0.0 ? mix->mass[i] / molar : 0.0;

		moles += n;
		/* J/(mol K) at 1500 K, NIST */
		heat += n * (i == LRG_AIR_CARBON_DIOXIDE ? 58.0 : i == LRG_AIR_WATER_VAPOUR ? 47.0 : i == LRG_AIR_HELIUM ? 20.8 : 35.2);
	}
	return moles > 0.0 && mix->mass[LRG_AIR_OXYGEN] / 31.998 * 13.1e3 * 31.998 / heat >= FLAME;
}

static gdouble
oxygen_share (const AirMix *mix)
{
	LrgAirSample air;

	to_sample (mix, &air);
	return lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN);
}

/* Whether there is vapour enough over the liquid for a spark, or it is hot enough
 * to go on burning. */
static gboolean
can_light (LrgBond       *self,
           guint          k,
           gdouble        temperature,
           gdouble        share,
           const AirMix  *mix)
{
	const LrgVolatility *vol = self->liquids[k].vol;

	if (vol->heat_of_combustion <= 0.0 || !feeds_flame (mix))
		return FALSE;
	if (vol->vapour < 0)
		return temperature >= vol->flash_point;
	{
		LrgAirSample over;
		gdouble      vapour = MIN (share * lrg_volatility_get_pressure (vol, temperature), 0.9 * mix->pressure);
		gboolean     rich;

		/* right at the surface; what is too rich there is right further up */
		lrg_air_sample_init_standard (&over, mix->pressure - vapour, 293.15, 0.0);
		over.content[vol->vapour] = (gfloat) (vapour * _lrg_air_species_molar ((guint) vol->vapour) / (GAS_CONSTANT * 293.15));
		return lrg_air_sample_get_flammability (&over, &rich) >= 1.0 || rich;
	}
}

/* Burns up to @kg of liquid @k at @temperature in the air of @over; returns how
 * much there was oxygen for.  @out_heat: J. */
static gdouble
burn (LrgBond *self,
      BondEnd *over,
      guint    k,
      gdouble  kg,
      gdouble  temperature,
      gdouble *out_heat)
{
	const LrgVolatility *vol = self->liquids[k].vol;
	gdouble              gas[BOND_N] = { 0.0 };
	gdouble              oxygen = vol->heat_of_combustion / 13.1e6;      /* Huggett */
	gdouble              carbon = 0.88 * oxygen;                         /* as petrol has it */
	gdouble              gain;
	guint                i;

	if (vol->vapour >= 0)
		(void) _lrg_air_species_get_burning ((guint) vol->vapour, &oxygen, &carbon);
	if (over->finite)
		kg = MIN (kg, 0.5 * over->mix.mass[LRG_AIR_OXYGEN] / oxygen);
	*out_heat = 0.0;
	if (!(kg > 0.0))
		return 0.0;
	gas[LRG_AIR_OXYGEN] = -kg * oxygen;
	gas[LRG_AIR_CARBON_DIOXIDE] = kg * carbon;
	gas[LRG_AIR_SOOT] = kg * vol->soot;
	gas[LRG_AIR_WATER_VAPOUR] = kg * (1.0 + oxygen - carbon - vol->soot);
	*out_heat = kg * vol->heat_of_combustion;
	gain = *out_heat * (1.0 - RADIATES);
	for (i = 0; i < BOND_N; i++)
	{
		gain += gas[i] * _lrg_air_species_energy (i, 298.15);
		self->gas_made[i] += gas[i];
	}
	self->liquid_made[k] -= kg;
	_lrg_bond_give_gas (self, over, gas, gain);
	/* the heat of the fire, and what the liquid had */
	self->heat += gain - kg * _lrg_bond_enthalpy (self, k, temperature);
	renew (self, over);
	return kg;
}

/* ==========================================================================
 * Bubbles
 * ========================================================================== */

void
_lrg_bond_add_cloud (LrgBond       *self,
                     const BondEnd *end,
                     const gdouble *mass,
                     gdouble        energy,
                     gdouble        diameter)
{
	const gdouble water = end->vessel >= 0 ? bond_vessel (self, end->vessel)->temperature
	                      : end->sea ? (gdouble) self->liquids[end->liquid].liquid->temperature : self->flow_temperature;
	BondCloud    *near = NULL;
	BondCloud     c;
	gdouble       has = 0.0;
	gdouble       best = G_MAXDOUBLE;
	guint         i;

	for (i = 0; i < BOND_N; i++)
		has += mass[i] * _lrg_air_species_enthalpy (i, water);
	/* small bubbles are as warm as the water at once */
	if (end->vessel >= 0)
	{
		const gdouble capacity = _lrg_bond_capacity (self, bond_vessel (self, end->vessel)->liquid);

		if (capacity > 0.0)
			bond_vessel (self, end->vessel)->temperature += (energy - has) / capacity;
	}
	else
		warm_place (self, end, TRUE, energy - has);
	for (i = 0; i < self->clouds->len; i++)
	{
		BondCloud     *o = &g_array_index (self->clouds, BondCloud, i);
		const gdouble  far = hypot (hypot (o->at[0] - end->point[0], o->at[1] - end->point[1]), o->at[2] - end->point[2]);

		if (o->vessel != end->vessel || (self->clouds->len < MOST_CLOUDS && (o->age > 0.1 || far > 0.2)) || far >= best)
			continue;
		best = far;
		near = o;
	}
	if (near != NULL)
	{
		gdouble sum = 0.0;
		gdouble capacity = 0.0;

		/* the two are one: their heat adds up */
		for (i = 0; i < BOND_N; i++)
		{
			sum += mass[i] * _lrg_air_species_enthalpy (i, water) + near->gas[i] * _lrg_air_species_enthalpy (i, near->temperature);
			near->gas[i] += mass[i];
		}
		for (i = 0; i < 20; i++)
		{
			gdouble now = 0.0;
			guint   k;

			capacity = 0.0;
			for (k = 0; k < BOND_N; k++)
			{
				now += near->gas[k] * _lrg_air_species_enthalpy (k, near->temperature);
				capacity += near->gas[k] * (_lrg_air_species_enthalpy (k, near->temperature + 1.0) - _lrg_air_species_enthalpy (k, near->temperature));
			}
			if (capacity <= 0.0)
				break;
			near->temperature += (sum - now) / capacity;
		}
		return;
	}
	memset (&c, 0, sizeof c);
	memcpy (c.at, end->point, sizeof c.at);
	memcpy (c.gas, mass, sizeof c.gas);
	c.temperature = water;
	c.pressure = MAX (_lrg_bond_pressure_at (self, end, end->point[1]), 1.0);
	/* a stream breaks up into bubbles of about that */
	c.diameter = diameter > 0.0 ? CLAMP (diameter, 1e-5, 1.0) : 5e-3;
	c.spread = 0.02;
	c.vessel = end->vessel;
	g_array_append_val (self->clouds, c);
}

static void
raise_clouds (LrgBond *self,
              gdouble  dt)
{
	guint i;
	guint s;

	for (i = self->clouds->len; i > 0; i--)
	{
		BondCloud    *c = &g_array_index (self->clouds, BondCloud, i - 1u);
		const guint   vessel = c->vessel >= 0 ? bond_vessel (self, c->vessel)->id : 0;
		gdouble       left = dt;
		gdouble       energy = 0.0;
		gfloat        p[3];
		BondEnd       end;
		guint         n = 0;

		memcpy (p, c->at, sizeof p);
		if (vessel != 0)
			for (s = 0; s < 3; s++)
				p[s] -= bond_vessel (self, c->vessel)->at[s];
		_lrg_bond_find_end (self, vessel, p, &end);
		while (left > 0.0 && c->at[1] < end.surface && n++ < 200)
		{
			const gdouble    h = MIN (left, 0.05);
			const guint      k = end.vessel >= 0 ? 0 : (guint) end.liquid;
			const LrgLiquid *liquid = self->liquids[k].liquid;
			const gdouble    pressure = _lrg_bond_pressure_at (self, &end, c->at[1]);
			const gdouble    d = c->diameter * cbrt (c->pressure / MAX (pressure, 1.0));
			gdouble          u;
			gdouble          moles = 0.0;
			gdouble          volume;

			/* that takes a while to find, and changes little on the way */
			if (fabs (d - c->speed_of) > 0.01 * d)
			{
				c->speed = MAX (lrg_liquid_bubble_rise_speed (liquid, (gfloat) d, (gfloat) self->gravity), 1e-5);
				c->speed_of = d;
			}
			u = c->speed;

			for (s = 0; s < BOND_N; s++)
				if (_lrg_air_species_molar (s) > 0.0)
					moles += c->gas[s] / _lrg_air_species_molar (s);
			volume = moles * GAS_CONSTANT * c->temperature / MAX (pressure, 1.0);
			/* bubbles push each other apart until a third of the cloud is gas */
			c->spread = MAX (c->spread, cbrt (volume / (0.3 * 4.0 / 3.0 * G_PI)));
			c->share = volume / (4.0 / 3.0 * G_PI * pow (c->spread, 3.0));
			/* its skin gives gas to water that has less of it (Higbie) */
			for (s = 0; s < BOND_N && self->liquids[k].vol->mixes; s++)
			{
				const gdouble holds = c->gas[s] > 0.0 ? lrg_air_species_get_solubility (s, c->temperature) : 0.0;
				gdouble      *into;
				gdouble       wet;
				gdouble       kg;
				gdouble       over;

				if (holds <= 0.0)
					continue;
				if (end.vessel >= 0)
				{
					into = &bond_vessel (self, end.vessel)->solved[s];
					wet = bond_vessel (self, end.vessel)->wet;
				}
				else
				{
					into = &self->flow_solved[s];
					wet = self->flow != NULL ? lrg_liquid_flow_get_volume (self->flow) : 0.0;
				}
				/* the sea has had time to become even with the air */
				over = end.sea ? vapour_pressure_in (&end.mix, s) * holds : *into / MAX (wet, 1e-9);
				kg = 2.0 * sqrt (SPREADS * u / (G_PI * d)) * 6.0 * volume / d * h
				     * (holds * pressure * c->gas[s] / _lrg_air_species_molar (s) / MAX (moles, 1e-30) - over);
				kg = CLAMP (kg, 0.0, 0.5 * c->gas[s]);
				c->gas[s] -= kg;
				if (end.sea)
				{
					self->gas_left[s] += kg;
					self->energy_left += kg * _lrg_air_species_enthalpy (s, c->temperature);
				}
				else
				{
					*into += kg;
					self->heat -= kg * (_lrg_air_species_enthalpy (s, c->temperature) - _lrg_air_species_energy (s, BOND_COLD));
				}
			}
			c->at[1] = (gfloat) MIN (c->at[1] + u * h, end.surface + 1e-3);
			/* a plume of bubbles is about a tenth as wide as it is high (Milgram 1983) */
			c->spread += 0.1 * u * h;
			c->age += h;
			left -= h;
		}
		if (c->at[1] < end.surface)
			continue;
		/* it bursts */
		for (s = 0; s < BOND_N; s++)
			energy += c->gas[s] * _lrg_air_species_enthalpy (s, c->temperature);
		if (end.surface > BOND_DRY)
		{
			BondBurst b;
			gdouble   moles = 0.0;

			for (s = 0; s < BOND_N; s++)
				if (_lrg_air_species_molar (s) > 0.0)
					moles += c->gas[s] / _lrg_air_species_molar (s);
			memcpy (b.at, c->at, sizeof b.at);
			b.volume = moles * GAS_CONSTANT * c->temperature / MAX (end.mix.pressure, 1e3);
			b.diameter = c->diameter * cbrt (c->pressure / MAX (end.mix.pressure, 1e3));
			g_array_append_val (self->bursts, b);
		}
		_lrg_bond_give_gas (self, &end, c->gas, energy);
		g_array_remove_index_fast (self->clouds, i - 1u);
	}
}

void
lrg_bond_release (LrgBond       *self,
                  const gfloat  *point,
                  LrgAirSpecies  species,
                  gdouble        mass,
                  gdouble        temperature,
                  gdouble        diameter)
{
	gdouble gas[BOND_N] = { 0.0 };
	gdouble energy;
	BondEnd end;

	g_return_if_fail (LRG_IS_BOND (self) && point != NULL && liquid_is_finite3 (point) && (guint) species < LRG_AIR_N_SPECIES);
	g_return_if_fail (mass >= 0.0 && mass < 1e9 && temperature > 0.0 && temperature < 2e4 && isfinite (diameter));

	if (mass <= 0.0)
		return;
	_lrg_bond_find_end (self, 0, point, &end);
	gas[species] = mass;
	energy = mass * _lrg_air_species_enthalpy (species, temperature);
	/* it comes from nowhere: the books say so */
	self->gas_left[species] -= mass;
	self->energy_left -= energy;
	if (point[1] < end.surface)
		_lrg_bond_add_cloud (self, &end, gas, energy, diameter);
	else
		_lrg_bond_give_gas (self, &end, gas, energy);
}

gdouble
_lrg_bond_pass_gas (LrgBond       *self,
                    const gfloat  *point,
                    const gdouble *mass,
                    gdouble        temperature,
                    gboolean       takes)
{
	gdouble gas[BOND_N];
	gdouble energy = 0.0;
	gdouble part = 1.0;
	gdouble kg = 0.0;
	BondEnd end;
	guint   i;

	for (i = 0; i < BOND_N; i++)
		kg += mass[i];
	if (!(kg > 0.0))
		return 1.0;
	/* for a place under water that is the gas over it */
	_lrg_bond_find_end (self, 0, point, &end);
	if (takes && end.finite)
	{
		/* no more than there is, of each */
		part = MIN (part, 0.3 * end.mix.total / kg);
		for (i = 0; i < BOND_N; i++)
			if (mass[i] > 0.0)
				part = MIN (part, 0.5 * end.mix.mass[i] / mass[i]);
	}
	for (i = 0; i < BOND_N; i++)
	{
		gas[i] = (takes ? -part : 1.0) * mass[i];
		energy += gas[i] * _lrg_air_species_enthalpy (i, takes ? end.mix.temperature : temperature);
		/* whose it was has it as gone, or as come from outside */
		self->gas_left[i] -= gas[i];
	}
	self->energy_left -= energy;
	if (!takes && point[1] < end.surface)
		_lrg_bond_add_cloud (self, &end, gas, energy, 0.0);
	else
		_lrg_bond_give_gas (self, &end, gas, energy);
	return part;
}

gdouble
_lrg_bond_look_over (LrgBond      *self,
                     const gfloat *point,
                     LrgAirSample *out)
{
	BondEnd end;
	gdouble part[BOND_N];
	gdouble height;
	gdouble warm = 1.0;
	guint   i;

	_lrg_bond_find_end (self, 0, point, &end);
	height = MAX ((gdouble) point[1], end.surface);
	to_sample (&end.mix, out);
	out->pressure = _lrg_bond_gas_pressure (self, &end, height);
	if (!end.finite || !(end.mix.total > 0.0))
	{
		out->outside = TRUE;
		return 0.0;
	}
	/* that of the layer it is in */
	{
		const gdouble enthalpy = _lrg_air_gas_look_at (self->gas, end.room, height, 1.0, part);

		if (end.mix.enthalpy > 0.0 && enthalpy > 0.0)
			warm = enthalpy / end.mix.enthalpy;
	}
	out->temperature = (gfloat) (end.mix.temperature * warm);
	out->density = (gfloat) (end.mix.density / warm);
	for (i = 0; i < BOND_N; i++)
		out->content[i] = (gfloat) (part[i] * end.mix.density / warm);
	return end.mix.volume;
}

const gfloat *
lrg_bond_get_bubbles (LrgBond *self,
                      guint   *out_n)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BOND (self) && out_n != NULL, NULL);

	g_array_set_size (self->shown, 0);
	for (i = 0; i < self->clouds->len; i++)
	{
		const BondCloud *c = &g_array_index (self->clouds, BondCloud, i);
		const gfloat     v[6] = { c->at[0], c->at[1], c->at[2], (gfloat) c->spread, (gfloat) c->diameter, (gfloat) c->share };

		g_array_append_vals (self->shown, v, 6);
	}
	*out_n = self->shown->len;
	return (const gfloat *) (gpointer) self->shown->data;
}

void
lrg_bond_get_muffling (LrgBond      *self,
                       const gfloat *from,
                       const gfloat *to,
                       gfloat       *out_gain)
{
	gdouble way[3];
	gdouble length = 0.0;
	guint   i;
	guint   k;
	guint   band;

	g_return_if_fail (LRG_IS_BOND (self) && from != NULL && to != NULL && out_gain != NULL);

	for (band = 0; band < 8; band++)
		out_gain[band] = 1.0f;
	if (!liquid_is_finite3 (from) || !liquid_is_finite3 (to))
		return;
	for (k = 0; k < 3; k++)
	{
		way[k] = to[k] - from[k];
		length += way[k] * way[k];
	}
	length = sqrt (length);
	for (i = 0; i < self->clouds->len && length > 1e-3; i++)
	{
		const BondCloud *c = &g_array_index (self->clouds, BondCloud, i);
		const LrgLiquid *water = self->liquids[0].liquid;
		const gdouble    a = 0.5 * c->diameter;
		gdouble          along = 0.0;
		gdouble          off = 0.0;
		gdouble          chord;
		gdouble          natural;

		for (k = 0; k < 3; k++)
			along += (c->at[k] - from[k]) * way[k] / length;
		for (k = 0; k < 3; k++)
			off += pow (c->at[k] - from[k] - along * way[k] / length, 2.0);
		if (c->share <= 0.0 || a <= 0.0 || off >= c->spread * c->spread)
			continue;
		chord = sqrt (c->spread * c->spread - off);
		chord = MIN (along + chord, length) - MAX (along - chord, 0.0);
		if (chord <= 0.0)
			continue;
		natural = 2.0 * G_PI * lrg_liquid_bubble_frequency (water, (gfloat) a, 0.0f);
		for (band = 0; band < 8; band++)
		{
			const gdouble  w = 2.0 * G_PI * 62.5 * (1u << band);
			const gdouble  c0 = water->sound_speed;
			complex double k2 = w * w / (c0 * c0) * (1.0 + 3.0 * c->share / (a * a) * c0 * c0
			                                         / (natural * natural - w * w + 2.0 * I * lrg_liquid_bubble_damping (water, (gfloat) a) * w));
			complex double km = csqrt (k2);
			complex double ratio;
			gdouble        gain;

			/* the wave has to die away on its way */
			if (cimag (km) > 0.0)
				km = -km;
			if (fabs (cimag (km)) * chord > 40.0)
			{
				out_gain[band] = 0.0f;
				continue;
			}
			ratio = (1.0 - c->share) * (w / c0) / km;
			gain = 1.0 / cabs (ccos (km * chord) + 0.5 * I * (ratio + 1.0 / ratio) * csin (km * chord));
			out_gain[band] *= (gfloat) MIN (gain, 1.0);
		}
	}
}

/* ==========================================================================
 * Solution
 * ========================================================================== */

/* Liquid takes up what the air over it has, or gives it back, until both are even
 * (Henry); a film at its surface makes that slow. */
static void
dissolve (LrgBond *self,
          BondEnd *over,
          gdouble *solved,
          gdouble  volume,
          gdouble  area,
          gdouble  temperature,
          gdouble  dt)
{
	const gdouble rate = 1.0 - exp (-EXCHANGE * area / MAX (volume, 1e-9) * dt);
	guint         s;

	for (s = 0; s < BOND_N; s++)
	{
		const gdouble holds = lrg_air_species_get_solubility (s, temperature);
		gdouble       gas[BOND_N] = { 0.0 };
		gdouble       kg;
		gdouble       energy;

		if (holds <= 0.0 || (solved[s] <= 0.0 && over->mix.mass[s] <= 0.0))
			continue;
		kg = (holds * vapour_pressure_in (&over->mix, s) * volume - solved[s]) * rate;
		kg = CLAMP (kg, -solved[s], over->finite ? 0.5 * over->mix.mass[s] : G_MAXDOUBLE);
		if (fabs (kg) < 1e-15)
			continue;
		energy = kg * _lrg_air_species_enthalpy (s, kg > 0.0 ? over->mix.temperature : temperature);
		gas[s] = -kg;
		_lrg_bond_give_gas (self, over, gas, -energy);
		solved[s] += kg;
		self->heat -= energy - kg * _lrg_air_species_energy (s, BOND_COLD);
	}
	renew (self, over);
}

/* ==========================================================================
 * Vessels
 * ========================================================================== */

/* Which liquids lie on top. */
static guint
exposed_of (LrgBond       *self,
            const gdouble *mass)
{
	guint   bits = 0;
	guint   mixed = 0;
	gdouble light = G_MAXDOUBLE;
	gdouble weight = 0.0;
	gdouble volume = 0.0;
	guint   k;

	for (k = 0; k < self->n_liquids; k++)
	{
		if (mass[k] <= 0.0)
			continue;
		if (self->liquids[k].vol->mixes)
		{
			mixed |= 1u << k;
			weight += mass[k];
			volume += mass[k] / bond_density (self, k);
		}
		else if (bond_density (self, k) < light)
		{
			light = bond_density (self, k);
			bits = 1u << k;
		}
	}
	return mixed != 0 && weight / volume < light ? mixed : bits;
}

static gboolean
is_open_on_top (LrgBond          *self,
                const BondVessel *v)
{
	guint i;

	for (i = 0; i < self->pipes->len; i++)
	{
		const LrgBondWay *w = &g_array_index (self->pipes, BondPipe, i).w;

		if (w->length <= 0.0f && w->area * w->open > 0.2 * v->area
		    && ((w->from == v->id && w->to == 0 && w->from_point[1] > 0.9 * v->height)
		        || (w->to == v->id && w->from == 0 && w->to_point[1] > 0.9 * v->height)))
			return TRUE;
	}
	return FALSE;
}

/* Heat that goes from something with capacity @a to something with @b in @dt
 * through @conducts W/K, however long that is. */
static gdouble
pass_heat (gdouble from,
           gdouble to,
           gdouble a,
           gdouble b,
           gdouble conducts,
           gdouble dt)
{
	const gdouble both = a > 0.0 && b > 0.0 ? 1.0 / (1.0 / a + 1.0 / b) : 0.0;

	return both > 0.0 ? (from - to) * both * (1.0 - exp (-conducts * dt / both)) : 0.0;
}

/* Heat capacities of gases grow with the temperature, so by that of hot gas it could give
 * more than it has. */
static gdouble
afford (gdouble       joules,
        const AirMix *giver,            /* when more than 0, or NULL */
        const AirMix *other)            /* when less */
{
	if (joules > 0.0 && giver != NULL)
		return MIN (joules, 0.5 * giver->energy);
	if (joules < 0.0 && other != NULL)
		return MAX (joules, -0.5 * other->energy);
	return joules;
}

static gdouble
gas_capacity (const AirMix *mix)
{
	return mix->temperature > 0.0 && mix->gamma > 1.0 ? mix->pressure * mix->volume / (mix->temperature * (mix->gamma - 1.0)) : 0.0;
}

static void
live_vessel (LrgBond *self,
             guint    index,
             gdouble  dt)
{
	BondVessel   *v = bond_vessel (self, (gint) index);
	const gdouble rim = 2.0 * sqrt (G_PI * v->area);
	const gfloat  none[3] = { 0.0f, 0.0f, 0.0f };
	const gboolean open = v->burning || v->watts > 0.0 ? is_open_on_top (self, v) : FALSE;
	gdouble       capacity = _lrg_bond_capacity (self, v->liquid);
	gdouble       wet = MIN (v->wet / v->area, v->height);
	BondEnd       around;
	BondEnd       own;
	Surface       s;
	gdouble       gone = 0.0;
	guint         k;

	_lrg_bond_find_end (self, 0, v->at, &around);
	_lrg_bond_find_end (self, v->id, none, &own);
	own.finite = TRUE;
	/* a burner */
	if (v->watts != 0.0)
	{
		gdouble joules = v->watts * dt;

		if (capacity > 0.0)
		{
			/* a burner is not hotter than that, a cooler not colder */
			joules = CLAMP (joules, MIN ((50.0 - v->temperature) * capacity, 0.0), MAX ((3000.0 - v->temperature) * capacity, 0.0));
			v->temperature += joules / capacity;
		}
		else if (v->mix.temperature < 3000.0 && (joules > 0.0 || v->mix.temperature > 150.0))
			warm_gas (self, &own, joules = CLAMP (joules, -0.2 * v->energy, 0.5 * v->energy + 1.0));
		else
			joules = 0.0;
		self->heat += joules;
	}
	/* through its walls */
	if (v->wall > 0.0)
	{
		const gboolean under = around.surface > v->at[1] + 0.5 * wet;
		const gdouble  outside = under ? (around.sea ? (gdouble) self->liquids[around.liquid].liquid->temperature : self->flow_temperature)
		                               : around.mix.temperature;
		const gdouble  place = !under && around.finite ? gas_capacity (&around.mix) : 1e12;
		gdouble        joules;

		if (outside > 1.0)
		{
			joules = pass_heat (v->temperature, outside, capacity, place, v->wall * (v->area + rim * wet), dt);
			joules = afford (joules, NULL, !under && around.finite ? &around.mix : NULL);
			if (capacity > 0.0)
				v->temperature -= joules / capacity;
			warm_place (self, &around, under, joules);
			renew (self, &around);
			joules = pass_heat (v->mix.temperature, outside, gas_capacity (&v->mix), place, v->wall * (v->area + rim * (v->height - wet)), dt);
			joules = afford (joules, &v->mix, !under && around.finite ? &around.mix : NULL);
			warm_gas (self, &own, -joules);
			warm_place (self, &around, under, joules);
		}
	}
	if (capacity <= 0.0)
	{
		/* what was dissolved is left over */
		gdouble energy = 0.0;

		for (k = 0; k < BOND_N; k++)
			energy += v->solved[k] * _lrg_air_species_energy (k, BOND_COLD);
		_lrg_bond_give_gas (self, &own, v->solved, energy);
		memset (v->solved, 0, sizeof v->solved);
		v->steam = v->fire = 0.0;
		v->burning = FALSE;
		return;
	}
	{
		const gdouble joules = afford (pass_heat (v->temperature, v->mix.temperature, capacity, gas_capacity (&v->mix), SURFACE_HEAT * v->area, dt),
		                               NULL, &v->mix);

		v->temperature -= joules / capacity;
		warm_gas (self, &own, joules);
	}
	renew (self, &own);
	memset (&s, 0, sizeof s);
	s.mass = v->liquid;
	s.temperature = &v->temperature;
	s.exposed = exposed_of (self, v->liquid);
	s.area = v->area;
	s.width = 2.0 * sqrt (v->area / G_PI);
	s.over = &own;
	s.closed = TRUE;
	if (!v->burning)
		gone += evaporate (self, &s, dt);
	gone += boil (self, &s, dt);
	/* its own vapour that has become too cold falls back as drops */
	for (k = 0; k < self->n_liquids; k++)
	{
		const LrgVolatility *vol = self->liquids[k].vol;
		gdouble              much;

		if (vol->vapour < 0 || !(s.exposed & 1u << k) || own.mix.temperature <= 0.0)
			continue;
		much = vapour_pressure_in (&own.mix, (guint) vol->vapour) / MAX (lrg_volatility_get_pressure (vol, own.mix.temperature), 1e-9);
		if (much > 1.0 && v->liquid[k] > 0.0)
		{
			/* its latent heat goes to the gas, so the half is far enough */
			const gdouble kg = 0.3 * (1.0 - 1.0 / much) * own.mix.mass[vol->vapour];
			gdouble       gas[BOND_N] = { 0.0 };
			gdouble       more[BOND_K] = { 0.0 };

			gas[vol->vapour] = -kg;
			more[k] = kg;
			_lrg_bond_give_gas (self, &own, gas, -kg * _lrg_bond_enthalpy (self, k, own.mix.temperature));
			_lrg_bond_mix_in (self, v->liquid, &v->temperature, more, own.mix.temperature);
			self->liquid_made[k] += kg;
			self->gas_made[vol->vapour] -= kg;
			gone -= kg;
			renew (self, &own);
		}
	}
	_lrg_bond_settle (self, v);
	v->steam = gone / dt;
	/* the volume of one liquid with another in it, and of what is dissolved */
	for (k = 0; k < self->n_liquids && !self->liquids[k].vol->mixes; k++)
		;
	if (v->wet > 0.0 && (s.exposed & 1u))
		dissolve (self, &own, v->solved, v->wet, v->area, v->temperature, dt);
	/* fire */
	v->fire = 0.0;
	for (k = 0; k < self->n_liquids; k++)
	{
		const LrgVolatility *vol = self->liquids[k].vol;
		const gdouble        share = mole_share (self, v->liquid, s.exposed, k);
		BondEnd              over = own;
		gdouble              heat;
		gdouble              kg;

		if (!(s.exposed & 1u << k) || v->liquid[k] <= 0.0 || vol->heat_of_combustion <= 0.0)
			continue;
		if (open)
		{
			gfloat p[3] = { v->at[0], v->at[1] + (gfloat) v->height + 0.1f, v->at[2] };

			_lrg_bond_find_end (self, 0, p, &over);
			if (over.surface > p[1])
				v->burning = FALSE;
		}
		if (v->temperature >= vol->fire_point && can_light (self, k, v->temperature, share, &over.mix))
			v->burning = TRUE;
		if (!v->burning || !can_light (self, k, v->temperature, share, &over.mix))
		{
			v->burning = FALSE;
			continue;
		}
		kg = burn (self, &over, k, MIN (lrg_volatility_get_burn_rate (vol, s.width, oxygen_share (&over.mix)) * v->area * dt, v->liquid[k]),
		           v->temperature, &heat);
		v->liquid[k] -= kg;
		v->fire += heat / dt;
		/* its own flames warm it to where it burns by itself */
		{
			const gdouble to = MIN (vol->fire_point, vol->vapour >= 0 ? vol->boiling_point : vol->fire_point);
			const gdouble more = MAX (to - v->temperature, 0.0) * (1.0 - exp (-dt / 120.0));

			v->temperature += more;
			self->heat += more * _lrg_bond_capacity (self, v->liquid);
		}
		_lrg_bond_settle (self, v);
	}
}

/* ==========================================================================
 * Rooms: floors, walls, panes, fog
 * ========================================================================== */

/* kg/(m2 s) of water that go from the air to a surface of @cold K, below 0 when it
 * dries: by the heat that still air brings there (Walton 1983) and Lewis' rule. */
static gdouble
dew_on (LrgBond      *self,
        const AirMix *mix,
        gdouble       cold,
        gdouble      *out_heat)       /* W/(m2 K) */
{
	const LrgVolatility *water = self->liquids[0].vol;
	const gdouble        has = MIN (vapour_pressure_in (mix, LRG_AIR_WATER_VAPOUR), 0.98 * mix->pressure);
	const gdouble        at = MIN (lrg_volatility_get_pressure (water, cold), 0.98 * mix->pressure);
	const gdouble        film = 0.5 * (mix->temperature + cold);
	const gdouble        heat = MAX (1.31 * cbrt (fabs (mix->temperature - cold)), 1.0);

	*out_heat = heat;
	if (mix->pressure < 100.0)
		return 0.0;
	/* 0.90 is (Schmidt / Prandtl) to the 2/3 of water vapour in air */
	return heat / (1005.0 * mix->density * 0.90) * 18.015 * mix->pressure / (GAS_CONSTANT * film)
	       * log ((mix->pressure - at) / (mix->pressure - has));
}

/* Water that runs down in a room and stays on its floor. */
static void
drip (LrgBond *self,
      guint    room,
      gdouble  kg)
{
	const LrgAirRoom *r = self->place != NULL ? lrg_air_snapshot_find_room (self->place, room) : NULL;
	gdouble           mass[BOND_K] = { 0.0 };
	BondEnd           end;

	if (kg <= 0.0)
		return;
	mass[0] = kg;
	if (r != NULL)
		_lrg_bond_find_end (self, 0, r->center, &end);
	else
	{
		memset (&end, 0, sizeof end);
		end.vessel = end.liquid = -1;
		end.surface = BOND_DRY;
	}
	_lrg_bond_give_liquid (self, &end, mass, BOND_COLD, 0.3, NULL);
}

typedef struct
{
	LrgBond *self;
	gdouble  dt;
	guint    room;
	gdouble  runs;
	GArray  *drops;          /* of two gdouble: the room, kg */
} Walls;

/* kg of vapour until air is as damp as what is wet at @temperature: a little air is soon,
 * however much there is to dry. */
static gdouble
lacks_vapour (LrgBond      *self,
              const AirMix *mix,
              gdouble       temperature)
{
	const gdouble lacks = lrg_volatility_get_pressure (self->liquids[0].vol, temperature) - vapour_pressure_in (mix, LRG_AIR_WATER_VAPOUR);

	return MAX (lacks, 0.0) * mix->volume * _lrg_air_species_molar (LRG_AIR_WATER_VAPOUR) / (GAS_CONSTANT * MAX (mix->temperature, 1.0));
}

static gdouble
wet_wall (AirWall *wall,
          gpointer data)
{
	Walls  *w = data;
	AirMix  mix;
	gdouble unused;
	gdouble kg;
	gdouble heat;
	gdouble gas[BOND_N] = { 0.0 };

	if (!_lrg_air_gas_get_mix (w->self->gas, wall->room, &mix))
		return 0.0;
	/* most walls are warmer than the dew point and dry */
	if (wall->film <= 0.0 && lrg_volatility_get_pressure (w->self->liquids[0].vol, wall->temperature)
	                         >= vapour_pressure_in (&mix, LRG_AIR_WATER_VAPOUR))
		return 0.0;
	kg = dew_on (w->self, &mix, wall->temperature, &unused) * w->dt * wall->area;
	kg = CLAMP (kg, -MIN (wall->film * wall->area, 0.5 * lacks_vapour (w->self, &mix, wall->temperature)), 0.3 * mix.mass[LRG_AIR_WATER_VAPOUR]);
	/* nor so much that the wall becomes warmer than the vapour */
	heat = _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, mix.temperature) - _lrg_bond_enthalpy (w->self, 0, BOND_COLD);
	kg = CLAMP (kg, -10.0 * wall->capacity * wall->area / heat, 10.0 * wall->capacity * wall->area / heat);
	gas[LRG_AIR_WATER_VAPOUR] = -kg;
	(void) _lrg_air_gas_exchange (w->self->gas, wall->room, (gdouble) NAN, gas, -kg * _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, mix.temperature));
	w->self->gas_made[LRG_AIR_WATER_VAPOUR] -= kg;
	w->self->liquid_made[0] += kg;
	w->self->film += kg;
	wall->film = MAX (wall->film + kg / wall->area, 0.0);
	if (wall->film > MOST_DEW)
	{
		const gdouble drop[2] = { wall->room, (wall->film - MOST_DEW) * wall->area };

		w->self->film -= drop[1];
		g_array_append_vals (w->drops, drop, 1);
		wall->film = MOST_DEW;
	}
	return kg * heat;
}

static void
live_pane (LrgBond  *self,
           BondPane *p,
           gdouble   dt)
{
	BondEnd before;
	BondEnd behind;
	gdouble h;
	gdouble unused;
	gdouble kg;
	gdouble heat;
	gdouble out;
	gdouble joules;
	gdouble gas[BOND_N] = { 0.0 };
	gdouble back = 8.0;

	_lrg_bond_find_end (self, 0, p->at, &before);
	_lrg_bond_find_end (self, 0, p->behind, &behind);
	kg = dew_on (self, &before.mix, p->temperature, &h) * dt * p->area;
	if (behind.surface > p->behind[1])
		back = 300.0;                     /* water behind it */
	else if (!behind.finite)
		back = 23.0;                      /* ISO 6946: 0.04 m2 K/W outdoors */
	else
		(void) dew_on (self, &behind.mix, p->temperature, &unused);
	back = 1.0 / (1.0 / MAX (p->conductance, 1e-3) + 1.0 / back);
	out = behind.surface > p->behind[1] && !behind.sea ? self->flow_temperature
	      : behind.surface > p->behind[1] ? (gdouble) self->liquids[behind.liquid].liquid->temperature : behind.mix.temperature;
	/* dew: not more than there is, and the pane gets no warmer by it than the air */
	kg = MAX (kg, -p->dew * p->area);
	if (before.finite)
		kg = CLAMP (kg, -0.5 * lacks_vapour (self, &before.mix, p->temperature), 0.3 * before.mix.mass[LRG_AIR_WATER_VAPOUR]);
	heat = _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, before.mix.temperature) - _lrg_bond_enthalpy (self, 0, BOND_COLD);
	if (kg > 0.0)
	{
		/* until its pressure is that of the air */
		const gdouble dewpoint = lrg_volatility_get_boiling (self->liquids[0].vol, vapour_pressure_in (&before.mix, LRG_AIR_WATER_VAPOUR));

		kg = MIN (kg, MAX (dewpoint - p->temperature, 0.0) * p->capacity * p->area / heat + back * (p->temperature - MIN (out, p->temperature)) * p->area * dt / heat);
	}
	gas[LRG_AIR_WATER_VAPOUR] = -kg;
	_lrg_bond_give_gas (self, &before, gas, -kg * _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, before.mix.temperature));
	self->gas_made[LRG_AIR_WATER_VAPOUR] -= kg;
	self->liquid_made[0] += kg;
	p->dew += kg / p->area;
	self->heat -= kg * heat;
	p->temperature += kg * heat / (p->capacity * p->area);
	joules = pass_heat (before.mix.temperature, p->temperature, before.finite ? gas_capacity (&before.mix) : 1e12, p->capacity * p->area,
	                    h * p->area, dt);
	joules = afford (joules, before.finite ? &before.mix : NULL, NULL);
	p->temperature += joules / (p->capacity * p->area);
	if (before.finite)
	{
		warm_gas (self, &before, -joules);
		self->heat -= joules;
	}
	joules = pass_heat (p->temperature, out, p->capacity * p->area, behind.finite ? gas_capacity (&behind.mix) : 1e12, back * p->area, dt);
	joules = afford (joules, NULL, behind.finite ? &behind.mix : NULL);
	p->temperature -= joules / (p->capacity * p->area);
	if (behind.finite && !(behind.surface > p->behind[1]))
	{
		warm_gas (self, &behind, joules);
		self->heat += joules;
	}
	if (p->dew > MOST_DEW)
	{
		gdouble mass[BOND_K] = { 0.0 };

		mass[0] = (p->dew - MOST_DEW) * p->area;
		p->dew = MOST_DEW;
		_lrg_bond_give_liquid (self, &before, mass, BOND_COLD, 0.1, NULL);
	}
}

/* Vapour that the air of a room cannot hold is drops in it, which come back or
 * settle. */
static void
live_fog (LrgBond *self,
          guint    room,
          gdouble  dt)
{
	const LrgVolatility *water = self->liquids[0].vol;
	BondFog             *fog = g_hash_table_lookup (self->fog, GUINT_TO_POINTER (room));
	const gdouble        with = _lrg_bond_enthalpy (self, 0, BOND_COLD);
	AirMix               mix;
	guint                i;

	if (!_lrg_air_gas_get_mix (self->gas, room, &mix) || mix.temperature <= 0.0)
		return;
	for (i = 0; i < 4; i++)
	{
		gdouble gas[BOND_N] = { 0.0 };
		gdouble holds = lrg_volatility_get_pressure (water, mix.temperature) * mix.volume * 18.015 / (GAS_CONSTANT * mix.temperature);
		gdouble kg = mix.mass[LRG_AIR_WATER_VAPOUR] - holds;

		if (kg < 1e-3 * holds && (fog == NULL || fog->mass <= 0.0))
			break;
		/* it warms by it and holds more: a third of the way or so at a time */
		kg = MAX (0.4 * kg, fog != NULL ? -fog->mass : 0.0);
		if (fog == NULL)
		{
			fog = g_new0 (BondFog, 1);
			g_hash_table_insert (self->fog, GUINT_TO_POINTER (room), fog);
		}
		gas[LRG_AIR_WATER_VAPOUR] = -kg;
		(void) _lrg_air_gas_exchange (self->gas, room, (gdouble) NAN, gas, -kg * with);
		fog->mass += kg;
		self->gas_made[LRG_AIR_WATER_VAPOUR] -= kg;
		self->liquid_made[0] += kg;
		(void) _lrg_air_gas_get_mix (self->gas, room, &mix);
	}
	if (fog != NULL && fog->mass > 0.0)
	{
		/* drops of 20 micrometres fall 1.2 cm/s */
		const gdouble falls = fog->mass * (1.0 - exp (-0.012 * dt / 2.5));

		fog->mass -= falls;
		drip (self, room, falls);
	}
	if (fog != NULL && fog->mass < 1e-9)
	{
		drip (self, room, fog->mass);
		g_hash_table_remove (self->fog, GUINT_TO_POINTER (room));
	}
}

static gdouble
dry_column (const LiquidColumn *c,
            gpointer            data)
{
	LrgBond  *self = data;
	gfloat    p[3] = { c->point[0], c->point[1] + 0.05f, c->point[2] };
	guint     room;
	guint     at;
	BondRoom *r;
	gdouble   change;

	if (c->full || self->place == NULL)
		return 0.0;
	room = *c->mark != 0 ? _lrg_bond_storey_at (self, *c->mark, p[1]) : lrg_air_snapshot_get_room_at (self->place, p);
	at = room != 0 ? GPOINTER_TO_UINT (g_hash_table_lookup (self->room_index, GUINT_TO_POINTER (room))) : 0;
	if (at == 0)
		return 0.0;
	r = &g_array_index (self->rooms, BondRoom, at - 1u);
	change = -r->dry * c->area;
	change = MAX (change, -c->volume);
	r->most -= change;
	return change;
}

static void
live_floors (LrgBond *self,
             gdouble  dt)
{
	const guint   k = (guint) self->flow_liquid;
	const gdouble rho = bond_density (self, k);
	gboolean      any = FALSE;
	guint         i;

	for (i = 0; i < self->rooms->len; i++)
	{
		BondRoom     *r = &g_array_index (self->rooms, BondRoom, i);
		LrgAirSample  air;
		AirMix        mix;
		AirMix        near;                 /* the air right over the liquid */
		gboolean      finite;
		gdouble       kg;
		gdouble       joules;

		r->dry = 0.0;
		r->most = 0.0;
		if (r->area <= 0.0)
			continue;
		finite = _lrg_air_gas_get_mix (self->gas, r->room, &mix);
		if (mix.pressure < 1.0)
			continue;
		(void) _lrg_air_gas_get_mix_at (self->gas, r->room, r->point[1], &near);
		/* warmth */
		joules = pass_heat (self->flow_temperature, near.temperature, _lrg_bond_flow_mass (self) * self->liquids[k].vol->heat_capacity,
		                    finite ? gas_capacity (&mix) : 1e12, SURFACE_HEAT * r->area, dt);
		joules = afford (joules, NULL, finite ? &mix : NULL);
		self->flow_temperature -= joules / (_lrg_bond_flow_mass (self) * self->liquids[k].vol->heat_capacity);
		if (finite)
			(void) _lrg_air_gas_exchange (self->gas, r->room, r->point[1], NULL, joules);
		else
			self->heat -= joules;
		{
			BondEnd over;

			memset (&over, 0, sizeof over);
			over.vessel = -1;
			over.room = r->room;
			over.finite = finite;
			over.surface = r->point[1];
			over.point[1] = (gfloat) r->point[1];
			over.mix = mix;
			dissolve (self, &over, self->flow_solved, lrg_liquid_flow_get_volume (self->flow), r->area, self->flow_temperature, dt);
			mix = over.mix;
		}
		if (self->liquids[k].vol->vapour < 0)
			continue;
		(void) _lrg_air_gas_get_mix_at (self->gas, r->room, r->point[1], &near);
		to_sample (&near, &air);
		kg = lrg_volatility_get_evaporation (self->liquids[k].vol, self->flow_temperature, &air, 0.0, MAX (sqrt (r->area), 0.1)) * r->area * dt;
		if (finite)
		{
			const gdouble room = (lrg_volatility_get_pressure (self->liquids[k].vol, self->flow_temperature)
			                      - vapour_pressure_in (&near, (guint) self->liquids[k].vol->vapour)) * mix.volume
			                     * _lrg_air_species_molar ((guint) self->liquids[k].vol->vapour) / (GAS_CONSTANT * near.temperature);

			kg = kg > 0.0 ? MIN (kg, 0.5 * MAX (room, 0.0)) : MAX (kg, 0.5 * MIN (room, 0.0));
		}
		if (!isfinite (kg))
			continue;
		r->dry = kg / rho / r->area;
		any = any || r->dry != 0.0;
	}
	if (!any)
		return;
	_lrg_liquid_flow_visit (self->flow, dry_column, self);
	for (i = 0; i < self->rooms->len; i++)
	{
		const BondRoom *r = &g_array_index (self->rooms, BondRoom, i);
		const gdouble   kg = r->most * rho;       /* that did */
		const guint     vapour = (guint) self->liquids[k].vol->vapour;
		gdouble         gas[BOND_N] = { 0.0 };
		gdouble         capacity;
		gdouble         with;
		AirMix          mix;

		if (kg == 0.0)
			continue;
		(void) _lrg_air_gas_get_mix_at (self->gas, r->room, r->point[1], &mix);
		with = _lrg_air_species_enthalpy (vapour, kg > 0.0 ? self->flow_temperature : mix.temperature);
		self->flow_given -= r->most;
		gas[vapour] = kg;
		(void) _lrg_air_gas_exchange (self->gas, r->room, r->point[1], gas, kg * with);
		_lrg_bond_flood_room (self, r->room, -r->most);
		self->liquid_made[k] -= kg;
		self->gas_made[vapour] += kg;
		capacity = _lrg_bond_flow_mass (self) * self->liquids[k].vol->heat_capacity;
		if (capacity > 1.0)
			self->flow_temperature -= kg * (with - _lrg_bond_enthalpy (self, k, self->flow_temperature)) / capacity;
		else
			self->heat += kg * (with - _lrg_bond_enthalpy (self, k, self->flow_temperature));
		/* a film is as warm as its floor */
		if (self->flow_temperature < 273.15)
		{
			self->heat += (273.15 - self->flow_temperature) * capacity;
			self->flow_temperature = 273.15;
		}
	}
}

/* ==========================================================================
 * Slicks
 * ========================================================================== */

void
_lrg_bond_add_slick (LrgBond      *self,
                     const gfloat *point,
                     guint         liquid,
                     gdouble       mass,
                     gdouble       temperature,
                     gboolean      on_water)
{
	BondSlick s;
	guint     i;

	if (!(mass > 0.0))
		return;
	for (i = 0; i < self->slicks->len; i++)
	{
		BondSlick *o = &g_array_index (self->slicks, BondSlick, i);

		if (o->liquid != liquid || hypot (o->at[0] - point[0], o->at[2] - point[2]) > o->radius + 1.0 || fabsf (o->at[1] - point[1]) > 3.0f)
			continue;
		o->temperature = (o->temperature * o->mass + temperature * mass) / (o->mass + mass);
		if (o->sprayed > 0.0)
		{
			/* the drops keep the books of one temperature */
			o->mass += o->sprayed;
			o->sprayed = 0.0;
		}
		o->mass += mass;
		return;
	}
	memset (&s, 0, sizeof s);
	s.id = ++self->next_id;
	s.liquid = liquid;
	memcpy (s.at, point, sizeof s.at);
	s.mass = mass;
	s.temperature = temperature;
	s.on_water = on_water;
	/* as a heap a fifth as high as wide */
	s.radius = MAX (cbrt (mass / bond_density (self, liquid) / (G_PI * 0.2)), 0.01);
	g_array_append_val (self->slicks, s);
}

static void
live_slick (LrgBond   *self,
            BondSlick *s,
            gdouble    dt)
{
	const LrgLiquid     *liquid = self->liquids[s->liquid].liquid;
	const LrgVolatility *vol = self->liquids[s->liquid].vol;
	const gdouble        volume = s->mass / liquid->density;
	const gfloat         above[3] = { s->at[0], s->at[1] + 0.02f, s->at[2] };
	gdouble              least;
	gdouble              grows;
	gdouble              area;
	gdouble              heat = 0.0;
	gdouble              largest = 1e4;
	BondEnd              over;

	_lrg_bond_find_end (self, 0, above, &over);
	s->on_water = over.liquid >= 0 && over.surface > s->at[1] - 0.5;
	if (s->on_water)
		s->at[1] = (gfloat) over.surface;
	if (over.finite && self->place != NULL)
	{
		const LrgAirRoom *room = lrg_air_snapshot_find_room (self->place, over.room);

		if (room != NULL)
			largest = sqrt (MAX ((room->max[0] - room->min[0]) * (room->max[2] - room->min[2]), 0.01f) / G_PI);
	}
	/* how it spreads: against its own friction on a floor (Huppert 1982), against that
	 * of the water under it (Fay 1971) */
	if (s->on_water)
	{
		const gdouble less = MAX (1.0 - liquid->density / over.rho, 0.0);

		grows = pow (0.98, 4.0) * pow (less * self->gravity * volume * volume / sqrt (1e-6), 2.0 / 3.0) / (4.0 * pow (s->radius, 3.0));
		least = 1e-4;
	}
	else
	{
		grows = pow (0.894, 8.0) * self->gravity * pow (volume, 3.0) * liquid->density / (3.0 * liquid->viscosity) / (8.0 * pow (s->radius, 7.0));
		/* the edge of a puddle: 40 degrees */
		least = 0.684 * sqrt (liquid->surface_tension / (liquid->density * self->gravity));
	}
	/* neither faster than a wave of it, nor thinner than it stays */
	grows = MIN (grows, sqrt (self->gravity * volume / (G_PI * s->radius * s->radius)));
	if (volume / (G_PI * s->radius * s->radius) > least)
		s->radius = MIN (s->radius + grows * dt, MIN (sqrt (volume / (G_PI * least)), MAX (largest, s->radius)));
	area = G_PI * s->radius * s->radius;

	/* fire */
	if (s->temperature >= vol->fire_point && vol->heat_of_combustion > 0.0)
		s->burning = TRUE;
	if (s->burning && (!can_light (self, s->liquid, s->temperature, 1.0, &over.mix) || (s->on_water && volume / area < THIN)))
		s->burning = FALSE;
	if (s->burning)
	{
		const gdouble kg = burn (self, &over, s->liquid,
		                         MIN (lrg_volatility_get_burn_rate (vol, 2.0 * s->radius, oxygen_share (&over.mix)) * area * dt, s->mass),
		                         s->temperature, &heat);
		const gdouble to = MIN (vol->fire_point, vol->vapour >= 0 ? vol->boiling_point : vol->fire_point);
		const gdouble more = MAX (to - s->temperature, 0.0) * (1.0 - exp (-dt / 60.0));

		s->mass -= kg;
		s->temperature += more;
		self->heat += more * s->mass * vol->heat_capacity;
		/* sprayed drops have the same temperature in the books */
		self->heat += more * s->sprayed * vol->heat_capacity;
	}
	if (s->sprayed > 0.0)
	{
		gdouble flash = 0.0;
		gdouble kg = s->sprayed * (1.0 - exp (-dt / 0.3));

		if (s->lit)
			kg = burn (self, &over, s->liquid, kg, s->temperature, &flash);
		else
			s->mass += kg;
		s->sprayed -= kg;
		heat += flash;
		if (s->sprayed < 1e-9)
		{
			s->mass += s->sprayed;
			s->sprayed = 0.0;
		}
	}
	s->fire = heat / dt;
	if (!s->burning && s->mass > 0.0)
	{
		gdouble mass[BOND_K] = { 0.0 };
		Surface face;
		gdouble joules;

		mass[s->liquid] = s->mass;
		memset (&face, 0, sizeof face);
		face.mass = mass;
		face.temperature = &s->temperature;
		face.exposed = 1u << s->liquid;
		face.area = area;
		face.width = 2.0 * s->radius;
		face.over = &over;
		(void) evaporate (self, &face, dt);
		s->mass = mass[s->liquid];
		/* a thin layer is soon as warm as what it lies on */
		joules = s->mass * vol->heat_capacity * ((s->on_water ? 293.15 : over.mix.temperature > 1.0 ? over.mix.temperature : 293.15) - s->temperature)
		         * (1.0 - exp (-dt / 60.0));
		if (s->mass > 0.0)
		{
			s->temperature += joules / (s->mass * vol->heat_capacity);
			self->heat += joules * (1.0 + s->sprayed / s->mass);
		}
	}
}

void
lrg_bond_pour (LrgBond      *self,
               const gfloat *point,
               guint         liquid,
               gdouble       mass,
               gdouble       temperature)
{
	gdouble all[BOND_K] = { 0.0 };
	BondEnd end;
	guint   i;

	g_return_if_fail (LRG_IS_BOND (self) && point != NULL && liquid_is_finite3 (point) && liquid < self->n_liquids);
	g_return_if_fail (mass >= 0.0 && mass < 1e9 && temperature > 1.0 && temperature < 1e5);

	if (mass <= 0.0)
		return;
	/* it comes from nowhere: the books say so */
	self->liquid_left[liquid] -= mass;
	self->energy_left -= mass * _lrg_bond_enthalpy (self, liquid, temperature);
	_lrg_bond_find_end (self, 0, point, &end);
	for (i = 0; i < self->slicks->len && self->liquids[liquid].vol->vapour == LRG_AIR_WATER_VAPOUR; i++)
	{
		BondSlick     *s = &g_array_index (self->slicks, BondSlick, i);
		const gdouble  capacity = self->liquids[s->liquid].vol->heat_capacity;
		const gdouble  boils = self->liquids[liquid].vol->boiling_point;
		gdouble        joules;
		gdouble        steam;

		if (hypot (s->at[0] - point[0], s->at[2] - point[2]) > s->radius + 0.2 || s->mass <= 0.0)
			continue;
		if (s->temperature > boils)
		{
			/* it sinks, and what it takes of the heat makes steam under the oil,
			 * 1700 times its volume, which throws the oil up */
			/* before it is thrown out itself some of it has turned: a third, an
			 * estimate */
			const gdouble latent = _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, boils) - _lrg_bond_enthalpy (self, liquid, temperature);
			gdouble       gas[BOND_N] = { 0.0 };
			gdouble       thrown;

			joules = MIN (0.33 * mass * latent, (s->temperature - boils) * s->mass * capacity);
			steam = joules / latent;
			s->mass += s->sprayed;
			s->sprayed = 0.0;
			s->temperature -= joules / (s->mass * capacity);
			gas[LRG_AIR_WATER_VAPOUR] = steam;
			_lrg_bond_give_gas (self, &end, gas, steam * _lrg_air_species_enthalpy (LRG_AIR_WATER_VAPOUR, boils));
			self->liquid_made[liquid] -= steam;
			self->gas_made[LRG_AIR_WATER_VAPOUR] += steam;
			mass -= steam;
			/* an estimate too: as much oil as there was water */
			thrown = MIN (3.0 * steam, 0.5 * s->mass);
			s->lit = s->burning || s->temperature >= self->liquids[s->liquid].vol->fire_point;
			s->mass -= thrown;
			s->sprayed += thrown;
			break;
		}
		/* colder oil only cools; petrol burns on over the water */
		joules = MIN (mass, 10.0 * s->mass) * self->liquids[liquid].vol->heat_capacity * s->mass * capacity
		         / (MIN (mass, 10.0 * s->mass) * self->liquids[liquid].vol->heat_capacity + s->mass * capacity) * (s->temperature - temperature);
		if (joules > 0.0)
		{
			s->mass += s->sprayed;
			s->sprayed = 0.0;
			s->temperature -= joules / (s->mass * capacity);
			temperature += joules / (mass * self->liquids[liquid].vol->heat_capacity);
		}
		break;
	}
	if (mass <= 0.0)
		return;
	all[liquid] = mass;
	if (!self->liquids[liquid].vol->mixes)
	{
		/* on whatever is there, a floor nobody told of too */
		gfloat at[3] = { point[0], end.surface > point[1] ? (gfloat) end.surface : point[1], point[2] };

		_lrg_bond_add_slick (self, at, liquid, mass, temperature, end.liquid >= 0);
		return;
	}
	_lrg_bond_give_liquid (self, &end, all, temperature, 0.2, NULL);
}

gboolean
lrg_bond_ignite (LrgBond      *self,
                 const gfloat *point,
                 gdouble       radius)
{
	gboolean any = FALSE;
	BondEnd  end;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_BOND (self) && point != NULL && liquid_is_finite3 (point) && radius >= 0.0, FALSE);

	_lrg_bond_find_end (self, 0, point, &end);
	if (point[1] < end.surface)
		return FALSE;
	if (self->gas != NULL && end.finite)
		any = lrg_air_gas_ignite (self->gas, end.room);
	for (i = 0; i < self->slicks->len; i++)
	{
		BondSlick *s = &g_array_index (self->slicks, BondSlick, i);
		gfloat     over[3] = { s->at[0], s->at[1] + 0.05f, s->at[2] };

		if (hypot (s->at[0] - point[0], s->at[2] - point[2]) > s->radius + radius || fabs (s->at[1] - point[1]) > radius + 0.5)
			continue;
		_lrg_bond_find_end (self, 0, over, &end);
		if (can_light (self, s->liquid, s->temperature, 1.0, &end.mix)
		    && !(s->on_water && s->mass / bond_density (self, s->liquid) / (G_PI * s->radius * s->radius) < THIN))
			any = s->burning = TRUE;
	}
	for (i = 0; i < self->vessels->len; i++)
	{
		BondVessel *v = bond_vessel (self, (gint) i);
		const guint bits = exposed_of (self, v->liquid);

		if (hypot (v->at[0] - point[0], v->at[2] - point[2]) > sqrt (v->area / G_PI) + radius || point[1] < v->at[1] - radius
		    || point[1] > v->at[1] + v->height + radius)
			continue;
		for (k = 0; k < self->n_liquids; k++)
			if ((bits & 1u << k) && can_light (self, k, v->temperature, mole_share (self, v->liquid, bits, k),
			                                   is_open_on_top (self, v) ? &end.mix : &v->mix))
				any = v->burning = TRUE;
	}
	return any;
}

GArray *
lrg_bond_get_slicks (LrgBond *self)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BOND (self), NULL);

	g_array_set_size (self->listed, 0);
	for (i = 0; i < self->slicks->len; i++)
	{
		const BondSlick *s = &g_array_index (self->slicks, BondSlick, i);
		LrgBondSlick     out;

		memset (&out, 0, sizeof out);
		out.id = s->id;
		out.liquid = s->liquid;
		memcpy (out.position, s->at, sizeof out.position);
		out.radius = s->radius;
		out.thickness = s->mass / bond_density (self, s->liquid) / (G_PI * s->radius * s->radius);
		out.mass = s->mass + s->sprayed;
		out.temperature = s->temperature;
		out.fire = s->fire;
		/* Heskestad 1983 */
		out.flame = MAX (0.235 * pow (s->fire * 1e-3, 0.4) - 1.02 * 2.0 * s->radius, s->fire > 0.0 ? 0.1 : 0.0);
		out.on_water = s->on_water;
		g_array_append_val (self->listed, out);
	}
	return self->listed;
}

/* ==========================================================================
 * Panes
 * ========================================================================== */

guint
lrg_bond_add_pane (LrgBond      *self,
                   const gfloat *point,
                   const gfloat *behind,
                   gdouble       area,
                   gdouble       conductance,
                   gdouble       capacity)
{
	BondPane p;
	BondEnd  end[2];

	g_return_val_if_fail (LRG_IS_BOND (self) && point != NULL && behind != NULL, 0);
	g_return_val_if_fail (liquid_is_finite3 (point) && liquid_is_finite3 (behind) && area > 0.0 && area < 1e6, 0);
	g_return_val_if_fail (conductance >= 0.0 && isfinite (conductance) && capacity >= 1.0 && isfinite (capacity), 0);

	memset (&p, 0, sizeof p);
	p.id = ++self->next_id;
	memcpy (p.at, point, sizeof p.at);
	memcpy (p.behind, behind, sizeof p.behind);
	p.area = area;
	p.conductance = conductance;
	p.capacity = capacity;
	_lrg_bond_find_end (self, 0, point, &end[0]);
	_lrg_bond_find_end (self, 0, behind, &end[1]);
	p.temperature = 0.5 * (end[0].mix.temperature + end[1].mix.temperature);
	if (p.temperature < 100.0)
		p.temperature = 293.15;
	g_array_append_val (self->panes, p);
	return p.id;
}

gboolean
lrg_bond_get_pane (LrgBond *self,
                   guint    pane,
                   gdouble *out_dew,
                   gdouble *out_temperature)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BOND (self), FALSE);

	if (out_dew != NULL)
		*out_dew = 0.0;
	if (out_temperature != NULL)
		*out_temperature = 0.0;
	for (i = 0; i < self->panes->len; i++)
	{
		const BondPane *p = &g_array_index (self->panes, BondPane, i);

		if (p->id != pane)
			continue;
		if (out_dew != NULL)
			*out_dew = p->dew;
		if (out_temperature != NULL)
			*out_temperature = p->temperature;
		return TRUE;
	}
	return FALSE;
}

void
lrg_bond_remove_pane (LrgBond *self,
                      guint    pane)
{
	guint i;

	g_return_if_fail (LRG_IS_BOND (self));

	for (i = 0; i < self->panes->len; i++)
	{
		const BondPane p = g_array_index (self->panes, BondPane, i);

		if (p.id != pane)
			continue;
		self->liquid_left[0] += p.dew * p.area;
		self->energy_left += p.dew * p.area * _lrg_bond_enthalpy (self, 0, BOND_COLD);
		g_array_remove_index (self->panes, i);
		g_hash_table_remove (self->keys, GUINT_TO_POINTER (pane));
		return;
	}
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

void
_lrg_bond_live (LrgBond *self,
                gdouble  dt)
{
	guint n;
	guint i;
	guint k;

	raise_clouds (self, dt);
	/* a kettle is looked at in every step, for what it gives off flows */
	n = (guint) CLAMP (ceil (dt / LIFE_STEP), 1.0, 1000.0);
	for (k = 0; k < n; k++)
		for (i = 0; i < self->vessels->len; i++)
			live_vessel (self, i, dt / n);
	self->life += dt;
	if (self->life < LIFE_STEP - 1e-9)
		return;
	n = (guint) CLAMP (ceil (self->life), 1.0, 1000.0);
	dt = self->life / n;
	self->life = 0.0;
	for (k = 0; k < n; k++)
	{
		for (i = self->slicks->len; i > 0; i--)
		{
			BondSlick *s = &g_array_index (self->slicks, BondSlick, i - 1u);

			if (s->mass + s->sprayed > 1e-9)
				live_slick (self, s, dt);
			if (s->mass + s->sprayed <= 1e-9)
			{
				self->liquid_left[s->liquid] += s->mass + s->sprayed;
				self->energy_left += (s->mass + s->sprayed) * _lrg_bond_enthalpy (self, s->liquid, s->temperature);
				g_array_remove_index (self->slicks, i - 1u);
			}
		}
		for (i = 0; i < self->panes->len; i++)
			live_pane (self, &g_array_index (self->panes, BondPane, i), dt);
		if (self->gas == NULL || self->place == NULL)
			continue;
		if (self->flow != NULL && lrg_liquid_flow_get_n_wet (self->flow, NULL) > 0)
			live_floors (self, dt);
		{
			g_autoptr(GArray) drops = g_array_new (FALSE, FALSE, 2 * sizeof (gdouble));
			Walls             w = { self, dt, 0, 0.0, NULL };

			w.drops = drops;
			_lrg_air_gas_visit_walls (self->gas, wet_wall, &w);
			for (i = 0; i < drops->len; i++)
			{
				const gdouble *drop = (const gdouble *) (gpointer) drops->data + 2u * i;

				drip (self, (guint) drop[0], drop[1]);
			}
		}
		for (i = 0; i < lrg_air_snapshot_get_n_rooms (self->place); i++)
			live_fog (self, lrg_air_snapshot_get_room (self->place, i)->id, dt);
	}
}
