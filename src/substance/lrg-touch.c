/* lrg-touch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Contact of two materials.  Blows: Hertz until the softer one yields, then the dent
 * that hardens as it grows until it bears what a test of hardness finds (Johnson,
 * Contact Mechanics, 1985, 6.3 and 11.4).  Rolling: Greenwood, Minshall and Tabor (Proc. R. Soc. A 259,
 * 1961).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-touch.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-private.h"
#include "lrg-weight-settings-private.h"

#define ICE_FRICTION (0.05)

G_DEFINE_BOXED_TYPE (LrgTouchSide, lrg_touch_side, lrg_touch_side_copy, lrg_touch_side_free)
G_DEFINE_BOXED_TYPE (LrgTouch, lrg_touch, lrg_touch_copy, lrg_touch_free)

LrgTouchSide *
lrg_touch_side_copy (const LrgTouchSide *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_touch_side_free (LrgTouchSide *self)
{
	g_free (self);
}

LrgTouch *
lrg_touch_copy (const LrgTouch *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_touch_free (LrgTouch *self)
{
	g_free (self);
}

/* ==========================================================================
 * Two materials
 * ========================================================================== */

/* a number above 0, or NaN */
static gdouble
positive (gdouble value)
{
	return value > 0.0 && isfinite (value) ? value : NAN;
}

gboolean
lrg_touch_side_init (LrgTouchSide *self,
                     LrgLayers    *layers,
                     gdouble       temperature,
                     gdouble       water,
                     gdouble       ice)
{
	gdouble rest;

	g_return_val_if_fail (self != NULL && layers != NULL, FALSE);
	if (!isfinite (temperature))
		temperature = 293.15;
	self->water = isfinite (water) ? CLAMP (water, 0.0, 1.0) : 0.0;
	self->ice = isfinite (ice) ? CLAMP (ice, 0.0, 1.0) : 0.0;
	self->friction = lrg_layers_ask (layers, 0, "friction", temperature, self->water, 0.0);
	rest = lrg_layers_ask (layers, 0, "friction-at-rest", temperature, self->water, 0.0);
	self->stiffness = positive (lrg_layers_ask (layers, 0, "stiffness", temperature, 0.0, 0.0));
	self->poisson = lrg_layers_ask (layers, 0, "poisson-ratio", temperature, 0.0, 0.0);
	self->hardness = positive (lrg_layers_ask (layers, 0, "hardness", temperature, 0.0, 0.0));
	self->density = positive (lrg_layers_ask (layers, 0, "density", 293.15, 0.0, 0.0));
	self->damping = lrg_layers_ask (layers, 0, "damping", temperature, 0.0, 0.0);
	self->bounce = lrg_layers_ask (layers, 0, "bounce", temperature, 0.0, 0.0);
	/* six powers of ten in time lie between a test and a blow */
	self->quick = lrg_layers_ask (layers, 0, "strength-by-decade", temperature, 0.0, 0.0);
	self->quick = self->quick > 0.0 && isfinite (self->quick) ? 1.0 + 6.0 * self->quick : 1.0;
	self->grain = lrg_layers_ask (layers, 0, "grain-stiffness", temperature, 0.0, 0.0);
	self->grain = self->grain > 0.0 && self->grain < 1.0 ? self->grain : 1.0;
	if (!isfinite (self->poisson))
		self->poisson = 0.3;
	if (!(self->friction >= 0.0) || !isfinite (self->friction))
	{
		self->friction = NAN;
		self->friction_at_rest = NAN;
		return FALSE;
	}
	self->friction_at_rest = isfinite (rest) ? MAX (rest, self->friction) : self->friction;
	if (self->ice > 0.0)
	{
		g_autoptr(LrgLayers) frozen = lrg_layers_new ();
		gdouble              slide;
		gdouble              hold;

		lrg_layers_add (frozen, "ice", LRG_LAYERS_REST, 1.0);
		slide = lrg_layers_ask (frozen, 0, "friction", MIN (temperature, 273.15), 0.0, 0.0);
		hold = lrg_layers_ask (frozen, 0, "friction-at-rest", MIN (temperature, 273.15), 0.0, 0.0);
		slide = slide >= 0.0 && isfinite (slide) ? slide : ICE_FRICTION;
		hold = isfinite (hold) ? MAX (hold, slide) : slide;
		self->friction += self->ice * (slide - self->friction);
		self->friction_at_rest += self->ice * (hold - self->friction_at_rest);
	}
	return TRUE;
}

/* how much a surface gives by pressure, 1/Pa; 0 when it is not known */
static gdouble
give (const LrgTouchSide *side)
{
	return side->stiffness > 0.0 ? (1.0 - side->poisson * side->poisson) / (side->stiffness * (side->grain > 0.0 ? side->grain : 1.0)) : 0.0;
}

void
lrg_touch_init (LrgTouch           *self,
                const LrgTouchSide *a,
                const LrgTouchSide *b)
{
	gdouble ga;
	gdouble gb;
	gdouble bounce;

	g_return_if_fail (self != NULL && a != NULL && b != NULL);
	ga = give (a);
	gb = give (b);
	self->friction = MIN (a->friction, b->friction);
	self->friction_at_rest = MIN (a->friction_at_rest, b->friction_at_rest);
	if (isnan (a->friction) || isnan (b->friction))
		self->friction = self->friction_at_rest = NAN;
	/* one of which nothing is known is taken for hard */
	self->modulus = ga + gb > 0.0 ? 1.0 / (ga + gb) : NAN;
	self->hardness = isnan (a->hardness) ? b->hardness : isnan (b->hardness) ? a->hardness : MIN (a->hardness, b->hardness);
	self->quick = !isnan (a->hardness) && (isnan (b->hardness) || a->hardness <= b->hardness) ? a->quick : b->quick;
	self->loss = 0.0;
	if (ga + gb > 0.0)
		self->loss = ((a->damping > 0.0 ? a->damping * ga : 0.0) + (b->damping > 0.0 ? b->damping * gb : 0.0)) / (ga + gb);
	/* half a swing of something with that loss factor */
	bounce = isnan (self->modulus) ? 0.0 : lrg_det_exp (-0.5 * G_PI * MIN (self->loss, 100.0));
	self->bounce = bounce;
	self->most = 1.0;
	if (ga >= gb && a->bounce >= 0.0)
		self->most = MIN (a->bounce, 1.0);
	if (gb >= ga && b->bounce >= 0.0)
		self->most = MIN (self->most, b->bounce);
}

gdouble
lrg_touch_get_yield_speed (const LrgTouch *self,
                           gdouble         mass,
                           gdouble         radius)
{
	gdouble hardness;
	gdouble p;
	gdouble speed;

	g_return_val_if_fail (self != NULL, INFINITY);
	if (!(self->modulus > 0.0) || !(self->hardness > 0.0) || !(mass > 0.0) || !(radius > 0.0))
		return INFINITY;
	/* V^2 = 16 / 15 (pi / 2)^5 p^5 R^3 / (E^4 m), in an order that does not overflow */
	hardness = self->hardness * (self->quick > 0.0 ? self->quick : 1.0);
	p = hardness / self->modulus;
	speed = 3.1939 * p * p * sqrt (hardness * radius * radius * radius / mass);
	return isnan (speed) ? INFINITY : speed;
}

/* What a dent leaves of a blow, by its speed over that at which the middle would bear the
 * whole hardness (lrg_touch_get_yield_speed()): 2^-2, 2^-1.5 ... 2^18.  The pressure under
 * the ball is 1.1 Y when the softer one first yields, inside, and rises with the logarithm
 * of the width of the dent to its hardness, 2.8 Y, where E a / (Y R) is 40 (Johnson 1985,
 * figure 6.20).  Work into the dent is pressure by what it holds, a^4 / 4R less what springs
 * back; what is left is Hertz' energy, 3 F^2 / (10 a E).  All of that by its first dent is
 * one curve for all materials: build it once more with those numbers to check it, which
 * tests/test-weight-bodies.c does. */
static gdouble
left_by_dent (gdouble x)
{
	static const gdouble curve[] = {
		1.0000, 0.9821, 0.9586, 0.9333, 0.9060, 0.8770, 0.8466, 0.8150, 0.7825, 0.7494,
		0.7160, 0.6825, 0.6493, 0.6164, 0.5841, 0.5525, 0.5218, 0.4878, 0.4468, 0.4102,
		0.3770, 0.3466, 0.3185, 0.2927, 0.2689, 0.2470, 0.2268, 0.2082, 0.1911, 0.1754,
		0.1609, 0.1477, 0.1355, 0.1243, 0.1140, 0.1046, 0.0959, 0.0880, 0.0807, 0.0740,
		0.0679
	};
	const guint n = G_N_ELEMENTS (curve);
	gdouble     at;
	guint       i;

	if (!(x > 0.25))
		return 1.0;
	at = 2.0 * (lrg_det_log (MIN (x, 1e300)) / 0.69314718055994531 + 2.0);
	/* from there on by the fourth root of the speed */
	if (!(at < n - 1u))
		return curve[n - 1u] * lrg_det_exp (-0.125 * 0.69314718055994531 * (at - (n - 1u)));
	i = (guint) at;
	return curve[i] + (at - i) * (curve[i + 1u] - curve[i]);
}

/* Pa: what is harder was seen to bounce without a dent when its bounce was measured, on
 * granite at 2 m/s; the bounce of wood, plastic and rubber is that on concrete at 4 m/s, with
 * the dents they had there */
#define NO_DENTS 4e8
/* what is as hard as a third of its stiffness springs back from any dent: rubber (a guess) */
#define SPRINGS  0.3

gdouble
lrg_touch_get_restitution (const LrgTouch *self,
                           gdouble         speed,
                           gdouble         mass,
                           gdouble         radius)
{
	gdouble e;

	g_return_val_if_fail (self != NULL, 0.0);
	if (!(speed > 0.0) || !isfinite (speed))
		return MIN (self->bounce, self->most);
	e = self->hardness > SPRINGS * self->modulus ? 1.0 : left_by_dent (speed / lrg_touch_get_yield_speed (self, mass, radius));
	/* what was measured has the losses of the swing in it, and in what is soft its dents */
	if (self->hardness >= NO_DENTS)
		return CLAMP (e * MIN (self->bounce, self->most), 0.0, 1.0);
	return CLAMP (e * self->bounce, 0.0, self->most);
}

gdouble
lrg_touch_get_time (const LrgTouch *self,
                    gdouble         speed,
                    gdouble         mass,
                    gdouble         radius)
{
	gdouble elastic;
	gdouble plastic = 0.0;
	gdouble hard;

	g_return_val_if_fail (self != NULL, NAN);
	if (!(self->modulus > 0.0) || !(speed > 0.0) || !(mass > 0.0) || !(radius > 0.0) || !isfinite (speed) || !isfinite (mass) || !isfinite (radius))
		return NAN;
	elastic = 2.87 * lrg_det_exp (0.2 * lrg_det_log (mass * mass / (radius * self->modulus * self->modulus * speed)));
	hard = self->hardness * (self->quick > 0.0 ? self->quick : 1.0);
	/* a quarter of a swing on a dent that pushes back with 2 pi R H, and half the time
	 * of the elastic part to come back, as LrgImpact has it */
	if (hard > 0.0 && speed > lrg_touch_get_yield_speed (self, mass, radius))
		plastic = sqrt (G_PI * mass / (8.0 * radius * hard)) + 0.5 * elastic;
	return MAX (elastic, plastic);
}

gdouble
lrg_touch_side_get_mobility (const LrgTouchSide *self,
                             gdouble             thickness)
{
	gdouble bending;

	g_return_val_if_fail (self != NULL, 0.0);
	if (!(self->stiffness > 0.0) || !(self->density > 0.0) || !(thickness > 0.0) || !isfinite (thickness))
		return 0.0;
	bending = self->stiffness * thickness * thickness * thickness / (12.0 * (1.0 - self->poisson * self->poisson));
	return 1.0 / (8.0 * sqrt (bending * self->density * thickness));
}

gdouble
lrg_touch_get_plate_loss (const LrgTouch *self,
                          gdouble         mobility,
                          gdouble         speed,
                          gdouble         mass,
                          gdouble         radius)
{
	gdouble spring;
	gdouble rate;

	g_return_val_if_fail (self != NULL, 1.0);
	if (!(mobility > 0.0) || !(self->modulus > 0.0) || !(speed > 0.0) || !(mass > 0.0) || !(radius > 0.0))
		return 1.0;
	/* m s'' + F + m a F' = 0 with F = K s^(3/2) has one number in it, a K^(2/5)
	 * m^(3/5) V^(1/5); its solutions lie on exp (-1.719 of that) within a hundredth */
	spring = 4.0 / 3.0 * self->modulus * sqrt (radius);
	rate = mobility * lrg_det_exp (0.4 * lrg_det_log (spring) + 0.6 * lrg_det_log (mass) + 0.2 * lrg_det_log (speed));
	return lrg_det_exp (-1.719 * MIN (rate, 50.0));
}

/* half as wide as the patch is, m */
static gdouble
patch (const LrgTouch *self,
       gdouble         load,
       gdouble         radius)
{
	gdouble a;

	if (!(self->modulus > 0.0) || !(load > 0.0) || !(radius > 0.0) || !isfinite (load) || !isfinite (radius))
		return 0.0;
	a = lrg_det_cbrt (0.75 * load * radius / self->modulus);
	/* it cannot press harder than the softer one bears */
	if (self->hardness > 0.0)
		a = MAX (a, sqrt (load / (G_PI * self->hardness)));
	return MIN (a, radius);
}

gdouble
lrg_touch_get_rolling (const LrgTouch *self,
                       gdouble         load,
                       gdouble         radius)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return 3.0 / 16.0 * (1.0 - self->bounce * self->bounce) * patch (self, load, radius);
}

gdouble
lrg_touch_get_depth (const LrgTouch *self,
                     gdouble         load,
                     gdouble         radius)
{
	gdouble elastic;
	gdouble marked;

	g_return_val_if_fail (self != NULL, NAN);
	if (!(load > 0.0) || !(radius > 0.0))
		return 0.0;
	if (!(self->modulus > 0.0) || !isfinite (load) || !isfinite (radius))
		return NAN;
	elastic = lrg_det_cbrt (0.75 * load * radius / self->modulus);
	elastic = elastic * elastic / radius;
	marked = self->hardness > 0.0 ? load / (2.0 * G_PI * self->hardness * radius) : 0.0;
	return MAX (elastic, marked);
}

gdouble
lrg_touch_side_get_depth (const LrgTouchSide *self,
                          gdouble             load,
                          gdouble             area,
                          gdouble             thickness)
{
	gdouble pressure;

	g_return_val_if_fail (self != NULL, NAN);
	if (!(load > 0.0) || !(thickness > 0.0))
		return 0.0;
	if (!(self->stiffness > 0.0) || !(area > 0.0))
		return NAN;
	pressure = load / area;
	if (self->hardness > 0.0 && pressure >= self->hardness)
		return thickness;
	return thickness * MIN (pressure / self->stiffness, 1.0);
}

/* ==========================================================================
 * The bodies of a world
 * ========================================================================== */

typedef struct
{
	LrgTouchSide side;
	gdouble      radius;     /* of a ball that touches as it does */
	gdouble      thin;       /* m, the least of its three sizes; 0: not known */
	gboolean     plate;      /* and that is little against the others */
	gboolean     round;      /* it can roll */
	guint        version;
	LrgSubstance *substance; /* of the library, or NULL */
	LrgLayers   *layers;     /* what @side was made of, or NULL */
	gdouble      temperature;
	gdouble      scale[3];   /* friction, bounce, rolling of this one thing; 0: as all */
	gboolean     scaled;
	gfloat       typed[2];   /* friction, bounce that somebody typed in; NAN: nobody did */
	gfloat       grip;       /* friction on whatever it touches, or NAN */
} Known;

typedef struct
{
	LrgTouch touch;
	guint    a;
	guint    b;
	gdouble  radius;         /* of both together: 1 / (1 / Ra + 1 / Rb) */
	gdouble  rolls;          /* radius of what rolls; 0: nothing does */
	gdouble  scale[3];       /* friction, bounce, rolling */
	gboolean given;          /* somebody measured it */
	gdouble  mobility;       /* of those that are plates */
	gdouble  soft[2];        /* m by (N/m2): what the two give by pressure; 0: hard */
	gdouble  thin[2];        /* m: how thick those are */
	gfloat   typed[2];       /* friction, bounce by hand, or NAN */
} Pair;

struct _LrgTouches
{
	GObject           parent_instance;

	LrgDynamicsWorld *world;     /* it holds us, not we it */
	GHashTable       *bodies;    /* id -> Known */
	GHashTable       *pairs;     /* two ids -> Pair */
	guint             version;
	guint             changes;   /* of the materials all of it follows from */
	guint             ruled;     /* version of @settings in the pairs */
	LrgWeightSettings *settings;
	LrgTouchFunc      law;
	gpointer          law_data;
	GDestroyNotify    law_destroy;
};

G_DEFINE_FINAL_TYPE (LrgTouches, lrg_touches, G_TYPE_OBJECT)

static void
free_known (gpointer data)
{
	g_clear_object (&((Known *) data)->substance);
	g_clear_pointer (&((Known *) data)->layers, lrg_layers_unref);
	g_free (data);
}

static void
lrg_touches_finalize (GObject *object)
{
	LrgTouches *self = LRG_TOUCHES (object);

	g_hash_table_unref (self->bodies);
	g_hash_table_unref (self->pairs);
	g_clear_object (&self->settings);
	if (self->law_destroy != NULL)
		self->law_destroy (self->law_data);
	G_OBJECT_CLASS (lrg_touches_parent_class)->finalize (object);
}

static void
lrg_touches_class_init (LrgTouchesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_touches_finalize;
}

/* ids that lie beside each other are what a heap of things has; g_int64_hash() puts
 * all of (1, 2), (3, 4), (5, 6) into one place */
static guint
hash_key (gconstpointer key)
{
	return (guint) ((*(const guint64 *) key * G_GUINT64_CONSTANT (0x9E3779B97F4A7C15)) >> 32);
}

static void
lrg_touches_init (LrgTouches *self)
{
	self->bodies = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, free_known);
	self->pairs = g_hash_table_new_full (hash_key, g_int64_equal, g_free, g_free);
}

static guint64
pair_key (guint a,
          guint b)
{
	return ((guint64) MIN (a, b) << 32) | MAX (a, b);
}

static void
ask_pair (LrgSubstanceLibrary *library,
          LrgSubstance        *first,
          LrgSubstance        *second,
          gdouble              wet,
          gdouble              temperature,
          gdouble             *slides,
          gdouble             *holds)
{
	g_autoptr(LrgSubstancePair) two = lrg_substance_library_get_pair (library, first, second);

	*slides = two != NULL ? lrg_substance_pair_get_friction (two, wet, temperature) : NAN;
	*holds = two != NULL ? lrg_substance_pair_get_friction_at_rest (two, wet, temperature) : NAN;
}

/* what gives less than a hair under a man is hard */
#define SOFT (2.0e7)

static void
set_soft (Pair        *pair,
          guint        which,
          const Known *known)
{
	const gdouble stiff = known->side.stiffness;

	pair->thin[which] = known->thin;
	pair->soft[which] = known->thin > 0.0 && stiff > 0.0 && stiff < SOFT ? known->thin / stiff : 0.0;
}

static void
set_scale (LrgTouches  *self,
           Pair        *pair,
           const Known *ka,
           const Known *kb)
{
	const WeightRules *rules = _lrg_weight_settings_get_rules (self->settings);
	const gdouble      all[3] = { rules->friction_scale, rules->bounce_scale, rules->rolling_scale };
	guint              i;

	/* of two that are set apart from each other it is what lies between */
	for (i = 0; i < 3; i++)
		pair->scale[i] = ka->scaled || kb->scaled ? sqrt ((ka->scaled ? ka->scale[i] : all[i]) * (kb->scaled ? kb->scale[i] : all[i])) : all[i];
}

/* What was worked out is not kept; what was said is. */
static gboolean
forget_worked_out (gpointer key,
                   gpointer value,
                   gpointer user_data)
{
	LrgTouches    *self = user_data;
	const guint64 *two = key;
	Pair          *pair = value;
	const Known   *ka = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER ((guint) (*two >> 32)));
	const Known   *kb = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER ((guint) (*two & 0xffffffffu)));

	if (!pair->given || ka == NULL || kb == NULL)
		return TRUE;
	set_scale (self, pair, ka, kb);
	return FALSE;
}

/* a material or a pair is another one now, or the settings are */
static void
follow (LrgTouches *self)
{
	const guint    changes = _lrg_substance_get_changes ();
	const guint    ruled = self->settings != NULL ? _lrg_weight_settings_get_version (self->settings) : 0;
	GHashTableIter iter;
	gpointer       value;

	if (G_LIKELY (self->changes == changes && self->ruled == ruled))
		return;
	self->ruled = ruled;
	g_hash_table_foreach_remove (self->pairs, forget_worked_out, self);
	if (self->changes == changes)
		return;
	self->changes = changes;
	g_hash_table_iter_init (&iter, self->bodies);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Known *known = value;

		if (known->layers != NULL)
			lrg_touch_side_init (&known->side, known->layers, known->temperature, known->side.water, known->side.ice);
	}
}

static Pair *
find_pair (LrgTouches *self,
           guint       a,
           guint       b)
{
	const guint64 key = pair_key (a, b);
	const Known  *ka = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (MIN (a, b)));
	const Known  *kb = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (MAX (a, b)));
	Pair         *pair;
	gdouble       curve;

	if (ka == NULL || kb == NULL)
		return NULL;
	follow (self);
	pair = g_hash_table_lookup (self->pairs, &key);
	if (pair != NULL && pair->a == ka->version && pair->b == kb->version)
		return pair;
	pair = g_new0 (Pair, 1);
	pair->a = ka->version;
	pair->b = kb->version;
	lrg_touch_init (&pair->touch, &ka->side, &kb->side);
	if (ka->substance != NULL && kb->substance != NULL)
	{
		/* measured pairs, and what water and ice do to them */
		LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
		const gdouble        wet = MAX (ka->side.water, kb->side.water);
		const gdouble        warm = 0.5 * (ka->temperature + kb->temperature);
		const gdouble        icy = MAX (ka->side.ice, kb->side.ice);
		gdouble              slides;
		gdouble              holds;

		ask_pair (library, ka->substance, kb->substance, wet, warm, &slides, &holds);
		if (icy > 0.0)
		{
			/* where there is ice it is the ice that touches */
			LrgSubstance *ice = lrg_substance_library_get (library, "ice", NULL);
			LrgSubstance *first = ka->side.ice > 0.0 ? ice : ka->substance;
			LrgSubstance *second = kb->side.ice > 0.0 ? ice : kb->substance;
			gdouble       ice_slides = NAN;
			gdouble       ice_holds = NAN;

			if (ice != NULL)
				ask_pair (library, first, second, wet, MIN (warm, 273.15), &ice_slides, &ice_holds);
			slides += icy * (ice_slides - slides);
			holds += icy * (ice_holds - holds);
		}
		if (slides >= 0.0 && isfinite (slides))
		{
			pair->touch.friction = slides;
			pair->touch.friction_at_rest = holds >= slides && isfinite (holds) ? holds : slides;
		}
	}
	if (self->law != NULL)
		self->law (&ka->side, &kb->side, &pair->touch, self->law_data);
	set_scale (self, pair, ka, kb);
	set_soft (pair, 0, ka);
	set_soft (pair, 1, kb);
	/* two that were typed go together as the solver has it */
	pair->typed[0] = isnan (ka->typed[0]) ? kb->typed[0] : isnan (kb->typed[0]) ? ka->typed[0] : sqrtf (ka->typed[0] * kb->typed[0]);
	if (!isnan (ka->grip) || !isnan (kb->grip))
		pair->typed[0] = isnan (ka->grip) ? kb->grip : isnan (kb->grip) ? ka->grip : MIN (ka->grip, kb->grip);
	pair->typed[1] = isnan (ka->typed[1]) ? kb->typed[1] : isnan (kb->typed[1]) ? ka->typed[1] : MAX (ka->typed[1], kb->typed[1]);
	pair->mobility = (ka->plate ? lrg_touch_side_get_mobility (&ka->side, ka->thin) : 0.0) + (kb->plate ? lrg_touch_side_get_mobility (&kb->side, kb->thin) : 0.0);
	curve = (ka->radius > 0.0 ? 1.0 / ka->radius : 0.0) + (kb->radius > 0.0 ? 1.0 / kb->radius : 0.0);
	pair->radius = curve > 0.0 ? 1.0 / curve : 0.0;
	pair->rolls = ka->round ? ka->radius : 0.0;
	if (kb->round)
		pair->rolls = pair->rolls > 0.0 ? MIN (pair->rolls, kb->radius) : kb->radius;
	/* bodies that are gone leave pairs behind: now and then all begin anew */
	if (g_hash_table_size (self->pairs) > 1024u + 16u * g_hash_table_size (self->bodies))
		g_hash_table_foreach_remove (self->pairs, forget_worked_out, self);
	g_hash_table_replace (self->pairs, g_memdup2 (&key, sizeof key), pair);
	return pair;
}

static gboolean
say_pair (LrgDynamicsWorld *world,
          LrgDynamicsPair  *pair,
          gpointer          user_data)
{
	const Pair        *p = find_pair (user_data, pair->body_a, pair->body_b);
	const WeightRules *rules = _lrg_weight_settings_get_rules (LRG_TOUCHES (user_data)->settings);

	if (p == NULL || isnan (p->touch.friction))
		return FALSE;
	pair->friction = (gfloat) (p->touch.friction * p->scale[0]);
	pair->friction_at_rest = (gfloat) (p->touch.friction_at_rest * p->scale[0]);
	/* slower blows are left to come to rest by the solver */
	if (pair->closing_speed > rules->bounce_from)
	{
		LrgDynamicsBodyKind kind;
		gdouble             ma = 0.0;
		gdouble             mb = 0.0;

		if (lrg_dynamics_world_get_body_kind (world, pair->body_a, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC)
			ma = lrg_dynamics_world_get_mass (world, pair->body_a);
		if (lrg_dynamics_world_get_body_kind (world, pair->body_b, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC)
			mb = lrg_dynamics_world_get_mass (world, pair->body_b);
		pair->restitution = (gfloat) lrg_touch_get_restitution (&p->touch, pair->closing_speed, ma > 0.0 && mb > 0.0 ? ma * mb / (ma + mb) : MAX (ma, mb), p->radius) * (gfloat) p->scale[1];
		if (p->mobility > 0.0)
			pair->restitution *= (gfloat) lrg_touch_get_plate_loss (&p->touch, p->mobility, pair->closing_speed, ma > 0.0 && mb > 0.0 ? ma * mb / (ma + mb) : MAX (ma, mb), p->radius);
	}
	if (!isnan (p->typed[0]))
		pair->friction = pair->friction_at_rest = p->typed[0];
	if (!isnan (p->typed[1]))
		pair->restitution = pair->closing_speed > rules->bounce_from ? p->typed[1] : 0.0f;
	if (rules->sinking && (p->soft[0] > 0.0 || p->soft[1] > 0.0) && pair->load > 0.0f)
	{
		/* on a point it stands on as much as it has pressed down */
		const gdouble area = MAX (pair->area, 0.1 * p->radius * p->radius);
		gdouble       deep = 0.0;
		guint         i;

		for (i = 0; i < 2 && area > 0.0; i++)
		{
			const gdouble by = p->soft[i] * pair->load / area;

			/* it gets harder the flatter it is, and never thinner than nothing */
			if (by > 0.0)
				deep += by / (1.0 + by / p->thin[i]);
		}
		pair->sink = (gfloat) deep;
	}
	if (p->rolls > 0.0 && pair->load > 0.0f)
		pair->rolling = (gfloat) (lrg_touch_get_rolling (&p->touch, pair->load, p->radius) * p->scale[2]);
	return TRUE;
}

LrgTouches *
lrg_touches_get (LrgDynamicsWorld *world)
{
	static GQuark quark = 0;
	LrgTouches   *self;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);
	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-touches");
	self = g_object_get_qdata (G_OBJECT (world), quark);
	if (self != NULL)
		return self;
	self = g_object_new (LRG_TYPE_TOUCHES, NULL);
	self->world = world;
	g_object_set_qdata_full (G_OBJECT (world), quark, self, g_object_unref);
	lrg_dynamics_world_set_pair_func (world, say_pair, self, NULL);
	return self;
}

void
lrg_touches_set_law (LrgTouches     *self,
                     LrgTouchFunc    law,
                     gpointer        user_data,
                     GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_TOUCHES (self));
	if (self->law_destroy != NULL)
		self->law_destroy (self->law_data);
	self->law = law;
	self->law_data = user_data;
	self->law_destroy = destroy;
	g_hash_table_foreach_remove (self->pairs, forget_worked_out, self);
}

void
lrg_touches_set_settings (LrgTouches        *self,
                          LrgWeightSettings *settings)
{
	g_return_if_fail (LRG_IS_TOUCHES (self));
	g_return_if_fail (settings == NULL || LRG_IS_WEIGHT_SETTINGS (settings));
	g_set_object (&self->settings, settings);
}

void
_lrg_touches_set_body_scale (LrgTouches        *self,
                             guint              body,
                             LrgWeightSettings *settings)
{
	Known *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));

	if (known == NULL)
		return;
	known->scaled = settings != NULL;
	if (settings != NULL)
	{
		const WeightRules *rules = _lrg_weight_settings_get_rules (settings);

		known->scale[0] = rules->friction_scale;
		known->scale[1] = rules->bounce_scale;
		known->scale[2] = rules->rolling_scale;
	}
	known->version = ++self->version;
}

void
_lrg_touches_set_body_typed (LrgTouches *self,
                             guint       body,
                             gfloat      friction,
                             gfloat      restitution)
{
	Known *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));

	if (known == NULL)
		return;
	known->typed[0] = friction;
	known->typed[1] = restitution;
	known->version = ++self->version;
}

void
_lrg_touches_set_body_grip (LrgTouches *self,
                            guint       body,
                            gfloat      friction)
{
	Known *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));

	if (known == NULL)
		return;
	known->grip = friction;
	known->version = ++self->version;
}

static gboolean
forget_pair (gpointer key,
             gpointer value,
             gpointer user_data)
{
	const guint64 *two = key;
	const guint    body = GPOINTER_TO_UINT (user_data);

	(void) value;
	return (guint) (*two >> 32) == body || (guint) (*two & 0xffffffffu) == body;
}

void
lrg_touches_set_body (LrgTouches         *self,
                      guint               body,
                      const LrgTouchSide *side,
                      gdouble             radius)
{
	LrgPhysicsShape *shape;
	Known           *known;
	gdouble          volume;

	g_return_if_fail (LRG_IS_TOUCHES (self));
	g_hash_table_foreach_remove (self->pairs, forget_pair, GUINT_TO_POINTER (body));
	if (side == NULL)
	{
		g_hash_table_remove (self->bodies, GUINT_TO_POINTER (body));
		return;
	}
	known = g_new0 (Known, 1);
	known->side = *side;
	known->typed[0] = known->typed[1] = known->grip = NAN;
	known->version = ++self->version;
	shape = lrg_dynamics_world_get_shape (self->world, body);
	if (shape != NULL)
		switch (lrg_physics_shape_get_kind (shape))
		{
		case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
		case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
			known->radius = lrg_physics_shape_get_radius (shape);
			known->round = TRUE;
			break;
		case LRG_PHYSICS_SHAPE_KIND_PLANE:
		case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
		case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
			break;
		case LRG_PHYSICS_SHAPE_KIND_BOX:
		case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
		case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		default:
			/* what stands still is a floor or a wall: flat */
			volume = lrg_physics_shape_get_volume (shape);
			{
				LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;

				lrg_dynamics_world_get_body_kind (self->world, body, &kind, NULL);
				if (kind == LRG_DYNAMICS_BODY_DYNAMIC && volume > 0.0)
					known->radius = lrg_det_cbrt (volume * 0.75 / G_PI);
			}
			break;
		}
	if (radius > 0.0 && isfinite (radius))
		known->radius = radius;
	if (shape != NULL)
	{
		gfloat low[3];
		gfloat high[3];
		gfloat size[3];
		guint  k;

		lrg_physics_shape_get_local_bounds (shape, low, high);
		for (k = 0; k < 3; k++)
			size[k] = high[k] - low[k];
		known->thin = MIN (MIN (size[0], size[1]), size[2]);
		if (!isfinite (known->thin))
			known->thin = 0.0;
		/* the middle one tells a plate from a rod */
		known->plate = known->thin > 0.0 && MAX (MIN (size[0], size[1]), MIN (MAX (size[0], size[1]), size[2])) > 8.0 * known->thin;
	}
	g_hash_table_replace (self->bodies, GUINT_TO_POINTER (body), known);
}

gboolean
lrg_touches_set_body_layers (LrgTouches *self,
                             guint       body,
                             LrgLayers  *layers,
                             gdouble     temperature,
                             gdouble     water,
                             gdouble     ice)
{
	LrgTouchSide  side;
	LrgSubstance *substance;

	g_return_val_if_fail (LRG_IS_TOUCHES (self) && layers != NULL, FALSE);
	if (!lrg_touch_side_init (&side, layers, temperature, water, ice))
	{
		lrg_touches_set_body (self, body, NULL, 0.0);
		return FALSE;
	}
	lrg_touches_set_body (self, body, &side, 0.0);
	substance = lrg_layers_get_substance (layers, 0);
	{
		Known *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));

		known->layers = lrg_layers_ref (layers);
		known->substance = substance != NULL ? g_object_ref (substance) : NULL;
		known->temperature = isfinite (temperature) ? temperature : 293.15;
	}
	return TRUE;
}

const LrgTouchSide *
lrg_touches_get_body (LrgTouches *self,
                      guint       body)
{
	const Known *known;

	g_return_val_if_fail (LRG_IS_TOUCHES (self), NULL);
	known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));
	return known != NULL ? &known->side : NULL;
}

void
lrg_touches_set_pair (LrgTouches     *self,
                      guint           a,
                      guint           b,
                      const LrgTouch *touch)
{
	const guint64 key = pair_key (a, b);
	Pair         *pair;

	g_return_if_fail (LRG_IS_TOUCHES (self));
	if (touch == NULL)
	{
		g_hash_table_remove (self->pairs, &key);
		return;
	}
	pair = find_pair (self, a, b);
	if (pair != NULL)
	{
		pair->touch = *touch;
		pair->given = TRUE;
	}
}
