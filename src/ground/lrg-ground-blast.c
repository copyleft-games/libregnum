/* lrg-ground-blast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How large a crater gets is taken from shots that were measured, in four steps: how much a
 * kilogram throws out of a soil when it is half sunk in, by how much the soil holds; how that
 * goes with the depth of the charge; how it goes with the charge; and the shape.
 *
 * Cooper 1976: H. F. Cooper, Estimates of Crater Dimensions for Near-Surface Explosions of
 * Nuclear and High-Explosive Sources, RDA-TR-2604-001 (OSTI 6696719).
 * Carlson: R. H. Carlson, Crater Scaling as a Function of Charge Burst Depth, Sandia contract
 * report (OSTI 4595828); its table A.5 has 33 shots of 256 lb of TNT in desert alluvium.
 *
 * Fuchs 1957: A. Fuchs, Effects of Explosives on Snow, SIPRE Special Report 23.
 *
 * What flies has whole milligrams, as the ground has.  It is kept here and not in the ground,
 * so ground without blasts pays nothing for it and its saved state stays what it was.
 */

#include "../config.h"

#include "lrg-ground-blast.h"
#include "lrg-ground-private.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../core/lrg-random-stream.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define SOILS         LRG_GROUND_SOILS
#define MG            (1e6)             /* milligrams in a kilogram */
#define FARTHEST      (1e6)             /* m from the middle, as for the ground */
#define MOST          (1e5)             /* kg of TNT */
#define LEAST         (5e-6)           /* a pistol bullet at a slant; the cube root holds down to that */
#define WIDEST        (256.0)           /* cells from the middle of a crater to its edge */
#define OF_ONE        (192u)            /* clods of one blast */
#define EARTH         (9.80665)         /* m/s2 where the shots were fired */
#define LONGEST       (120.0)           /* s that a clod flies */
#define STATE_VERSION (1u)
#define HEAVIEST      ((gint64) 1000000000000000)       /* mg in one clod: what one pour takes */

typedef struct
{
	gdouble at[3];
	gdouble velocity[3];
	gdouble age;                    /* s */
	gint64  mass;                   /* mg */
	guint8  soil;
	guint8  clear;                  /* whether it was above the ground already */
} Clod;

struct _LrgGroundEjecta
{
	GObject    parent_instance;

	LrgGround *ground;
	guint64    fired;
	guint      n;
	Clod       clods[LRG_GROUND_CLODS];
	gint64     gone[SOILS];
};

static void lrg_ground_ejecta_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGroundEjecta, lrg_ground_ejecta, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_ground_ejecta_stateful_init))

/* ==== what to expect ==== */

/* m3 that a kilogram throws out when its middle is as high as the ground.
 *
 * Cooper 1976, figure 7, in ft3 a short ton: dry sand 1500, wet clay 10000.  He says that
 * friction between the grains is what opposes the crater and water takes it away, so the mass
 * goes here with the tangent of the angle of friction, through these two: 75 kg for a kg at
 * 33 degrees and 555 at 6.  That form is a guess.  It gives 219 at the 19.7 degrees of snow,
 * where charges of 1 lb measured about 220 (Fuchs 1957, table II), and 52 needs 37 degrees, his dry
 * alluvium.
 *
 * What holds together by more than dry soil does gives less, by the law of Holsapple and
 * Housen (Craters from Impacts and Explosions, table 4 and equation 3) for the strength
 * regime: strength to the power -3 mu / 2 with mu of 0.4, and 140 kPa for dry soil.  That
 * cohesion adds to that is a guess. */
static gdouble
get_efficiency (const LrgGroundSoil *soil)
{
	return 820.0 * lrg_det_exp (-3.68 * lrg_det_tan (soil->angle)) / soil->density *
	       lrg_det_pow (1.0 + soil->cohesion / 140e3, -0.6);
}

/* How many times as much a charge throws out as one that is half sunk in, by its scaled depth
 * in m/kg^(1/3): means of Carlson's table A.5 over the 0.0343 m3/kg that Cooper gives the same
 * ground.  Its nought at the end is a guess; the last shots there left dents. */
static gdouble
get_gain (gdouble scaled)
{
	static const gdouble curve[][2] = {
		{ 0.0, 1.0 }, { 0.05, 2.1 }, { 0.1, 3.1 }, { 0.2, 4.8 }, { 0.3, 6.8 }, { 0.4, 8.8 }, { 0.6, 13.5 },
		{ 0.8, 12.0 }, { 1.0, 5.0 }, { 1.2, 1.4 }, { 1.4, 0.6 }, { 1.6, 0.15 }, { 1.7, 0.0 },
	};
	guint i;

	for (i = 1; i < G_N_ELEMENTS (curve); i++)
		if (scaled < curve[i][0])
			return curve[i - 1u][1] + (curve[i][1] - curve[i - 1u][1]) * (scaled - curve[i - 1u][0]) / (curve[i][0] - curve[i - 1u][0]);
	return 0.0;
}

/* The same for a charge above the ground, @high in cube roots of the volume it would have made
 * in it.  Cooper 1976, equation 6: exp (-5.2 h / V^(1/3)) with the volume V that it does make,
 * so V is on both sides.  From where that has no answer it runs out to nothing: a guess. */
static gdouble
get_loss (gdouble high)
{
	const gdouble ends = 3.0 / (5.2 * G_E);
	gdouble       u = 0.0;
	guint         i;

	if (high >= ends)
		return MAX (lrg_det_exp (-3.0) * (1.0 - (high - ends) / 0.09), 0.0);
	/* Newton's way to u = 5.2 high exp (u / 3), from below; there it cannot jump over */
	for (i = 0; i < 40u; i++)
	{
		const gdouble f = 5.2 * high * lrg_det_exp (u / 3.0);

		u = MIN (u + (f - u) / MAX (1.0 - f / 3.0, 1e-3), 3.0);
	}
	return lrg_det_exp (-u);
}

gboolean
lrg_ground_soil_expect_crater (const LrgGroundSoil *soil,
                               gdouble              charge,
                               gdouble              buried,
                               LrgGroundCrater     *out)
{
	gdouble deep;
	gdouble most;
	gdouble part;
	gdouble wide;
	gdouble throws;

	g_return_val_if_fail (soil != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (!(charge >= LEAST && charge <= MOST) || !(fabs (buried) <= FARTHEST) || !lrg_ground_soil_check (soil, NULL))
		return FALSE;
	out->buried = buried;
	out->scaled = deep = buried / lrg_det_cbrt (charge);
	most = get_efficiency (soil) * charge;
	/* All lengths grow slower than by the cube root when the charge is large.  Volume by charge
	 * to the 0.94 above 256 lb is fitted to Carlson's shots of 20 tons (table A.8); what others
	 * found is 0.9 and depths by 0.3 (Sandia, OSTI 4158442, abstract) */
	if (charge > 116.12)
	{
		most *= lrg_det_pow (charge / 116.12, -0.06);
		deep *= lrg_det_pow (charge / 116.12, 0.02);
	}
	/* What gives way by being pressed together is not thrown further by a deeper charge: in
	 * snow (packs 0.95) craters of 1 lb were hardly wider from 0.6 m deep than from the top
	 * (Fuchs 1957).  In between is a guess. */
	throws = MIN ((1.0 - soil->packs) / 0.65, 1.0);
	if (buried < 0.0)
		part = get_loss (-buried / lrg_det_cbrt (most));
	else
	{
		part = get_gain (deep);
		if (part > 1.0)
			part = lrg_det_pow (part, throws);
	}
	out->volume = most * part;
	if (out->volume > 0.0)
	{
		/* Cooper 1976, equation 14: R = 1.2 V^(1/3); in Carlson's table 1.5 from 1 m/kg^(1/3)
		 * on, where half of it falls back.  A bowl with a round bottom has the depth that is
		 * left: 0.44 V^(1/3), where Cooper has 0.5 */
		wide = 1.2 + 0.3 * throws * CLAMP ((deep - 0.8) / 0.3, 0.0, 1.0);
		out->radius = wide * lrg_det_cbrt (out->volume);
		out->depth = 2.0 * out->volume / (G_PI * out->radius * out->radius);
		return TRUE;
	}
	if (buried > 0.0 && deep < 2.6)
	{
		/* Too deep: the ground is only lifted and loosened.  Up to where, how much and how
		 * wide are guesses. */
		part = MIN ((2.6 - deep) / 0.6, 1.0);
		out->mound = part * buried * (soil->density / soil->loose - 1.0);
		out->mound_radius = 0.7 * buried;
	}
	return out->mound > 0.0;
}

/* The places round a charge that are looked at.  0.35 m times the cube root is the radius of
 * the crater of a charge that lies half sunk in dry soil. */
static void
get_place (const LrgGroundBlast *blast,
           guint                 which,
           gdouble              *x,
           gdouble              *z)
{
	static const gdouble ways[9][2] = {
		{ 0.0, 0.0 }, { 1.0, 0.0 }, { -1.0, 0.0 }, { 0.0, 1.0 }, { 0.0, -1.0 },
		{ 0.70710678, 0.70710678 }, { -0.70710678, 0.70710678 }, { 0.70710678, -0.70710678 }, { -0.70710678, -0.70710678 },
	};
	const gdouble r = 0.35 * lrg_det_cbrt (blast->charge);

	*x = blast->at[0] + r * ways[which][0];
	*z = blast->at[2] + r * ways[which][1];
}

/* The mean of what lies there down to @deep.  Returns whether it is anything. */
static gboolean
mix_soil (LrgGround            *ground,
          const LrgGroundBlast *blast,
          gdouble               deep,
          LrgGroundSoil        *out)
{
	gdouble parts[SOILS] = { 0.0 };
	gdouble all = 0.0;
	guint   i;
	guint   k;

	for (i = 0; i < 9u; i++)
	{
		LrgGroundLayer layers[LRG_GROUND_LAYERS];
		gdouble        left = deep;
		gdouble        x;
		gdouble        z;

		get_place (blast, i, &x, &z);
		for (k = lrg_ground_get_layers (ground, x, z, layers); k-- > 0u && left > 0.0;)
		{
			parts[layers[k].soil] += MIN (layers[k].thickness, left);
			all += MIN (layers[k].thickness, left);
			left -= layers[k].thickness;
		}
	}
	/* a dusting on hard ground is no ground */
	if (all < 9.0 * 1e-3)
		return FALSE;
	memset (out, 0, sizeof *out);
	for (i = 0; i < SOILS; i++)
	{
		LrgGroundSoil soil;

		if (parts[i] <= 0.0 || !lrg_ground_get_soil (ground, i, &soil))
			continue;
		parts[i] /= all;
		out->density += parts[i] * soil.density;
		out->loose += parts[i] * soil.loose;
		out->tightest += parts[i] * soil.tightest;
		out->packs += parts[i] * soil.packs;
		out->angle += parts[i] * soil.angle;
		out->cohesion += parts[i] * soil.cohesion;
	}
	out->packs = MIN (out->packs, 1.0);
	/* they do not count here, but it has to be a soil */
	out->k_phi = 1e6;
	out->n = 1.0;
	out->shear = 0.01;
	return TRUE;
}

/* @out_top: the height of the ground there; @mix: what it is */
static gboolean
expect (LrgGround            *ground,
        const LrgGroundBlast *blast,
        LrgGroundCrater      *out,
        LrgGroundSoil        *mix,
        gdouble              *out_top)
{
	gdouble  top = 0.0;
	gdouble  deep;
	gdouble  buried;
	gboolean any = FALSE;
	guint    i;

	memset (out, 0, sizeof *out);
	if (!(blast->charge >= LEAST && blast->charge <= MOST) || !(fabs (blast->at[0]) <= FARTHEST) ||
	    !(fabs (blast->at[1]) <= 2.0 * FARTHEST) || !(fabs (blast->at[2]) <= FARTHEST))
		return FALSE;
	for (i = 0; i < 9u; i++)
	{
		gdouble x;
		gdouble z;

		get_place (blast, i, &x, &z);
		top += lrg_ground_get_height (ground, x, z) / 9.0;
	}
	*out_top = top;
	/* one that is in the firm floor is taken as lying on it */
	buried = top - MAX (blast->at[1], MIN (lrg_ground_get_floor (ground, blast->at[0], blast->at[2]), top));
	deep = MAX (buried, 0.15 * lrg_det_cbrt (blast->charge));
	/* how deep it goes says what it goes through, and the other way round */
	for (i = 0; i < 4u; i++)
	{
		if (!mix_soil (ground, blast, deep, mix))
		{
			memset (out, 0, sizeof *out);
			return FALSE;
		}
		any = lrg_ground_soil_expect_crater (mix, blast->charge, buried, out);
		if (!any)
			break;
		deep = MAX (out->depth, buried);
	}
	out->buried = buried;
	out->scaled = buried / lrg_det_cbrt (blast->charge);
	return any;
}

gboolean
lrg_ground_expect_crater (LrgGround            *self,
                          const LrgGroundBlast *blast,
                          LrgGroundCrater      *out)
{
	LrgGroundSoil mix;
	gdouble       top;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (blast != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	return expect (self, blast, out, &mix, &top);
}

/* ==== the object ==== */

static void
lrg_ground_ejecta_finalize (GObject *object)
{
	LrgGroundEjecta *self = LRG_GROUND_EJECTA (object);

	g_clear_object (&self->ground);
	G_OBJECT_CLASS (lrg_ground_ejecta_parent_class)->finalize (object);
}

static void
lrg_ground_ejecta_class_init (LrgGroundEjectaClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_ejecta_finalize;
}

static void
lrg_ground_ejecta_init (LrgGroundEjecta *self)
{
}

LrgGroundEjecta *
lrg_ground_ejecta_new (LrgGround *ground)
{
	LrgGroundEjecta *self;

	g_return_val_if_fail (LRG_IS_GROUND (ground), NULL);
	self = g_object_new (LRG_TYPE_GROUND_EJECTA, NULL);
	self->ground = g_object_ref (ground);
	return self;
}

LrgGround *
lrg_ground_ejecta_get_ground (LrgGroundEjecta *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), NULL);
	return self->ground;
}

/* ==== firing ==== */

/* m, a ball of what a clod has */
static gdouble
get_radius (LrgGround *ground,
            guint      soil,
            gint64     mass)
{
	LrgGroundSoil is;

	if (!lrg_ground_get_soil (ground, soil, &is))
		return 0.0;
	return lrg_det_cbrt (0.75 * (gdouble) mass / (MG * G_PI * is.density));
}

/* Puts a clod on the ground, over @radius.  What finds no ground is gone. */
static void
lay_down (LrgGroundEjecta *self,
          gdouble          x,
          gdouble          z,
          gdouble          radius,
          guint            soil,
          gint64           mass)
{
	const gdouble came = _lrg_ground_scatter (self->ground, x, z, radius, soil, (gdouble) mass / MG);

	/* all of it or nothing: whole milligrams go there and back in a double */
	if (came <= 0.0)
		self->gone[soil] += mass;
}

/* m that a clod comes apart over when it falls: small ones make a cover, not a field of
 * cones.  A guess. */
static gdouble
get_splash (const LrgGroundEjecta *self,
            const Clod            *clod)
{
	return 4.0 * get_radius (self->ground, clod->soil, clod->mass);
}

/* Throws @thrown (mg by soil) out of a crater at @x, @y, @z. */
static guint
throw_up (LrgGroundEjecta       *self,
          const LrgGroundBlast  *blast,
          const LrgGroundCrater *crater,
          gdouble                y,
          const gint64          *thrown)
{
	g_autoptr(LrgRandomStream) random = lrg_random_stream_new (blast->seed, self->fired);
	const guint before = self->n;
	gdouble all = 0.0;
	guint   kinds = 0;
	guint   wants;
	guint   soil;
	guint   i;

	for (soil = 0; soil < SOILS; soil++)
	{
		all += (gdouble) thrown[soil] / MG;
		kinds += thrown[soil] > 0 ? 1u : 0u;
	}
	/* more of them for more, and each with something to see */
	wants = (guint) CLAMP (16.0 + all / 1.5, 16.0, (gdouble) OF_ONE);
	for (soil = 0; soil < SOILS; soil++)
	{
		gdouble weights[OF_ONE];
		gdouble sum = 0.0;
		gint64  left = thrown[soil];
		guint   n;

		if (left <= 0)
			continue;
		/* rounded down, and one of each kind at least: never more than @wants and the kinds */
		n = (guint) CLAMP (((gdouble) wants - kinds) * ((gdouble) left / MG) / all, 1.0, (gdouble) OF_ONE);
		for (i = 0; i < n; i++)
		{
			const gdouble u = lrg_random_stream_next_double (random);

			/* few large ones, many small ones: a guess */
			weights[i] = 0.15 + u * u * u * 3.0;
			sum += weights[i];
		}
		for (i = 0; i < n && left > 0; i++)
		{
			/* Carlson and Jones 1965: half of what flies comes down within 2 radii of the
			 * crater, 80 % within 5.5.  1 - R / r has 50 and 82 %.  Beyond 12 radii there is
			 * nothing here, or a crater would touch the ground for hundreds of metres. */
			const gdouble far = (i + lrg_random_stream_next_double (random)) / n * (11.0 / 12.0);
			const gdouble to = crater->radius * MAX (1.0 / (1.0 - far), 1.15);
			/* the golden angle: all round, however few there are */
			const gdouble turn = i * 2.39996323 + 6.28318531 * (soil * 0.381966 + 0.1 * lrg_random_stream_next_double (random));
			const gdouble from = 0.6 * crater->radius * sqrt (lrg_random_stream_next_double (random));
			/* 40 to 65 degrees, and up to 10 more from deep below: guesses */
			const gdouble rises = (40.0 + 25.0 * lrg_random_stream_next_double (random) + 10.0 * CLAMP (crater->scaled / 0.6, 0.0, 1.0)) * G_PI / 180.0;
			/* the shots were fired on this planet; on another it goes as fast and further */
			const gdouble speed = sqrt (EARTH * (to - from) / lrg_det_sin (2.0 * rises));
			const gdouble way[2] = { lrg_det_cos (turn), lrg_det_sin (turn) };
			gint64        mass = i + 1u == n ? left : MIN ((gint64) ((gdouble) thrown[soil] * weights[i] / sum), left);
			Clod          clod = { { 0.0 }, { 0.0 }, 0.0, 0, 0, 0 };

			if (mass <= 0)
				continue;
			left -= mass;
			clod.at[0] = blast->at[0] + from * way[0];
			clod.at[1] = y + 0.02;
			clod.at[2] = blast->at[2] + from * way[1];
			clod.velocity[0] = speed * lrg_det_cos (rises) * way[0];
			clod.velocity[1] = speed * lrg_det_sin (rises);
			clod.velocity[2] = speed * lrg_det_cos (rises) * way[1];
			clod.mass = mass;
			clod.soil = (guint8) soil;
			if (self->n < LRG_GROUND_CLODS)
				self->clods[self->n++] = clod;
			else
				/* no room in the air: it is down where it would have come down */
				lay_down (self, blast->at[0] + to * way[0], blast->at[2] + to * way[1], get_splash (self, &clod), soil, mass);
		}
	}
	return self->n - before;
}

gboolean
lrg_ground_ejecta_fire (LrgGroundEjecta      *self,
                        const LrgGroundBlast *blast,
                        LrgGroundCrater      *out)
{
	LrgGroundCrater crater;
	LrgGroundSoil   mix;
	gint64          thrown[SOILS] = { 0 };
	gdouble         top;
	gdouble         lip;
	gdouble         pressed;
	guint           i;

	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), FALSE);
	g_return_val_if_fail (blast != NULL, FALSE);
	if (out == NULL)
		out = &crater;
	if (!expect (self->ground, blast, out, &mix, &top))
		return FALSE;
	if (out->volume <= 0.0)
	{
		/* a mound comes only from soil that can get looser, so nothing is divided by nought */
		out->mound_radius = MIN (out->mound_radius, WIDEST * lrg_ground_get_cell (self->ground));
		out->mound = _lrg_ground_loosen (self->ground, blast->at[0], blast->at[2], out->mound_radius, top - out->buried,
		                                 out->mound / (out->buried * (mix.density / mix.loose - 1.0)));
		return out->mound > 0.0;
	}
	if (out->radius > WIDEST * lrg_ground_get_cell (self->ground))
	{
		out->radius = WIDEST * lrg_ground_get_cell (self->ground);
		out->volume = 0.5 * G_PI * out->radius * out->radius * out->depth;
	}
	/* With these the lip has a quarter of the depth when all is down, which is what Glasstone
	 * and Dolan (6.71) give.  Where what was in the crater goes, after Carlson and Jones 1965: 0.74 of it is thrown,
	 * and the lip that is pushed up has from a quarter at the top down to 0.03 deep below.  What
	 * is left was pressed into the ground.  That soil that packs has more of that is a guess. */
	lip = 0.25 - 0.22 * CLAMP (out->scaled / 0.6, 0.0, 1.0);
	pressed = MAX (0.26 - lip, mix.packs - 0.35);
	/* the lip gets its share of what was not pressed in */
	out->volume = _lrg_ground_blow_out (self->ground, blast->at[0], blast->at[2], out->radius, out->depth, out->volume,
	                                    pressed, lip / (1.0 - pressed), thrown, &out->depth);
	if (out->volume <= 0.0)
	{
		out->radius = 0.0;
		return FALSE;
	}
	self->fired++;
	for (i = 0; i < SOILS; i++)
	{
		LrgGroundSoil soil;

		if (thrown[i] <= 0 || !lrg_ground_get_soil (self->ground, i, &soil))
			continue;
		out->masses[i] = (gdouble) thrown[i] / MG;
		out->thrown += out->masses[i];
		/* a guess: dry soil makes dust, and what sticks together does not */
		out->dust += out->masses[i] * 0.15 * CLAMP ((lrg_det_tan (soil.angle) - 0.1) / 0.55, 0.0, 1.0) / (1.0 + soil.cohesion / 2000.0);
	}
	if (out->thrown > 0.0)
		out->clods = throw_up (self, blast, out, top, thrown);
	return TRUE;
}

/* ==== flying ==== */

/* Moves a clod on.  Returns whether it is down. */
static gboolean
fly (LrgGroundEjecta *self,
     Clod            *clod,
     gdouble          gravity,
     gdouble          seconds)
{
	const gdouble was[3] = { clod->at[0], clod->at[1], clod->at[2] };
	gdouble       ground;
	gdouble       under;
	guint         i;

	for (i = 0; i < 3u; i++)
		clod->at[i] += clod->velocity[i] * seconds;
	clod->at[1] -= 0.5 * gravity * seconds * seconds;
	clod->velocity[1] -= gravity * seconds;
	clod->age += seconds;
	if (clod->age >= LONGEST)
		return TRUE;
	/* beyond the known ground there is none: it falls down there */
	if (!(fabs (clod->at[0]) <= FARTHEST && fabs (clod->at[2]) <= FARTHEST))
		return TRUE;
	ground = lrg_ground_get_height (self->ground, clod->at[0], clod->at[2]);
	under = ground - clod->at[1];
	if (under < 0.0)
	{
		clod->clear = TRUE;
		return FALSE;
	}
	/* on its way out of the crater it is let through what has just been heaped up */
	if (!clod->clear && clod->velocity[1] > 0.0)
		return FALSE;
	/* back to where it went in, or it would come down behind a steep slope */
	{
		const gdouble over = MAX (was[1] - lrg_ground_get_height (self->ground, was[0], was[2]), 0.0);
		const gdouble part = over + under > 0.0 ? over / (over + under) : 1.0;

		for (i = 0; i < 3u; i++)
			clod->at[i] = was[i] + (clod->at[i] - was[i]) * part;
	}
	return TRUE;
}

gboolean
lrg_ground_ejecta_step (LrgGroundEjecta *self,
                        gdouble          seconds)
{
	gdouble gravity;
	guint   parts;
	guint   pass;

	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), FALSE);
	if (!(seconds > 0.0) || self->n == 0)
		return self->n > 0;
	seconds = MIN (seconds, 1.0);
	/* no step so long that something fast goes through a hill */
	parts = (guint) ceil (seconds * 60.0 - 1e-6);
	parts = MAX (parts, 1u);
	seconds /= parts;
	gravity = _lrg_ground_get_gravity (self->ground);
	for (pass = 0; pass < parts && self->n > 0; pass++)
	{
		guint stays = 0;
		guint i;

		/* one after the other, in their order: what comes down first lies below */
		for (i = 0; i < self->n; i++)
		{
			Clod clod = self->clods[i];

			if (fly (self, &clod, gravity, seconds))
				lay_down (self, clod.at[0], clod.at[2], get_splash (self, &clod), clod.soil, clod.mass);
			else
				self->clods[stays++] = clod;
		}
		self->n = stays;
	}
	return self->n > 0;
}

/* ==== looking at it ==== */

guint
lrg_ground_ejecta_get_n_clods (LrgGroundEjecta *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), 0);
	return self->n;
}

gboolean
lrg_ground_ejecta_get_clod (LrgGroundEjecta *self,
                            guint            index,
                            LrgGroundClod   *out)
{
	const Clod *clod;

	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (index >= self->n)
		return FALSE;
	clod = &self->clods[index];
	memcpy (out->at, clod->at, sizeof out->at);
	memcpy (out->velocity, clod->velocity, sizeof out->velocity);
	out->soil = clod->soil;
	out->mass = (gdouble) clod->mass / MG;
	out->radius = get_radius (self->ground, clod->soil, clod->mass);
	return TRUE;
}

gdouble
lrg_ground_ejecta_get_mass (LrgGroundEjecta *self,
                            guint            soil,
                            gdouble         *out_gone)
{
	gint64 sum = 0;
	guint  i;

	g_return_val_if_fail (LRG_IS_GROUND_EJECTA (self), 0.0);
	if (out_gone != NULL)
		*out_gone = soil < SOILS ? (gdouble) self->gone[soil] / MG : 0.0;
	for (i = 0; i < self->n; i++)
		sum += self->clods[i].soil == soil ? self->clods[i].mass : 0;
	return (gdouble) sum / MG;
}

void
lrg_ground_ejecta_clear (LrgGroundEjecta *self)
{
	guint i;

	g_return_if_fail (LRG_IS_GROUND_EJECTA (self));
	for (i = 0; i < self->n; i++)
		self->gone[self->clods[i].soil] += self->clods[i].mass;
	self->n = 0;
}

/* ==== saving ==== */

static const gchar *
lrg_ground_ejecta_get_state_id (LrgSimStateful *stateful)
{
	return "ground-ejecta";
}

static void
lrg_ground_ejecta_save_state (LrgSimStateful *stateful,
                              LrgStateBuffer *buffer)
{
	LrgGroundEjecta *self = LRG_GROUND_EJECTA (stateful);
	const guint      n_soils = lrg_ground_get_n_soils (self->ground);
	guint            i;
	guint            k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, n_soils);
	lrg_state_buffer_write_uint64 (buffer, self->fired);
	for (i = 0; i < n_soils; i++)
		lrg_state_buffer_write_int64 (buffer, self->gone[i]);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	for (i = 0; i < self->n; i++)
	{
		const Clod *clod = &self->clods[i];

		for (k = 0; k < 3u; k++)
			lrg_state_buffer_write_double (buffer, clod->at[k]);
		for (k = 0; k < 3u; k++)
			lrg_state_buffer_write_double (buffer, clod->velocity[k]);
		lrg_state_buffer_write_double (buffer, clod->age);
		lrg_state_buffer_write_int64 (buffer, clod->mass);
		lrg_state_buffer_write_uint8 (buffer, clod->soil);
		lrg_state_buffer_write_uint8 (buffer, clod->clear);
	}
}

static gboolean
bad_state (GError      **error,
           const gchar  *what)
{
	g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The state of what flies is damaged: %s", what);
	return FALSE;
}

static gboolean
lrg_ground_ejecta_load_state (LrgSimStateful  *stateful,
                              LrgStateBuffer  *buffer,
                              GError         **error)
{
	LrgGroundEjecta  *self = LRG_GROUND_EJECTA (stateful);
	g_autofree Clod  *clods = g_new0 (Clod, LRG_GROUND_CLODS);
	const guint32     version = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n_soils = lrg_state_buffer_read_uint32 (buffer);
	const guint64     fired = lrg_state_buffer_read_uint64 (buffer);
	gint64            gone[SOILS] = { 0 };
	guint32           n;
	guint             i;
	guint             k;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || n_soils != lrg_ground_get_n_soils (self->ground))
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE,
		             "The state is of another ground: version %u and %u soils, not %u and %u",
		             version, n_soils, STATE_VERSION, lrg_ground_get_n_soils (self->ground));
		return FALSE;
	}
	for (i = 0; i < n_soils; i++)
	{
		gone[i] = lrg_state_buffer_read_int64 (buffer);
		/* leaves room for all that can still fly there */
		if (gone[i] < 0 || gone[i] > G_MAXINT64 / 2)
			return bad_state (error, "what is gone");
	}
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > LRG_GROUND_CLODS)
		return bad_state (error, "too many clods");
	for (i = 0; i < n; i++)
	{
		Clod *clod = &clods[i];

		for (k = 0; k < 3u; k++)
			clod->at[k] = lrg_state_buffer_read_double (buffer);
		for (k = 0; k < 3u; k++)
			clod->velocity[k] = lrg_state_buffer_read_double (buffer);
		clod->age = lrg_state_buffer_read_double (buffer);
		clod->mass = lrg_state_buffer_read_int64 (buffer);
		clod->soil = lrg_state_buffer_read_uint8 (buffer);
		clod->clear = lrg_state_buffer_read_uint8 (buffer);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		for (k = 0; k < 3u; k++)
			if (!(fabs (clod->at[k]) <= 1e9) || !(fabs (clod->velocity[k]) <= 1e7))
				return bad_state (error, "a clod that is nowhere");
		if (!(clod->age >= 0.0 && clod->age < LONGEST) || clod->mass <= 0 || clod->mass > HEAVIEST || clod->soil >= n_soils || clod->clear > 1u)
			return bad_state (error, "a clod that cannot be");
	}
	memcpy (self->clods, clods, sizeof self->clods);
	memcpy (self->gone, gone, sizeof self->gone);
	self->n = n;
	self->fired = fired;
	return TRUE;
}

static void
lrg_ground_ejecta_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_ground_ejecta_get_state_id;
	iface->save_state = lrg_ground_ejecta_save_state;
	iface->load_state = lrg_ground_ejecta_load_state;
}
