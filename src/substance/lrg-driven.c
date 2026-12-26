/* lrg-driven.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriven.
 *
 * In wood the force to push a nail on rises in two straight lines (Arima, Hayamura and
 * Maruyama 1989, nails of 2.2 to 3.8 mm pressed into hem-fir of 0.35 to 0.67 kg/l): a
 * steep one while the point parts the fibres, then a flatter one as the shank rubs.
 * Both go with the diameter and, read off their figures 4 and 8, with the square of the
 * density.  In anything else the point bears what a punch bears there, and the shank rubs
 * with a share of that; those are laws made for other things.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-driven.h"
#include "lrg-make-private.h"
#include "lrg-strike-private.h"

#define PRESSED_WITH (1.7e-4)      /* m/s in those tests: 1 cm/min */
#define LYING (0.5 * G_PI - 0.02)  /* from there on it lies flat */

typedef struct
{
	LrgStuff *stuff;
	gdouble   thick;
	gboolean  into_end;
} Layer;

/* what a layer is for the nail */
typedef struct
{
	gdouble point;       /* N when the whole point is in */
	gdouble ramp;        /* m until it is */
	gdouble rubs;        /* N/m of shank */
	gdouble share;       /* of the distance to edges that keeps wood whole; 1: enough */
	gboolean wood;
} Meets;

struct _LrgDriven
{
	GObject   parent_instance;

	LrgStuff *own;
	GObject  *thing;           /* weak */
	gdouble   diameter;
	gdouble   length;
	gdouble   head;            /* NaN: usual, and so on */
	gdouble   point;
	gdouble   hole;
	gdouble   edge;
	gdouble   end;
	gdouble   grip;
	gdouble   mass;
	Layer     layers[LRG_DRIVEN_MAX_LAYERS];
	guint     n_layers;

	/* what it has been through */
	gdouble   depth;
	gdouble   bend;
	gdouble   sunk;            /* m its head is in */
	gboolean  split;
	gboolean  snapped;
	guint     blows;
};

G_DEFINE_FINAL_TYPE (LrgDriven, lrg_driven, G_TYPE_OBJECT)

static void
lrg_driven_finalize (GObject *object)
{
	LrgDriven *self = LRG_DRIVEN (object);
	guint      i;

	for (i = 0; i < self->n_layers; i++)
		lrg_stuff_free (self->layers[i].stuff);
	lrg_stuff_free (self->own);
	g_clear_weak_pointer (&self->thing);
	G_OBJECT_CLASS (lrg_driven_parent_class)->finalize (object);
}

static void
lrg_driven_class_init (LrgDrivenClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_driven_finalize;
}

static void
lrg_driven_init (LrgDriven *self)
{
	self->head = self->point = self->hole = self->edge = self->end = self->grip = self->mass = NAN;
}

LrgDriven *
lrg_driven_new (const LrgStuff *own,
                gdouble         diameter,
                gdouble         length)
{
	LrgDriven *self;

	g_return_val_if_fail (own != NULL, NULL);
	self = g_object_new (LRG_TYPE_DRIVEN, NULL);
	self->own = lrg_stuff_copy (own);
	self->diameter = make_within (diameter, 1e-5, 10.0);
	self->length = make_within (length, 1e-4, 100.0);
	return self;
}

/* ==========================================================================
 * Its sizes
 * ========================================================================== */

static gdouble *
number_of (LrgDriven   *self,
           const gchar *name)
{
	const struct
	{
		const gchar *name;
		gdouble     *value;
	} all[] = {
		{ "head", &self->head },
		{ "point", &self->point },
		{ "hole", &self->hole },
		{ "edge-distance", &self->edge },
		{ "end-distance", &self->end },
		{ "grip", &self->grip },
		{ "mass", &self->mass }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
		if (g_strcmp0 (all[i].name, name) == 0)
			return all[i].value;
	return NULL;
}

gboolean
lrg_driven_set_number (LrgDriven   *self,
                       const gchar *name,
                       gdouble      value)
{
	gdouble *number;

	g_return_val_if_fail (LRG_IS_DRIVEN (self) && name != NULL, FALSE);
	number = number_of (self, name);
	if (number == NULL)
		return FALSE;
	*number = isnan (value) ? NAN : make_within (value, 0.0, 1e12);
	return TRUE;
}

/* a common nail: a head 2.26 times as wide (3.1 mm has 7), a point 1.6 long */
static gdouble
head_of (const LrgDriven *self)
{
	return self->snapped ? 0.0 : isnan (self->head) ? 0.007 / 0.0031 * self->diameter : self->head;
}

static gdouble
point_of (const LrgDriven *self)
{
	return isnan (self->point) ? 1.6 * self->diameter : self->point;
}

gdouble
lrg_driven_get_number (LrgDriven   *self,
                       const gchar *name)
{
	const gdouble *number;

	g_return_val_if_fail (LRG_IS_DRIVEN (self) && name != NULL, NAN);
	if (strcmp (name, "diameter") == 0)
		return self->diameter;
	if (strcmp (name, "length") == 0)
		return self->length;
	if (strcmp (name, "head") == 0)
		return head_of (self);
	if (strcmp (name, "point") == 0)
		return point_of (self);
	number = number_of (self, name);
	if (number == NULL)
		return NAN;
	return isnan (*number) ? 0.0 : *number;
}

gboolean
lrg_driven_add_layer (LrgDriven      *self,
                      const LrgStuff *stuff,
                      gdouble         thickness,
                      gboolean        into_end)
{
	Layer *layer;

	g_return_val_if_fail (LRG_IS_DRIVEN (self) && stuff != NULL, FALSE);
	if (self->n_layers == LRG_DRIVEN_MAX_LAYERS)
		return FALSE;
	layer = &self->layers[self->n_layers++];
	layer->stuff = lrg_stuff_copy (stuff);
	layer->thick = make_within (thickness, 0.0, 1e6);
	layer->into_end = into_end;
	return TRUE;
}

void
lrg_driven_set_thing (LrgDriven *self,
                      GObject   *thing)
{
	g_return_if_fail (LRG_IS_DRIVEN (self) && (thing == NULL || G_IS_OBJECT (thing)));
	g_set_weak_pointer (&self->thing, thing);
}

void
_lrg_driven_become (LrgDriven *self,
                    LrgDriven *next)
{
	Layer     layers[LRG_DRIVEN_MAX_LAYERS];
	LrgStuff *own = self->own;
	guint     n = self->n_layers;

	memcpy (layers, self->layers, sizeof layers);
	self->own = next->own;
	self->n_layers = next->n_layers;
	memcpy (self->layers, next->layers, sizeof layers);
	next->own = own;
	next->n_layers = n;
	memcpy (next->layers, layers, sizeof layers);
	self->diameter = next->diameter;
	self->length = next->length;
	self->head = next->head;
	self->point = next->point;
	self->hole = next->hole;
	self->edge = next->edge;
	self->end = next->end;
	self->grip = next->grip;
	self->mass = next->mass;
	self->depth = MIN (self->depth, self->length);
}

/* ==========================================================================
 * What it meets
 * ========================================================================== */

static void
numbers_of (const LrgStuff  *stuff,
            LrgFailureLayer *layer,
            LrgFailureCase  *about,
            FailureStuff    *out)
{
	gdouble temperature = 293.15;
	gdouble wetness = 0.0;

	lrg_stuff_get_state (stuff, &temperature, &wetness, NULL);
	memset (layer, 0, sizeof *layer);
	memset (about, 0, sizeof *about);
	layer->ask = (LrgSubstanceAskFunc) _lrg_stuff_ask_at;
	layer->substance = (gpointer) stuff;
	layer->temperature = temperature;
	layer->wetness = wetness;
	layer->thickness = 1.0;
	about->layer = layer;
	_lrg_failure_get_stuff (about, out);
}

/* Wood round a nail that is not enough to keep it whole: Eurocode 5, table 8.2 for the
 * end and the edge that nothing pulls towards, 8.18 for boards too thin to be nailed
 * without a hole.  1: enough. */
static gdouble
wood_round (const LrgDriven *self,
            const Layer     *layer,
            gdouble          density)
{
	const gdouble d = self->diameter;
	const gdouble mm = d * 1e3;
	const gdouble thin = MAX (7.0 * mm, (13.0 * mm - 30.0) * density / 400.0);
	gdouble       share = 1.0;

	if (self->hole > 0.0)
		return 1.0;
	if (self->end > 0.0)
		share = MIN (share, self->end / ((density > 460.0 ? 15.0 : 10.0) * d));
	if (self->edge > 0.0)
		share = MIN (share, self->edge / ((density > 460.0 ? 7.0 : 5.0) * d));
	return MIN (share, layer->thick * 1e3 / thin);
}

static void
meet (const LrgDriven   *self,
      const Layer       *layer,
      const StrikeRules *rules,
      gdouble            speed,
      Meets             *out)
{
	const gdouble d = self->diameter;
	const gdouble area = 0.25 * G_PI * d * d;
	/* what a drill took is not there to be parted */
	const gdouble hole = self->hole > 0.0 ? MIN (self->hole / d, 1.0) : 0.0;
	const gdouble whole = 1.0 - hole * hole;
	const gdouble point = MAX (point_of (self), 1e-6);
	FailureStuff    stuff;
	LrgFailureLayer about_layer;
	LrgFailureCase  about;
	gdouble         bears;

	memset (out, 0, sizeof *out);
	out->share = 1.0;
	out->ramp = point;
	if (layer == NULL)
		return;
	numbers_of (layer->stuff, &about_layer, &about, &stuff);
	if (stuff.grain > 2.0 && stuff.fibres < 0.5)
	{
		const gdouble dense = stuff.density * 1e-3;
		const gdouble faster = MAX (speed, 0.0) / PRESSED_WITH;
		const gdouble haste = 1.0 + rules->k[STRIKE_K_NAIL_HASTE] * (faster > 1.0 ? lrg_det_log (faster) / G_LN10 : 0.0);
		const gdouble holds = dense * dense * d * haste * whole * _lrg_stuff_get_change (layer->stuff, "hardness") * (1.0 - lrg_stuff_get_rot (layer->stuff));
		const gdouble steep = rules->k[STRIKE_K_NAIL_POINT] * holds;

		out->wood = TRUE;
		out->rubs = rules->k[STRIKE_K_NAIL_RUBS] * holds * (layer->into_end ? rules->k[STRIKE_K_NAIL_INTO_END] : 1.0);
		out->ramp = MAX (rules->k[STRIKE_K_NAIL_POINT_LENGTH] * point, 1e-6);
		out->point = MAX (steep - out->rubs, 0.0) * out->ramp;
		out->share = wood_round (self, layer, stuff.density);
		if (self->split)
		{
			out->rubs *= MIN (out->share, 1.0);
			out->point *= MIN (out->share, 1.0);
		}
		return;
	}
	if (stuff.stretch >= 0.01 && stuff.tensile < 1e-3 * stuff.stiffness && stuff.tensile < 1e5)
	{
		/* soil: what a cone bears that is pushed in, as for a bullet */
		bears = _lrg_failure_settings_k (NULL, FAILURE_K_LOOSE_STRENGTH) * stuff.stiffness;
		out->point = bears * area * whole;
		out->rubs = rules->k[STRIKE_K_STAKE_RUBS] * bears * G_PI * d;
		return;
	}
	if (_lrg_firmness_is_ductile (&stuff))
	{
		const gdouble r = 0.5 * d;
		const gdouble thick = layer->thick;
		/* a sheet is bent open, a plate is pushed aside: whichever takes less */
		const gdouble opens = 0.5 * G_PI * stuff.tensile * r * thick * (r + 0.5 * G_PI * thick) / (thick + point);

		out->point = MIN (_lrg_failure_get_cavity (&stuff) * area, opens) * whole;
		/* as the law of nails has it between metals */
		out->rubs = 0.05 * stuff.tensile / sqrt (3.0) * G_PI * d * whole;
		return;
	}
	if (_lrg_firmness_is_springy (&stuff))
	{
		/* it closes on the nail: by its stiffness, a guess */
		out->point = stuff.stiffness * area * whole;
		out->rubs = 0.1 * stuff.stiffness * G_PI * d * whole;
		return;
	}
	/* stone: it is crushed under the point, and what is crushed rubs */
	bears = MAX (stuff.hardness, 3.0 * stuff.compressive);
	out->point = bears * area * whole;
	out->rubs = rules->k[STRIKE_K_STONE_RUBS] * bears * G_PI * d * whole;
}

/* The layer the point is in at @depth, its number in @index and where it begins in
 * @from; NULL: past the last. */
static const Layer *
layer_at (const LrgDriven *self,
          gdouble          depth,
          guint           *index,
          gdouble         *from)
{
	guint i;

	*from = 0.0;
	for (i = 0; i < self->n_layers; i++)
	{
		if (depth < *from + self->layers[i].thick)
			break;
		*from += self->layers[i].thick;
	}
	*index = i;
	return i < self->n_layers ? &self->layers[i] : NULL;
}

/* N at @depth, and N/m by which it rises: @rise until @knee m further on, then @after */
static gdouble
resistance (const LrgDriven   *self,
            const StrikeRules *rules,
            gdouble            depth,
            gdouble            speed,
            gdouble           *rise,
            gdouble           *knee,
            gdouble           *after,
            gdouble           *room)
{
	Meets        here;
	Meets        before;
	gdouble      from;
	gdouble      sum = 0.0;
	gdouble      begins = 0.0;
	gdouble      in;
	gdouble      left;
	guint        index;
	guint        i;
	const Layer *layer = layer_at (self, depth, &index, &from);

	meet (self, layer, rules, speed, &here);
	memset (&before, 0, sizeof before);
	for (i = 0; i < index; i++)
	{
		meet (self, &self->layers[i], rules, speed, &before);
		sum += before.rubs * self->layers[i].thick;
		begins += self->layers[i].thick;
	}
	in = MAX (depth - begins, 0.0);
	left = MAX (1.0 - in / here.ramp, 0.0);
	/* the point leaves the one as it gets into the next */
	sum += here.rubs * in + here.point * (1.0 - left) + before.point * left;
	*rise = MAX ((here.point - before.point) / here.ramp + here.rubs, 0.0);
	*after = here.rubs;
	*knee = left > 0.0 ? here.ramp - in : 0.0;
	if (!(left > 0.0))
		*rise = here.rubs;
	*room = layer != NULL ? from + layer->thick - depth : G_MAXDOUBLE;
	return sum;
}

gdouble
lrg_driven_get_resistance (LrgDriven *self,
                           gdouble    depth,
                           gdouble    speed)
{
	StrikeRules rules;
	gdouble     ignored[4];

	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	_lrg_strike_read_rules (self->thing, &rules);
	return resistance (self, &rules, make_within (depth, 0.0, self->length), speed, &ignored[0], &ignored[1], &ignored[2], &ignored[3]);
}

/* ==========================================================================
 * How it is
 * ========================================================================== */

void
lrg_driven_set_depth (LrgDriven *self,
                      gdouble    depth)
{
	g_return_if_fail (LRG_IS_DRIVEN (self));
	self->depth = make_within (depth, 0.0, self->length);
	self->bend = self->sunk = 0.0;
	self->split = self->snapped = FALSE;
}

gdouble
lrg_driven_get_depth (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	return self->depth;
}

gdouble
lrg_driven_get_free_length (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	return self->snapped ? 0.0 : self->length - self->depth;
}

gdouble
lrg_driven_get_bend (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	return self->bend;
}

void
lrg_driven_set_bend (LrgDriven *self,
                     gdouble    bend)
{
	g_return_if_fail (LRG_IS_DRIVEN (self));
	self->bend = make_within (bend, 0.0, 0.5 * G_PI);
}

gboolean
lrg_driven_is_home (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), FALSE);
	/* what is left of it is less than anybody sees */
	return !self->snapped && self->length - self->depth <= 1e-6;
}

gboolean
lrg_driven_is_split (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), FALSE);
	return self->split;
}

gboolean
lrg_driven_is_snapped (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), FALSE);
	return self->snapped;
}

guint
lrg_driven_get_blows (LrgDriven *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0);
	return self->blows;
}

gdouble
_lrg_driven_get_sunk (LrgDriven *self)
{
	return self->sunk;
}

/* ==========================================================================
 * Blows
 * ========================================================================== */

void
lrg_driven_fill_striker (LrgDriven  *self,
                         gdouble     speed,
                         LrgStriker *striker)
{
	StrikeRules rules;
	gdouble     d;
	gdouble     head;
	gdouble     temperature = 293.15;
	gdouble     wetness = 0.0;
	gdouble     room = 0.0;

	g_return_if_fail (LRG_IS_DRIVEN (self) && striker != NULL);
	d = self->diameter;
	head = head_of (self);
	_lrg_strike_read_rules (self->thing, &rules);
	lrg_striker_init (striker, LRG_STRIKER_ROD, (LrgSubstanceAskFunc) _lrg_stuff_ask_at, self->own, d, self->length, self->mass > 0.0 ? self->mass : 0.0);
	lrg_stuff_get_state (self->own, &temperature, &wetness, NULL);
	striker->temperature = temperature;
	striker->wetness = wetness;
	striker->radius = 0.5 * MAX (head, d);
	striker->loose = 0.25 * G_PI * d * d * self->length * make_within (lrg_stuff_ask_or (self->own, "density", 7850.0), 1.0, 1e5);
	striker->grip = self->grip > 0.0 ? self->grip : 0.0;
	if (self->snapped || self->bend >= LYING)
	{
		/* it lies on what it was to go into, like a wire */
		striker->form = LRG_STRIKER_LUMP;
		striker->nose = LRG_LOAD_NOSE_ROUND;
		striker->radius = 0.5 * d;
		striker->thickness = d;
		striker->height = MAX (self->length - self->depth, d);
		striker->free_length = 0.0;
		striker->backed = TRUE;
		return;
	}
	striker->free_length = self->length - self->depth;
	striker->bent = self->bend;
	if (striker->free_length > 1e-6)
	{
		striker->gives = MAX (resistance (self, &rules, self->depth, speed, &striker->gives_rise, &striker->gives_knee, &striker->gives_rise_after, &room), 1e-3);
		striker->gives_room = MIN (room, striker->free_length);
		if (striker->gives_knee >= striker->gives_room)
			striker->gives_knee = 0.0;
		/* there the next thing begins, or its head comes down: from then on it is another
		 * one, that stands out less, and lrg_driven_strike() asks again */
		striker->seat = -1.0;
	}
	else if (head > d && self->n_layers > 0 && self->sunk < 0.5 * d)
	{
		/* its head is pressed into the first thing, half as deep as the nail is thick */
		LrgFailureLayer layer;
		LrgFailureCase  about;
		FailureStuff    stuff;
		gdouble         ignored[4];
		gdouble         bears;

		numbers_of (self->layers[0].stuff, &layer, &about, &stuff);
		bears = _lrg_firmness_get_pressure (&about, &stuff, 100.0 * head, 0.5 * head, rules.k[STRIKE_K_NARROW], 0.0);
		if (bears < 1e14)
			striker->seat = resistance (self, &rules, self->length, speed, &ignored[0], &ignored[1], &ignored[2], &ignored[3]) + bears * 0.25 * G_PI * (head * head - d * d);
		striker->seat_room = 0.5 * d - self->sunk;
	}
}

/* Wood that has too little of itself round the nail parts along its grain once the point
 * is all in. */
static void
see_whether_it_splits (LrgDriven         *self,
                       const StrikeRules *rules)
{
	gdouble from = 0.0;
	guint   i;

	for (i = 0; i < self->n_layers && !self->split && from < self->depth; i++)
	{
		Meets meets;

		meet (self, &self->layers[i], rules, 0.0, &meets);
		if (meets.wood && meets.share < rules->k[STRIKE_K_NAIL_SPLITS] && self->depth > from + MIN (meets.ramp, self->layers[i].thick))
			self->split = TRUE;
		from += self->layers[i].thick;
	}
}

LrgStrike *
lrg_driven_strike (LrgDriven        *self,
                   const LrgStriker *other,
                   gdouble           speed,
                   gdouble           lean,
                   gdouble           offset)
{
	LrgStrike   *all = NULL;
	StrikeRules  rules;
	gdouble      left = speed;
	guint        i;

	g_return_val_if_fail (LRG_IS_DRIVEN (self) && other != NULL, NULL);
	_lrg_strike_read_rules (self->thing, &rules);
	/* one blow may take it through several things, and its head into the first */
	for (i = 0; i <= 2 * LRG_DRIVEN_MAX_LAYERS; i++)
	{
		LrgStriker          own;
		LrgStrike          *blow;
		const LrgStrikeWay *way;
		gboolean            through = FALSE;

		lrg_driven_fill_striker (self, left, &own);
		own.lean = make_within (fabs (lean), 0.0, 0.5 * G_PI);
		own.offset = make_within (fabs (offset), 0.0, 10.0);
		if (i > 0)
			own.loose = 0.0;
		blow = lrg_strike_new (other, &own, left, self->thing);
		way = lrg_strike_find_way (blow, 1, "goes in");
		if (way != NULL)
		{
			self->depth = MIN (self->depth + way->gone, self->length);
			through = way->ends && way->gone >= own.gives_room * (1.0 - 1e-9) && lrg_strike_is_broken (blow, 1);
			/* past the end of one it is in the next, whatever the last digit says */
			if (through)
				self->depth = MIN (self->depth + 1e-9, self->length);
		}
		way = lrg_strike_find_way (blow, 1, "seat");
		if (way != NULL)
			self->sunk += way->gone;
		way = lrg_strike_find_way (blow, 1, "buckle");
		if (way != NULL && way->after > 0.0)
		{
			const gdouble d = self->diameter;
			LrgFailureLayer layer;
			LrgFailureCase  about;
			FailureStuff    stuff;
			gdouble         turned;

			numbers_of (self->own, &layer, &about, &stuff);
			turned = way->took / (stuff.yield * d * d * d / 6.0);
			if (turned >= rules.k[STRIKE_K_FOLDS] * stuff.stretch * (1.0 - 1e-9))
			{
				self->snapped = TRUE;
				self->bend = 0.0;
			}
			else
				self->bend = MIN (self->bend + turned, 0.5 * G_PI);
		}
		left = lrg_strike_get_speed_after (blow);
		if (all == NULL)
			all = blow;
		else
			_lrg_strike_go_on (all, blow);
		if (!through || !(left > 1e-3))
			break;
	}
	self->blows++;
	see_whether_it_splits (self, &rules);
	return all;
}

LrgStrike *
_lrg_driven_try (LrgDriven        *self,
                 const LrgStriker *other,
                 gdouble           speed,
                 gdouble           lean,
                 gdouble           offset)
{
	const gdouble  depth = self->depth;
	const gdouble  bend = self->bend;
	const gdouble  sunk = self->sunk;
	const gboolean split = self->split;
	const gboolean snapped = self->snapped;
	const guint    blows = self->blows;
	LrgStrike     *strike = lrg_driven_strike (self, other, speed, lean, offset);

	self->depth = depth;
	self->bend = bend;
	self->sunk = sunk;
	self->split = split;
	self->snapped = snapped;
	self->blows = blows;
	return strike;
}

/* ==========================================================================
 * Out again, and as a joint
 * ========================================================================== */

gdouble
lrg_driven_get_hold (LrgDriven *self)
{
	StrikeRules rules;
	gdouble     from = 0.0;
	gdouble     sum = 0.0;
	guint       i;

	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	_lrg_strike_read_rules (self->thing, &rules);
	for (i = 0; i < self->n_layers && from < self->depth; i++)
	{
		const Layer  *layer = &self->layers[i];
		const gdouble in = MIN (self->depth - from, layer->thick);
		Meets         meets;

		meet (self, layer, &rules, 0.0, &meets);
		if (meets.wood)
			/* Wood Handbook 2010, eq. 8-1, as the law of nails has it */
			sum += 54.12e6 * lrg_det_pow (make_within (lrg_stuff_ask_or (layer->stuff, "density", 400.0), 1.0, 2000.0) * 1e-3, 2.5) * self->diameter * in *
			       (layer->into_end ? 0.6 : 1.0) * (1.0 - lrg_stuff_get_rot (layer->stuff)) * (self->split ? MIN (meets.share, 1.0) : 1.0);
		else
			sum += meets.rubs * in;
		from += layer->thick;
	}
	/* it tears before that */
	return MIN (sum, 0.25 * G_PI * self->diameter * self->diameter * make_within (lrg_stuff_ask_or (self->own, "tensile-strength", 4e8), 1.0, 1e13));
}

gdouble
lrg_driven_pull (LrgDriven *self,
                 gdouble    force)
{
	gdouble before;

	g_return_val_if_fail (LRG_IS_DRIVEN (self), 0.0);
	before = self->depth;
	if (!(force > lrg_driven_get_hold (self)) || !(before > 0.0))
		return 0.0;
	/* it holds the less the further it is out: once it moves it comes */
	self->depth = 0.0;
	self->sunk = 0.0;
	return before;
}

LrgFastened *
lrg_driven_make_fastened (LrgDriven *self)
{
	g_autoptr(LrgFastening) nail = NULL;
	LrgFastened            *fastened;
	gdouble                 d;

	g_return_val_if_fail (LRG_IS_DRIVEN (self), NULL);
	d = self->diameter;
	if (self->n_layers < 2 || !(self->depth > self->layers[0].thick))
		return NULL;
	nail = lrg_fastening_new ("nail");
	lrg_fastening_set_stuff (nail, NULL, self->own);
	lrg_fastening_set_number (nail, "diameter", d);
	/* as long as it is in: that is how it holds */
	lrg_fastening_set_number (nail, "length", self->depth);
	/* one that stands out holds the first thing by rubbing alone */
	lrg_fastening_set_number (nail, "head", lrg_driven_is_home (self) ? MAX (head_of (self), d) : d);
	if (self->hole > 0.0)
		lrg_fastening_set_number (nail, "drilled", 1.0);
	if (self->edge > 0.0)
		lrg_fastening_set_number (nail, "edge-distance", self->edge);
	if (self->end > 0.0)
		lrg_fastening_set_number (nail, "end-distance", self->end);
	fastened = lrg_fastened_new (nail, self->layers[0].stuff, self->layers[0].thick, self->layers[1].stuff, self->layers[1].thick);
	lrg_fastened_set_layout (fastened, 1, 1, MAX (4.0 * d, 1e-4), MAX (4.0 * d, 1e-4));
	lrg_fastened_set_grain (fastened, 0.0, 0.0, self->layers[1].into_end ? 0.0 : 0.5 * G_PI);
	return fastened;
}

/* ==========================================================================
 * Saved and sent
 * ========================================================================== */

void
lrg_driven_save_state (LrgDriven      *self,
                       LrgStateBuffer *buffer)
{
	g_return_if_fail (LRG_IS_DRIVEN (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_double (buffer, self->depth);
	lrg_state_buffer_write_double (buffer, self->bend);
	lrg_state_buffer_write_double (buffer, self->sunk);
	lrg_state_buffer_write_boolean (buffer, self->split);
	lrg_state_buffer_write_boolean (buffer, self->snapped);
	lrg_state_buffer_write_uint32 (buffer, self->blows);
}

gboolean
lrg_driven_load_state (LrgDriven       *self,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	gdouble  numbers[3];
	gboolean split;
	gboolean snapped;
	guint    blows;
	guint    i;

	g_return_val_if_fail (LRG_IS_DRIVEN (self) && LRG_IS_STATE_BUFFER (buffer), FALSE);
	for (i = 0; i < 3; i++)
		numbers[i] = lrg_state_buffer_read_double (buffer);
	split = lrg_state_buffer_read_boolean (buffer);
	snapped = lrg_state_buffer_read_boolean (buffer);
	blows = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	self->depth = make_within (numbers[0], 0.0, self->length);
	self->bend = make_within (numbers[1], 0.0, 0.5 * G_PI);
	self->sunk = make_within (numbers[2], 0.0, self->length);
	self->split = split;
	self->snapped = snapped;
	self->blows = blows;
	return TRUE;
}
