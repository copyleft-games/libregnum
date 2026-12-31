/* lrg-quench.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fires go out in three ways: what burns gets too cold to give gas (water on solids and heavy
 * oil), the flames lose too much heat or their reaction is stopped (carbon dioxide, powder, fine
 * spray), or no air gets there (foam, sand, a blanket).  Each has a number here from 0 to 1.
 *
 * Rasbash 1986: D. J. Rasbash, The Extinction of Fire with Plain Water: a Review, Fire Safety
 * Science 1, 1145-1163.  Särdqvist 1999: S. Särdqvist, Manuell brandsläckning med vatten, Lund
 * University report 3106, table 2, which has the tests of Bryan and Smith, Engineering, June 1945.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-quench.h"

/* J that a kg of water takes when it gets from 10 C to steam of 100 C */
#define BOILS 2.6e6

/* --- solids and water --- */

/* W for a m2 of their faces: 10 g/m2 s of wood, 12 MJ/kg */
#define FACE_WATTS 1.2e5
/* kg/m2 s below which a crib burns on (Bryan and Smith in Särdqvist 1999; Rasbash 1986 has 1.3 to 3
 * for wood) */
#define SOLID_LEAST 1.6e-3
/* kg/m2 over that until it is under control: fitted here to the 15 fires of that table, 0.18 to
 * 0.35 */
#define SOLID_TAKES 0.21

/* --- heavy oil and spray --- */

/* kg/m2 s that cool kerosene to its fire point, with drops of 0.4 mm (Rasbash 1986: 100 to 300) */
#define OIL_LEAST 0.1
/* kg/m2 over that: "extinguished a few seconds later" at 0.267 kg/m2 s */
#define OIL_TAKES 0.5

/* --- flames --- */

/* kg/s for each W: petrol, 130 g/m2 s (Rasbash 1986) on a dish of 30 cm, which gives 0.54 MW/m2
 * when it burns 14 g/m2 s */
#define SPRAY_LEAST 2.4e-7
/* powder: what the ratings of hand extinguishers need, 6 kg for 233B among them.  For a small
 * fire (57 cm of heptane) NBS report 6531, table 2, has 17e-9 with potassium and 46e-9 with
 * sodium bicarbonate of 9 um, for 183 kW. */
#define POWDER_LEAST 1.2e-8
/* carbon dioxide: from the ratings 34B for 2 kg and 70B for 5 kg */
#define CO2_LEAST 3.5e-8
/* s until it is mixed into the flames, and gone from them again: guesses */
#define MIXES 0.7
/* s for a spray, whose drops have to boil first: chosen so that petrol goes out in the 2 to 12 s of
 * Rasbash 1986, not measured by itself */
#define SPRAY_MIXES 3.0
#define GOES  2.5

/* --- covers --- */

/* foam: with 1.56 l/min m2 a fire of 7.3 m2 has to be out in a minute, with 2.5 one of 4.5 m2
 * (ICAO, levels C and B).  How much of that is lost is a guess. */
#define FOAM_LEAST 0.012
#define FOAM_TAKES 0.7
/* s until foam has run dry: a guess */
#define FOAM_LASTS 600.0
/* kg/m2: two centimetres of sand (a guess); powder that glazes: 6 kg for 43A, which are 42 m2 */
#define SAND_TAKES  30.0
#define GLAZE_TAKES 0.14

/* --- what water makes worse --- */

/* K of burning fat over what it lights at by itself, and kg of it on a m2: a pan (guesses) */
#define FAT_HOT  60.0
#define FAT_DEEP 30.0
#define FAT_HOLDS 2200.0
/* W/m2 that it loses under a lid: so it takes a quarter of an hour */
#define FAT_COOLS 4000.0
/* J/kg of petrol, oil and fat (SFPE Handbook: 37 to 46 MJ) */
#define OIL_HEAT 4.2e7
/* J for each kg of water: magnesium takes its oxygen, and the hydrogen burns (heats of formation:
 * 316 and 286 kJ for 18 g) */
#define METAL_HEAT 3.3e7
/* as many times its own heat at most: a guess */
#define SPLASH_MOST 5.0

#define NONE_LEFT 0.03         /* of the flames: then the last one goes */

GType
lrg_quench_agent_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_QUENCH_AGENT_WATER_JET, "LRG_QUENCH_AGENT_WATER_JET", "water-jet" },
			{ LRG_QUENCH_AGENT_WATER_SPRAY, "LRG_QUENCH_AGENT_WATER_SPRAY", "water-spray" },
			{ LRG_QUENCH_AGENT_POWDER, "LRG_QUENCH_AGENT_POWDER", "powder" },
			{ LRG_QUENCH_AGENT_CO2, "LRG_QUENCH_AGENT_CO2", "co2" },
			{ LRG_QUENCH_AGENT_FOAM, "LRG_QUENCH_AGENT_FOAM", "foam" },
			{ LRG_QUENCH_AGENT_SAND, "LRG_QUENCH_AGENT_SAND", "sand" },
			{ LRG_QUENCH_AGENT_BLANKET, "LRG_QUENCH_AGENT_BLANKET", "blanket" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgQuenchAgent", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_quench_fuel_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_QUENCH_FUEL_AUTO, "LRG_QUENCH_FUEL_AUTO", "auto" },
			{ LRG_QUENCH_FUEL_SOLIDS, "LRG_QUENCH_FUEL_SOLIDS", "solids" },
			{ LRG_QUENCH_FUEL_LIQUID, "LRG_QUENCH_FUEL_LIQUID", "liquid" },
			{ LRG_QUENCH_FUEL_OIL, "LRG_QUENCH_FUEL_OIL", "oil" },
			{ LRG_QUENCH_FUEL_FAT, "LRG_QUENCH_FUEL_FAT", "fat" },
			{ LRG_QUENCH_FUEL_GAS, "LRG_QUENCH_FUEL_GAS", "gas" },
			{ LRG_QUENCH_FUEL_METAL, "LRG_QUENCH_FUEL_METAL", "metal" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgQuenchFuel", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_quench_event_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_QUENCH_EVENT_NONE, "LRG_QUENCH_EVENT_NONE", "none" },
			{ LRG_QUENCH_EVENT_DOWN, "LRG_QUENCH_EVENT_DOWN", "down" },
			{ LRG_QUENCH_EVENT_AGAIN, "LRG_QUENCH_EVENT_AGAIN", "again" },
			{ LRG_QUENCH_EVENT_FLARES, "LRG_QUENCH_EVENT_FLARES", "flares" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgQuenchEvent", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

static gdouble
positive (gdouble value)
{
	return isfinite (value) ? MAX (value, 0.0) : 0.0;
}

void
lrg_quench_fire_init (LrgQuenchFire *self,
                      LrgQuenchFuel  fuel,
                      gdouble        watts,
                      gdouble        width)
{
	g_return_if_fail (self != NULL);
	self->fuel = fuel == LRG_QUENCH_FUEL_AUTO ? LRG_QUENCH_FUEL_SOLIDS : fuel;
	self->watts = positive (watts);
	width = positive (width);
	self->area = 0.25 * LRG_DET_PI * width * width;
	if (self->fuel == LRG_QUENCH_FUEL_SOLIDS)
		self->area = MAX (self->area, self->watts / FACE_WATTS);
	self->flux = 0.0;
	self->hottest = 0.0;
	/* petrol at some 280 C, wood gas at 350 to 450, fat at 360 (SFPE Handbook and data sheets) */
	self->lights = self->fuel == LRG_QUENCH_FUEL_LIQUID || self->fuel == LRG_QUENCH_FUEL_OIL ? 553.0 : 633.0;
}

/* kg/m2 s of water that a face needs: what others shine on it has to be boiled away besides
 * (Magee and Reitz, quoted by Rasbash 1986) */
static gdouble
get_least_water (const LrgQuenchFire *fire)
{
	return SOLID_LEAST + positive (fire->flux) / BOILS;
}

gdouble
lrg_quench_get_critical (const LrgQuenchFire *fire,
                         LrgQuenchAgent       agent)
{
	g_return_val_if_fail (fire != NULL, INFINITY);
	switch (agent)
	{
	case LRG_QUENCH_AGENT_WATER_JET:
	case LRG_QUENCH_AGENT_WATER_SPRAY:
	{
		const gboolean jet = agent == LRG_QUENCH_AGENT_WATER_JET;

		if (fire->fuel == LRG_QUENCH_FUEL_SOLIDS || fire->fuel == LRG_QUENCH_FUEL_AUTO)
			return get_least_water (fire) * fire->area;
		if (fire->fuel == LRG_QUENCH_FUEL_OIL)
			return jet ? INFINITY : OIL_LEAST * fire->area;
		if (fire->fuel == LRG_QUENCH_FUEL_LIQUID)
			return jet ? INFINITY : SPRAY_LEAST * fire->watts;
		if (fire->fuel == LRG_QUENCH_FUEL_GAS)
			return (jet ? 5.0 : 1.0) * SPRAY_LEAST * fire->watts;
		return INFINITY;
	}
	case LRG_QUENCH_AGENT_POWDER:
		return fire->fuel == LRG_QUENCH_FUEL_METAL ? INFINITY : POWDER_LEAST * fire->watts;
	case LRG_QUENCH_AGENT_CO2:
		return fire->fuel == LRG_QUENCH_FUEL_METAL ? INFINITY : CO2_LEAST * fire->watts;
	case LRG_QUENCH_AGENT_FOAM:
		if (fire->fuel == LRG_QUENCH_FUEL_SOLIDS || fire->fuel == LRG_QUENCH_FUEL_AUTO)
			return get_least_water (fire) * fire->area;
		return fire->fuel == LRG_QUENCH_FUEL_METAL || fire->fuel == LRG_QUENCH_FUEL_GAS ? INFINITY : FOAM_LEAST * fire->area;
	case LRG_QUENCH_AGENT_SAND:
		return fire->fuel == LRG_QUENCH_FUEL_GAS ? INFINITY : 0.0;
	case LRG_QUENCH_AGENT_BLANKET:
		return 0.0;
	default:
		return INFINITY;
	}
}

void
lrg_quench_state_init (LrgQuenchState *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->hot = FAT_HOT;
	self->back = 1.0;
}

void
lrg_quench_give (LrgQuenchState *self,
                 LrgQuenchAgent  agent,
                 gdouble         kg)
{
	g_return_if_fail (self != NULL);
	g_return_if_fail ((guint) agent < LRG_QUENCH_N_AGENTS);
	self->gets[agent] += positive (kg);
}

void
lrg_quench_cover (LrgQuenchState *self,
                  gdouble         share)
{
	g_return_if_fail (self != NULL);
	share = MIN (positive (share), 1.0);
	/* who lifts a blanket takes along what lies under it */
	if (share < self->cover)
		self->foam = MIN (self->foam, share);
	self->cover = share;
}

/* One that has a least rate: with less it gets nearer to going out, but never there. */
static gdouble
approach (gdouble now,
          gdouble rate,
          gdouble least,
          gdouble takes,
          gdouble dt)
{
	if (rate > least)
		return MIN (now + (rate - least) / takes * dt, 1.0);
	{
		/* below it things warm up again, down to what little that rate holds: 3 of 10 at the most
		 * (a guess) */
		const gdouble holds = 0.3 * rate / least;

		if (now > holds)
			return MAX (now - (least - rate) / takes * dt, holds);
		return MIN (now + 0.5 * dt, holds);
	}
}

/* kg/s of burning liquid that water throws out of it */
static gdouble
get_thrown (const LrgQuenchState *self,
            const LrgQuenchFire  *fire,
            const gdouble        *rate,
            gdouble               open)
{
	const gdouble jet = rate[LRG_QUENCH_AGENT_WATER_JET], spray = rate[LRG_QUENCH_AGENT_WATER_SPRAY];

	/* it sinks into fat, boils there and takes as much along as it weighs; petrol is only splashed.
	 * How much is a guess, that fine drops do less is not (Rasbash 1986). */
	switch (fire->fuel)
	{
	case LRG_QUENCH_FUEL_FAT:
		return self->hot > 0.0 ? open * (jet + 0.3 * spray + 0.1 * rate[LRG_QUENCH_AGENT_FOAM]) : 0.0;
	case LRG_QUENCH_FUEL_OIL:
		/* it spits until it is cooler than water boils */
		return open * (1.0 - self->cool) * (0.3 * jet + 0.05 * spray);
	case LRG_QUENCH_FUEL_LIQUID:
		return open * (0.3 * jet + 0.05 * spray);
	default:
		return 0.0;
	}
}

/* How far it is cooled, mixed and covered after this step */
static void
work (LrgQuenchState      *self,
      const LrgQuenchFire *fire,
      const gdouble       *rate,
      gdouble              dt)
{
	const gdouble watts = MAX (fire->watts, 1.0), area = MAX (fire->area, 1e-5);
	const gdouble jet = rate[LRG_QUENCH_AGENT_WATER_JET], spray = rate[LRG_QUENCH_AGENT_WATER_SPRAY], foam = rate[LRG_QUENCH_AGENT_FOAM];
	const gdouble slow = self->down ? 0.1 : 1.0;
	gdouble       ratio = 0.0;

	/* what it burns from: with no flames over it, it warms up ten times as slowly (a guess) */
	if (fire->fuel == LRG_QUENCH_FUEL_SOLIDS)
	{
		const gdouble got = (jet + spray + foam) / area, least = get_least_water (fire);

		self->cool = approach (self->cool, got, least, SOLID_TAKES * (got > least ? 1.0 : 1.0 / slow), dt);
	}
	else if (fire->fuel == LRG_QUENCH_FUEL_OIL)
	{
		const gdouble got = spray / area;

		self->cool = approach (self->cool, got, OIL_LEAST, OIL_TAKES * (got > OIL_LEAST ? 1.0 : 20.0 / slow), dt);
	}
	else if (fire->fuel == LRG_QUENCH_FUEL_FAT)
	{
		const gdouble shut = self->down || self->cover > 0.5 || self->foam > 0.5 ? FAT_COOLS : 0.0;
		/* most of the water flies out again with the fat: a twentieth cools (a guess) */
		const gdouble takes = shut + 0.05 * BOILS * (jet + spray + foam) / area;

		if (takes > 0.0)
			self->hot = MAX (self->hot - takes / (FAT_DEEP * FAT_HOLDS) * dt, 0.0);
		else
			self->hot = MIN (self->hot + dt, FAT_HOT);
	}

	/* the flames */
	if (fire->fuel != LRG_QUENCH_FUEL_METAL)
	{
		const gdouble most = 1.5;
		gdouble       wet = 0.0, mixes;

		ratio = rate[LRG_QUENCH_AGENT_POWDER] / (POWDER_LEAST * watts) + rate[LRG_QUENCH_AGENT_CO2] / (CO2_LEAST * watts);
		if (fire->fuel != LRG_QUENCH_FUEL_FAT)
			wet = (spray + (fire->fuel == LRG_QUENCH_FUEL_GAS ? 0.2 * jet : 0.0)) / (SPRAY_LEAST * watts);
		/* each as far as it has a part in it */
		mixes = ratio + wet > 0.0 ? (MIXES * ratio + SPRAY_MIXES * wet) / (ratio + wet) : MIXES;
		ratio += wet;
		if (ratio > self->gas)
			self->gas = MIN (self->gas + (ratio - self->gas) * (1.0 - lrg_det_exp (-dt / mixes)), most);
		else
			self->gas = ratio + (self->gas - ratio) * lrg_det_exp (-dt / GOES);
	}

	/* what lies on it */
	if (fire->fuel != LRG_QUENCH_FUEL_METAL && fire->fuel != LRG_QUENCH_FUEL_GAS)
	{
		if (foam > 0.0)
			self->foam = approach (self->foam, foam / area, FOAM_LEAST, FOAM_TAKES, dt);
		else
			self->foam *= lrg_det_exp (-dt / FOAM_LASTS);
	}
	if (fire->fuel != LRG_QUENCH_FUEL_GAS)
		self->cover = MIN (self->cover + rate[LRG_QUENCH_AGENT_SAND] * dt / (SAND_TAKES * area), 1.0);
	if (fire->fuel == LRG_QUENCH_FUEL_SOLIDS)
		self->cover = MIN (self->cover + rate[LRG_QUENCH_AGENT_POWDER] * dt / (GLAZE_TAKES * area), 1.0);
}

/* Without flames: whether they come back, or never do */
static void
smoulder (LrgQuenchState      *self,
          const LrgQuenchFire *fire,
          gdouble              shut,
          gdouble              dt)
{
	/* a hot wall has to be some 180 K over what lights the gas in a closed vessel (API RP 2216);
	 * 10 kW/m2 are what a pilot flame needs beside it */
	const gboolean sparks = fire->hottest > fire->lights + 180.0 || fire->flux > 10e3;
	const gboolean free = self->gas < 0.3 && shut < 0.5;
	gboolean       again = FALSE;

	self->waits += dt;
	if (self->dead)
		return;
	switch (fire->fuel)
	{
	case LRG_QUENCH_FUEL_LIQUID:
	case LRG_QUENCH_FUEL_GAS:
		self->dead = !sparks;
		again = sparks && free;
		break;
	case LRG_QUENCH_FUEL_OIL:
		self->dead = !sparks || self->cool >= 1.0 - NONE_LEFT;
		again = sparks && free && self->cool < 0.5;
		break;
	case LRG_QUENCH_FUEL_FAT:
		self->dead = self->hot <= 0.0;
		again = free;
		break;
	case LRG_QUENCH_FUEL_METAL:
		self->dead = shut >= 1.0 - NONE_LEFT;
		again = shut < 0.9;
		break;
	default:
		/* embers: some seconds until they light their gas again (a guess); the glaze of powder keeps
		 * the air from them */
		self->dead = self->cool >= 1.0 - NONE_LEFT || shut >= 1.0 - NONE_LEFT;
		again = free && self->cool < 0.9 && self->waits > 6.0;
		break;
	}
	if (self->dead || !again)
		return;
	self->down = FALSE;
	self->back = 0.0;
	self->event = LRG_QUENCH_EVENT_AGAIN;
}

gboolean
lrg_quench_step (LrgQuenchState      *self,
                 const LrgQuenchFire *fire,
                 gdouble              dt,
                 LrgQuenching        *out)
{
	LrgQuenchFire a;
	gdouble       rate[LRG_QUENCH_N_AGENTS];
	gdouble       shut, open, left, thrown, extra, water;
	guint         i;

	g_return_val_if_fail (self != NULL && fire != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (!(dt > 0.0) || !isfinite (dt))
		return self->down;
	a = *fire;
	if (a.fuel == LRG_QUENCH_FUEL_AUTO)
		a.fuel = LRG_QUENCH_FUEL_SOLIDS;
	a.watts = positive (a.watts);
	a.area = positive (a.area);
	a.flux = positive (a.flux);
	for (i = 0; i < LRG_QUENCH_N_AGENTS; i++)
	{
		rate[i] = self->gets[i] / dt;
		self->gets[i] = 0.0;
	}
	self->event = LRG_QUENCH_EVENT_NONE;

	work (self, &a, rate, dt);
	shut = 1.0 - (1.0 - self->foam) * (1.0 - self->cover);
	open = 1.0 - shut;

	/* what boils away: nearly all of a spray, a third of a jet, half of the water in foam (guesses);
	 * no more than there is heat for */
	water = 0.8 * rate[LRG_QUENCH_AGENT_WATER_SPRAY] + 0.35 * rate[LRG_QUENCH_AGENT_WATER_JET] + 0.5 * rate[LRG_QUENCH_AGENT_FOAM];
	out->steam = MIN (water, (self->down ? 0.3 * (1.0 - self->cool) * open : 1.0) * a.watts / BOILS);
	out->taken = out->steam * BOILS;

	if (self->down)
	{
		self->splash = 0.0;
		self->wild = FALSE;
		smoulder (self, &a, shut, dt);
		return self->down;
	}

	/* half of what is thrown out burns in the air, the other half where it lands (a guess) */
	thrown = get_thrown (self, &a, rate, open);
	extra = 0.5 * thrown * OIL_HEAT;
	if (a.fuel == LRG_QUENCH_FUEL_METAL)
		extra = open * METAL_HEAT * water;
	extra = MIN (extra / MAX (a.watts, 1.0), SPLASH_MOST);
	self->splash += (extra - self->splash) * (1.0 - lrg_det_exp (-dt / (extra > self->splash ? 0.15 : 0.8)));
	if (self->wild)
		self->wild = self->splash > 0.05;
	else if (self->splash > 0.2)
	{
		self->wild = TRUE;
		self->event = LRG_QUENCH_EVENT_FLARES;
	}
	out->spilt = 0.5 * thrown;

	/* embers need a while until all of it burns again, the gas over a liquid does at once */
	self->back = MIN (self->back + dt / (a.fuel == LRG_QUENCH_FUEL_SOLIDS ? 12.0 : 0.5), 1.0);
	left = open * MAX (1.0 - self->gas, 0.0) * (a.fuel == LRG_QUENCH_FUEL_SOLIDS || a.fuel == LRG_QUENCH_FUEL_OIL ? 1.0 - self->cool : 1.0);
	out->flames = left * (1.0 + self->splash) * MAX (self->back, 0.05);
	if (left < NONE_LEFT)
	{
		out->flames = 0.0;
		out->spilt = 0.0;
		self->down = TRUE;
		self->dead = FALSE;
		self->waits = 0.0;
		self->splash = 0.0;
		self->wild = FALSE;
		self->event = LRG_QUENCH_EVENT_DOWN;
		/* whether for good */
		smoulder (self, &a, shut, 0.0);
	}
	return self->down;
}
