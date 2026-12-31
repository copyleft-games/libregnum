/* lrg-barrel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A tube of steel in rings.  A shot heats the innermost, the heat goes outwards, and air,
 * rays and water take it away.  Dirt is counted by its weight, and what it does is force:
 * more friction, cases that stick, a hammer that is braked.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-barrel.h"

#define STEEL       (7850.0)     /* kg/m3 */
#define HOLDS_HEAT  (500.0)      /* J/(kg K), in the mean from 20 to 600 °C */
#define LEADS       (38.0)       /* W/(m K), of a barrel steel */
#define RAYS        (5.670374e-8)
#define BLACK       (0.85)       /* a parkerized or blued one */
#define AMBIENT     (293.15)
#define SHOT_OUT    (15000.0)    /* rounds of a rifle at a moderate pace; hotter ones wear faster */

/* m: the edges of the rings.  They get thicker outwards, for the heat of a shot stays near
 * the bore at first. */
static gdouble
find_edge (const LrgBarrelSpec *spec,
           guint                i)
{
	const gdouble by = (gdouble) i / LRG_BARREL_LAYERS;

	return 0.5 * spec->bore + 0.5 * (spec->width - spec->bore) * (0.35 * by + 0.65 * by * by);
}

/* J/K of a ring */
static gdouble
find_room (const LrgBarrelSpec *spec,
           guint                i)
{
	return STEEL * HOLDS_HEAT * G_PI * (lrg_det_square (find_edge (spec, i + 1u)) - lrg_det_square (find_edge (spec, i))) * spec->length;
}

static gboolean
is_barrel (const LrgBarrelSpec *spec)
{
	return spec->bore > 0.0 && spec->width > spec->bore && spec->length > 0.0;
}

void
lrg_barrel_heat_init (LrgBarrelHeat *self,
                      gdouble        kelvin)
{
	guint i;

	g_return_if_fail (self != NULL);
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
		self->kelvin[i] = kelvin;
	self->worn = 0.0;
}

void
lrg_barrel_heat_fire (LrgBarrelHeat         *self,
                      const LrgBarrelSpec   *spec,
                      const LrgInteriorShot *shot)
{
	g_return_if_fail (self != NULL && spec != NULL && shot != NULL);

	if (!is_barrel (spec) || !(shot->heat > 0.0))
		return;
	self->kelvin[0] += shot->heat / find_room (spec, 0);
	/* every 100 K more wear it as fast as two: a guess after the lives of machine guns */
	self->worn = MIN (self->worn + lrg_det_exp (MIN (MAX (self->kelvin[1] - 450.0, 0.0) / 144.0, 8.0)) / SHOT_OUT, 1.0);
}

gdouble
lrg_barrel_heat_step (LrgBarrelHeat       *self,
                      const LrgBarrelSpec *spec,
                      const LrgBarrelAir  *air,
                      gdouble              seconds)
{
	gdouble rooms[LRG_BARREL_LAYERS];
	gdouble leads[LRG_BARREL_LAYERS];
	gdouble shortest = 1.0;
	gdouble area;
	gdouble given = 0.0;
	gdouble left;
	guint   i;

	g_return_val_if_fail (self != NULL && spec != NULL && air != NULL, 0.0);

	if (!is_barrel (spec) || !(seconds > 0.0))
		return 0.0;
	area = G_PI * spec->width * spec->length;
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
	{
		rooms[i] = find_room (spec, i);
		/* W/K from the middle of a ring to that of the next */
		leads[i] = i + 1u < LRG_BARREL_LAYERS ? 2.0 * G_PI * LEADS * spec->length / lrg_det_log ((find_edge (spec, i + 1u) + find_edge (spec, i + 2u)) / (find_edge (spec, i) + find_edge (spec, i + 1u))) : 0.0;
	}
	/* as long a step as each ring bears */
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
		shortest = MIN (shortest, 0.4 * rooms[i] / (leads[i] + (i > 0 ? leads[i - 1u] : 0.0) + 1e-9));
	left = MIN (seconds, 3600.0);
	while (left > 1e-9)
	{
		const gdouble dt = MIN (left, shortest);
		const gdouble outside = self->kelvin[LRG_BARREL_LAYERS - 1u];
		const gdouble over = outside - air->kelvin;
		/* still air round a tube, and wind across it (Hilpert, by its width) */
		const gdouble calm = 1.32 * sqrt (sqrt (fabs (over) / spec->width));
		const gdouble blows = 3.9 * sqrt (MAX (air->wind, 0.0) / spec->width) * 1.05;
		const gdouble dry = (calm + blows) * over + BLACK * RAYS * (lrg_det_square (outside * outside) - lrg_det_square (air->kelvin * air->kelvin));
		/* water takes thousands, and more where it boils */
		const gdouble wet = (over > 80.0 ? 8000.0 : 1200.0) * over;
		const gdouble goes = area * ((1.0 - CLAMP (air->water, 0.0, 1.0)) * dry + CLAMP (air->water, 0.0, 1.0) * wet);
		gdouble       flows[LRG_BARREL_LAYERS];

		for (i = 0; i + 1u < LRG_BARREL_LAYERS; i++)
			flows[i] = leads[i] * (self->kelvin[i] - self->kelvin[i + 1u]) * dt;
		/* no more than makes it as cold as what cools it */
		flows[LRG_BARREL_LAYERS - 1u] = over > 0.0 ? MIN (goes * dt, over * rooms[LRG_BARREL_LAYERS - 1u]) : MAX (goes * dt, over * rooms[LRG_BARREL_LAYERS - 1u]);
		for (i = 0; i < LRG_BARREL_LAYERS; i++)
			self->kelvin[i] += ((i > 0 ? flows[i - 1u] : 0.0) - flows[i]) / rooms[i];
		given += area * (1.0 - CLAMP (air->water, 0.0, 1.0)) * (calm + blows) * over * dt;
		left -= dt;
	}
	return given / seconds;
}

gdouble
lrg_barrel_heat_get_spread (const LrgBarrelHeat *self,
                            const LrgBarrelSpec *spec)
{
	gdouble over;

	g_return_val_if_fail (self != NULL && spec != NULL, 0.0);

	/* a thin barrel opens to three times at 400 K more, a free and heavy one half of that; the
	 * last tenth of its life doubles it: guesses */
	over = MAX (self->kelvin[LRG_BARREL_LAYERS - 1u] - AMBIENT, 0.0) / 400.0;
	return spec->spread * (1.0 + (2.0 - CLAMP (spec->free, 0.0, 1.0)) * over * over) * (1.0 + 3.0 * lrg_det_pow (CLAMP (self->worn, 0.0, 1.0), 4.0));
}

gdouble
lrg_barrel_heat_get_bend (const LrgBarrelHeat *self,
                          const LrgBarrelSpec *spec)
{
	g_return_val_if_fail (self != NULL && spec != NULL, 0.0);
	return (1.0 - CLAMP (spec->free, 0.0, 1.0)) * 1.0e-3 * MAX (self->kelvin[LRG_BARREL_LAYERS - 1u] - AMBIENT, 0.0) / 200.0;
}

gdouble
lrg_barrel_heat_get_cook_off (const LrgBarrelHeat *self)
{
	gdouble hot;

	g_return_val_if_fail (self != NULL, 0.0);

	/* what the powder goes off after is the shorter the hotter it lies: 10 s at 230 °C, some
	 * minutes at 180.  However hot it is, brass and powder have to get warm first: 6 g of
	 * brass on 13 cm² at some 2000 W/(m² K) take about a second for it */
	hot = self->kelvin[2];
	if (hot < 423.0)
		return G_MAXDOUBLE;
	return 1.5 + 8.5 * lrg_det_exp ((503.0 - hot) / 15.0);
}

/* ==========================================================================
 * Dirt
 * ========================================================================== */

void
lrg_firearm_dirt_init (LrgFirearmDirt *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->oil = 1.0;
}

void
lrg_firearm_dirt_fire (LrgFirearmDirt         *self,
                       const LrgActionSpec    *action,
                       const LrgCartridgeSpec *cartridge,
                       const LrgInteriorShot  *shot)
{
	gdouble soot;

	g_return_if_fail (self != NULL && action != NULL && cartridge != NULL && shot != NULL);

	/* a thousandth of the charge stays as soot, and all that did not burn; a gun that lets
	 * its gas into the action gets three times as much of it: guesses */
	soot = cartridge->gas * (0.5e-3 + 2.0e-3 * (1.0 - CLAMP (shot->burnt, 0.0, 1.0)));
	self->carbon += soot * (action->kind == LRG_ACTION_KIND_GAS ? 3.0 : 1.0);
	self->copper += 2.0e-9 * MAX (shot->speed, 0.0) / 1e3 * cartridge->bore / 7.8e-3 * 50.0;
	self->oil *= 1.0 - (action->kind == LRG_ACTION_KIND_GAS ? 2.5e-3 : 1.2e-3);
	/* and it blows some of what is loose out again */
	self->sand *= 0.985;
	self->water *= 0.9;
}

void
lrg_firearm_dirt_clean (LrgFirearmDirt *self,
                        gdouble         share,
                        gboolean        oil)
{
	g_return_if_fail (self != NULL);

	share = CLAMP (share, 0.0, 1.0);
	self->carbon *= 1.0 - share;
	self->copper *= 1.0 - share;
	self->sand *= 1.0 - share;
	self->mud *= 1.0 - share;
	self->water *= 1.0 - share;
	if (oil)
		self->oil = 1.0;
}

void
lrg_firearm_dirt_step (LrgFirearmDirt *self,
                       gdouble         kelvin,
                       gdouble         seconds)
{
	gdouble dries;

	g_return_if_fail (self != NULL);

	if (!(seconds > 0.0))
		return;
	/* within half an hour at 20 °C, twice as fast with each 12 K: guesses */
	dries = 1.0 - lrg_det_exp (-seconds / 1800.0 * lrg_det_exp (MIN ((kelvin - AMBIENT) / 17.3, 8.0)));
	self->water -= self->water * dries;
}

void
lrg_firearm_dirt_get_state (const LrgFirearmDirt   *self,
                            const LrgBarrelHeat    *heat,
                            const LrgActionSpec    *action,
                            const LrgCartridgeSpec *cartridge,
                            LrgActionState         *state)
{
	gdouble grams;

	g_return_if_fail (self != NULL && action != NULL && cartridge != NULL && state != NULL);

	/* N for each gram, for parts of half a kilogram; larger ones have more room for it.  Dry
	 * soot rubs twice as much as oiled soot, and sand most of all: guesses, set so that a
	 * rifle begins to fail after a thousand rounds without cleaning, and a pistol after two */
	grams = 1e3 * (self->carbon * (7.0 - 3.5 * CLAMP (self->oil, 0.0, 1.0)) + 25.0 * self->sand + 10.0 * self->mud + 0.6 * self->water);
	state->drag = (grams + 5.0 * (1.0 - CLAMP (self->oil, 0.0, 1.0))) * sqrt (MAX (action->moving, 0.05) / 0.5);
	/* a hot chamber is smaller, and soot and sand hold a case */
	state->sticks = 25.0 + 1e3 * (30.0 * self->carbon + 160.0 * self->sand + 60.0 * self->mud) * (cartridge->case_length / 0.045);
	if (heat != NULL)
	{
		state->sticks += 0.25 * MAX (heat->kelvin[2] - 400.0, 0.0);
		state->wall = heat->kelvin[0];
	}
	/* 1 MPa for each 10 mg of copper; sand in the bore does more */
	state->bore = 1e6 * (self->copper / 1e-5 + self->sand / 1e-4 + self->mud / 1e-4);
	/* what stands in the barrel stands in the way */
	state->block = 0.3 * self->water + 0.5 * self->mud;
}
