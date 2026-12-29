/* lrg-soft-filling.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftFilling.  The laws, what they were held against and what is guessed:
 * docs/modules/soft/fillings.org.
 */

#include "config.h"

#include <gio/gio.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-private.h"

#define STATE_MARK (0x314c4946u)      /* "FIL1" */
#define TEST_LOAD  (14.8)             /* Pa: 94.25 g on a cylinder of 288 mm (EN 12130) */
#define LOOSE_LOAD (2.08)             /* Pa: Fuller's 0.03 N on 120 x 120 mm, where a test began */

/* The guesses, all of them. */
#define DEEP       (0.7)              /* a strain that flattens a filling all the way */
#define LOOSE_GRIP (10.0)             /* times its loft's density: there half of what flattened no longer counts */
#define MANY       (80000.0)          /* times pressed, as in the test of ISO 3385 */
#define OFTEN      (0.3)              /* wear goes as this power of that */
#define FOAM_WORN  (0.05)             /* of its height, after so many */
#define FOAM_LIMP  (4.0)              /* its strength loses so many times that share */
#define FIBRE_WORN (0.15)
#define ONE_PRESS  (0.5)              /* the strain that counts as once */

struct _LrgSoftFilling
{
	GObject       parent_instance;

	LrgStuff     *stuff;
	gdouble       mass;
	gdouble       wetness;
	SoftStuffing  law;
	SoftUse       use;
	gdouble       pace[3];
	LrgSoftSpring *spring;        /* one of them, that all are like */
};

G_DEFINE_FINAL_TYPE (LrgSoftFilling, lrg_soft_filling, G_TYPE_OBJECT)

GType
lrg_soft_filling_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SOFT_FILLING_FIBRES, "LRG_SOFT_FILLING_FIBRES", "fibres" },
			{ LRG_SOFT_FILLING_FOAM, "LRG_SOFT_FILLING_FOAM", "foam" },
			{ LRG_SOFT_FILLING_SPRINGS, "LRG_SOFT_FILLING_SPRINGS", "springs" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSoftFillingKind", values));
	}
	return type;
}

/* ==== the laws ==== */

gdouble
_lrg_soft_stuffing_ask (const SoftStuffing *law,
                        const SoftUse      *use,
                        gdouble             density,
                        gdouble             strain,
                        gdouble            *out_slope)
{
	gdouble slope = 0.0;
	gdouble push = 0.0;

	strain = MIN (strain, 0.995);
	if (law->kind == LRG_SOFT_FILLING_FIBRES)
	{
		const gdouble x = density / (1.0 - strain) * law->loft * (1.0 - use->worn);
		const gdouble u = x * x / (LOOSE_GRIP * LOOSE_GRIP);
		const gdouble grip = 1.0 / (1.0 + u);
		const gdouble y = x * (1.0 - use->flat * grip);

		if (y > law->loose)
		{
			const gdouble whole = TEST_LOAD * lrg_det_pow (y, law->power);

			push = whole - TEST_LOAD * lrg_det_pow (law->loose, law->power);
			slope = law->power * whole / y * (1.0 - use->flat * (1.0 - u) * grip * grip) * x / (1.0 - strain);
		}
	}
	else if (law->kind == LRG_SOFT_FILLING_FOAM)
	{
		const gdouble lost = MIN (use->flat + use->worn, 0.9);
		const gdouble hard = MAX (1.0 - FOAM_LIMP * use->worn, 0.3);
		const gdouble e = (strain - lost) / (1.0 - lost);

		if (e <= 0.0)
		{
			push = hard * law->stiff * e;
			slope = hard * law->stiff / (1.0 - lost);
		}
		else
		{
			const gdouble at = MIN (e, law->full - 0.02);
			const gdouble gone = lrg_det_exp (-law->stiff * at / law->plateau);
			const gdouble near = law->full / (law->full - at);

			push = hard * law->plateau * (1.0 - gone) * near;
			slope = hard * (law->stiff * gone * near + law->plateau * (1.0 - gone) * near / (law->full - at));
			/* no more air to give: on as it went there */
			push += slope * (e - at);
			slope /= 1.0 - lost;
		}
	}
	else
	{
		/* many springs: so many N by m2 for a strain */
		gdouble rate;

		push = law->many * lrg_soft_spring_get_force (law->spring, law->length * (1.0 - strain), &rate);
		slope = law->many * rate * law->length;
	}
	if (out_slope != NULL)
		*out_slope = slope;
	return push;
}

gdouble
_lrg_soft_stuffing_find (const SoftStuffing *law,
                         const SoftUse      *use,
                         gdouble             density,
                         gdouble             push)
{
	gdouble low = -1.0, high = 0.99;
	guint   i;

	if (push <= 0.0 && law->kind == LRG_SOFT_FILLING_FIBRES)
		return _lrg_soft_stuffing_loose (law, use, density);
	for (i = 0; i < 24; i++)
	{
		const gdouble at = 0.5 * (low + high);

		if (_lrg_soft_stuffing_ask (law, use, density, at, NULL) < push)
			low = at;
		else
			high = at;
	}
	return 0.5 * (low + high);
}

gdouble
_lrg_soft_stuffing_loose (const SoftStuffing *law,
                          const SoftUse      *use,
                          gdouble             density)
{
	const gdouble f = use->flat;
	gdouble       x;
	guint         i;

	if (law->kind == LRG_SOFT_FILLING_FOAM)
		return MIN (use->flat + use->worn, 0.9);
	if (law->kind == LRG_SOFT_FILLING_SPRINGS)
		return 1.0 - lrg_soft_spring_get_length (law->spring) / law->length;
	/* x (1 - f / (1 + x^2 / g^2)) = loose: x is small, so that this settles at once */
	for (i = 0, x = law->loose; i < 6; i++)
		x = law->loose / (1.0 - f / (1.0 + x * x / (LOOSE_GRIP * LOOSE_GRIP)));
	return 1.0 - density * law->loft * (1.0 - use->worn) / x;
}

void
_lrg_soft_stuffing_use (const SoftStuffing *law,
                        SoftUse            *use,
                        gdouble             strain,
                        const gdouble      *pace)
{
	const gdouble more = MAX (strain - use->last, 0.0);

	if (law->kind == LRG_SOFT_FILLING_SPRINGS)
		return;
	if (law->kind == LRG_SOFT_FILLING_FIBRES && pace[0] > 0.0)
		use->flat = MAX (use->flat, MIN (pace[0], 1.0) * law->lost * CLAMP (strain / DEEP, 0.0, 1.0));
	if (more > 0.0 && strain > 0.1 && pace[1] > 0.0)
	{
		const gdouble most = law->kind == LRG_SOFT_FILLING_FOAM ? FOAM_WORN : FIBRE_WORN;

		use->used += pace[1] * more / ONE_PRESS;
		use->worn = MIN (MAX (use->worn, use->lumped + most * lrg_det_pow (use->used / MANY, OFTEN)), 0.6);
	}
	use->last = strain;
}

void
_lrg_soft_stuffing_shake (const SoftStuffing *law,
                          SoftUse            *use,
                          gdouble             how_well)
{
	if (law->kind != LRG_SOFT_FILLING_FIBRES)
		return;
	/* a part of what was flat has become lumps: a tenth of them each time, a guess */
	use->lumped = MIN (use->lumped + 0.1 * law->lumps * use->flat * how_well, 0.5);
	use->worn = MIN (use->worn + 0.1 * law->lumps * use->flat * how_well, 0.6);
	use->flat *= 1.0 - how_well * (1.0 - law->lumps);
}

/* ==== numbers ==== */

static void
read_law (LrgSoftFilling *self)
{
	SoftStuffing  *law = &self->law;
	const gdouble  loft = lrg_stuff_ask (self->stuff, "loft");
	gdouble        wetness = 0.0;

	lrg_stuff_get_state (self->stuff, NULL, &wetness, NULL);
	self->wetness = isfinite (wetness) ? MAX (wetness, 0.0) : 0.0;
	law->loss = CLAMP (lrg_stuff_ask_or (self->stuff, "press-loss", 0.3), 0.0, 0.95);
	law->slow = CLAMP (lrg_stuff_ask_or (self->stuff, "slow-share", 0.0), 0.0, 0.95);
	law->time = MAX (lrg_stuff_ask_or (self->stuff, "slow-time", 1.5), 0.0) * self->pace[2];
	if (law->time <= 0.0)
		law->slow = 0.0;
	if (law->kind == LRG_SOFT_FILLING_SPRINGS)
	{
		law->loss = MIN (law->loss, 0.05);
		law->slow = 0.0;
		return;
	}
	if (isfinite (loft) && loft > 0.0)
	{
		law->kind = LRG_SOFT_FILLING_FIBRES;
		law->loft = loft;
		law->power = CLAMP (lrg_stuff_ask_or (self->stuff, "loft-power", 3.0), 1.0, 12.0);
		law->loose = lrg_det_pow (LOOSE_LOAD / TEST_LOAD, 1.0 / law->power);
		law->lost = CLAMP (lrg_stuff_ask_or (self->stuff, "loft-lost", 0.2), 0.0, 0.9);
		law->lumps = CLAMP (lrg_stuff_ask_or (self->stuff, "lumps", 0.0), 0.0, 1.0);
	}
	else
	{
		const gdouble porosity = CLAMP (lrg_stuff_ask_or (self->stuff, "porosity", 0.0), 0.0, 0.999);

		law->kind = LRG_SOFT_FILLING_FOAM;
		law->stiff = MAX (lrg_stuff_ask_or (self->stuff, "stiffness", 5e4), 1.0);
		law->plateau = CLAMP (lrg_stuff_ask_or (self->stuff, "yield-strength", 0.05 * law->stiff), 1e-3 * law->stiff, law->stiff);
		law->full = MAX (1.0 - 1.4 * (1.0 - porosity), 0.1);
	}
}

LrgSoftFilling *
lrg_soft_filling_new (const LrgStuff *stuff,
                      gdouble         mass)
{
	LrgSoftFilling *self;

	g_return_val_if_fail (stuff != NULL, NULL);
	if (!(mass > 0.0) || !isfinite (mass))
		return NULL;
	self = g_object_new (LRG_TYPE_SOFT_FILLING, NULL);
	self->stuff = lrg_stuff_copy (stuff);
	self->mass = mass;
	read_law (self);
	return self;
}

LrgSoftFilling *
lrg_soft_filling_new_springs (const LrgStuff *stuff,
                              gdouble         wire,
                              gdouble         width,
                              gdouble         turns,
                              gdouble         length,
                              guint           n)
{
	LrgSoftFilling *self;
	LrgSoftSpring  *spring;

	g_return_val_if_fail (stuff != NULL, NULL);
	spring = n > 0 && n <= 100000u ? lrg_soft_spring_new_coil (stuff, wire, width, turns, length) : NULL;
	if (spring == NULL)
		return NULL;
	/* its neighbours, or a pocket, keep it upright */
	lrg_soft_spring_set_guided (spring, TRUE);
	self = g_object_new (LRG_TYPE_SOFT_FILLING, NULL);
	self->stuff = lrg_stuff_copy (stuff);
	self->spring = spring;
	self->mass = n * lrg_soft_spring_get_mass (spring);
	self->law.kind = LRG_SOFT_FILLING_SPRINGS;
	self->law.spring = spring;
	self->law.length = length;
	self->law.n = n;
	self->law.wire = wire;
	self->law.width = width;
	self->law.turns = turns;
	read_law (self);
	return self;
}

const SoftStuffing *
_lrg_soft_filling_look (LrgSoftFilling *self)
{
	return &self->law;
}

SoftUse *
_lrg_soft_filling_use (LrgSoftFilling *self)
{
	return &self->use;
}

const gdouble *
_lrg_soft_filling_pace (LrgSoftFilling *self)
{
	return self->pace;
}

gdouble
_lrg_soft_filling_dry (LrgSoftFilling *self)
{
	return self->mass;
}

void
_lrg_soft_filling_set_dry (LrgSoftFilling *self,
                           gdouble         mass)
{
	self->mass = MAX (mass, 0.0);
}

LrgSoftSpring *
_lrg_soft_filling_make_spring (LrgSoftFilling *self)
{
	LrgSoftSpring *spring = lrg_soft_spring_new_coil (self->stuff, self->law.wire, self->law.width, self->law.turns, self->law.length);

	lrg_soft_spring_set_guided (spring, TRUE);
	return spring;
}

/* ==== asking ==== */

LrgSoftFillingKind
lrg_soft_filling_get_kind (LrgSoftFilling *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), LRG_SOFT_FILLING_FIBRES);
	return self->law.kind;
}

const LrgStuff *
lrg_soft_filling_get_stuff (LrgSoftFilling *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), NULL);
	return self->stuff;
}

gdouble
lrg_soft_filling_get_mass (LrgSoftFilling *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	return self->mass * (1.0 + (self->law.kind == LRG_SOFT_FILLING_SPRINGS ? 0.0 : self->wetness));
}

/* m3 that strains count from */
static gdouble
find_whole (LrgSoftFilling *self)
{
	if (self->law.kind == LRG_SOFT_FILLING_FIBRES)
		return self->mass * self->law.loft;
	if (self->law.kind == LRG_SOFT_FILLING_FOAM)
		return self->mass / MAX (lrg_stuff_ask_or (self->stuff, "density", 30.0), 1.0);
	/* side by side, each in a square of its width */
	return self->law.n * self->law.length * lrg_det_square (self->law.width + self->law.wire);
}

gdouble
lrg_soft_filling_get_room (LrgSoftFilling *self)
{
	gdouble whole;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	if (self->mass <= 0.0)
		return 0.0;
	whole = find_whole (self);
	return whole * (1.0 - _lrg_soft_stuffing_loose (&self->law, &self->use, self->mass / whole));
}

static gdouble
ask_at (LrgSoftFilling *self,
        gdouble         whole,
        gdouble         strain,
        gdouble        *out_slope)
{
	self->law.many = self->law.kind == LRG_SOFT_FILLING_SPRINGS ? self->law.n * self->law.length / whole : 0.0;
	return _lrg_soft_stuffing_ask (&self->law, &self->use, self->mass / whole, strain, out_slope);
}

gdouble
lrg_soft_filling_get_pressure (LrgSoftFilling *self,
                               gdouble         room,
                               gdouble        *out_firmness)
{
	gdouble whole;

	if (out_firmness != NULL)
		*out_firmness = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	if (self->mass <= 0.0 || !(room > 0.0))
		return 0.0;
	whole = find_whole (self);
	return ask_at (self, whole, 1.0 - room / whole, out_firmness);
}

gdouble
lrg_soft_filling_press (LrgSoftFilling *self,
                        gdouble         room,
                        gdouble         dt)
{
	gdouble whole, strain, eased;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	if (self->mass <= 0.0 || !(room > 0.0) || !(dt >= 0.0) || !isfinite (dt))
		return 0.0;
	whole = find_whole (self);
	strain = 1.0 - room / whole;
	if (self->law.kind == LRG_SOFT_FILLING_SPRINGS)
	{
		(void) lrg_soft_spring_step (self->spring, self->law.length * (1.0 - strain), dt);
		return ask_at (self, whole, strain, NULL);
	}
	/* let go, it has no push: then that much slower than under a load that stays (Zener) */
	if (self->law.time > 0.0)
		self->use.slow += (self->law.slow * MAX (strain, 0.0) - self->use.slow) * -lrg_det_expm1 (-dt / (self->law.time * (1.0 - self->law.slow)));
	self->use.way = CLAMP (self->use.way + (strain - self->use.last) / (SOFT_TURNS_IN * MAX (1.0 - strain, 0.005)), -1.0, 1.0);
	_lrg_soft_stuffing_use (&self->law, &self->use, strain, self->pace);
	/* what comes back late is lost by that already */
	eased = 1.0 - 0.5 * MAX (self->law.loss - self->law.slow, 0.0) * (1.0 - self->use.way);
	return MAX (eased * ask_at (self, whole, strain - self->use.slow, NULL), 0.0);
}

/* ==== changing ==== */

LrgSoftFilling *
lrg_soft_filling_take (LrgSoftFilling *self,
                       gdouble         mass)
{
	LrgSoftFilling *other;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), NULL);
	if (self->law.kind != LRG_SOFT_FILLING_FIBRES || !(mass > 0.0) || self->mass <= 0.0)
		return NULL;
	other = lrg_soft_filling_copy (self);
	other->mass = MIN (mass, self->mass);
	self->mass -= other->mass;
	return other;
}

gboolean
lrg_soft_filling_add (LrgSoftFilling *self,
                      LrgSoftFilling *other)
{
	gdouble all, share, wetness;
	guint   i;
	gdouble *mine, *its;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self) && LRG_IS_SOFT_FILLING (other), FALSE);
	if (self == other || self->law.kind != LRG_SOFT_FILLING_FIBRES || other->law.kind != LRG_SOFT_FILLING_FIBRES ||
	    fabs (lrg_stuff_ask_or (self->stuff, "fibre-density", 0.0) - lrg_stuff_ask_or (other->stuff, "fibre-density", 0.0)) > 1.0 ||
	    fabs (self->law.power - other->law.power) > 1e-6)
		return FALSE;
	all = self->mass + other->mass;
	if (all <= 0.0)
		return TRUE;
	share = other->mass / all;
	mine = (gdouble *) &self->use;
	its = (gdouble *) &other->use;
	for (i = 0; i < sizeof (SoftUse) / sizeof (gdouble); i++)
		mine[i] += share * (its[i] - mine[i]);
	wetness = self->wetness + share * (other->wetness - self->wetness);
	self->mass = all;
	other->mass = 0.0;
	if (wetness != self->wetness)
		lrg_soft_filling_set_state (self, NAN, wetness);
	return TRUE;
}

void
lrg_soft_filling_shake (LrgSoftFilling *self,
                        gdouble         how_well)
{
	g_return_if_fail (LRG_IS_SOFT_FILLING (self));
	_lrg_soft_stuffing_shake (&self->law, &self->use, CLAMP (how_well, 0.0, 1.0));
	self->use.last = 0.0;
}

gdouble
lrg_soft_filling_get_flat (LrgSoftFilling *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	return self->use.flat;
}

gdouble
lrg_soft_filling_get_worn (LrgSoftFilling *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	if (self->spring != NULL)
		return 1.0 - lrg_soft_spring_get_length (self->spring) / self->law.length;
	return self->use.worn;
}

void
lrg_soft_filling_set_pace (LrgSoftFilling *self,
                           gdouble         flattening,
                           gdouble         wearing,
                           gdouble         slowness)
{
	g_return_if_fail (LRG_IS_SOFT_FILLING (self));
	g_return_if_fail (flattening >= 0.0 && wearing >= 0.0 && slowness >= 0.0);
	self->pace[0] = flattening;
	self->pace[1] = wearing;
	self->pace[2] = slowness;
	read_law (self);
}

void
lrg_soft_filling_set_state (LrgSoftFilling *self,
                            gdouble         temperature,
                            gdouble         wetness)
{
	gdouble had[3];

	g_return_if_fail (LRG_IS_SOFT_FILLING (self));
	lrg_stuff_get_state (self->stuff, &had[0], &had[1], &had[2]);
	lrg_stuff_set_state (self->stuff, isfinite (temperature) ? temperature : had[0], isfinite (wetness) ? MAX (wetness, 0.0) : had[1], had[2]);
	read_law (self);
}

gdouble
lrg_soft_filling_get_warmth (LrgSoftFilling *self,
                             gdouble         thickness)
{
	gdouble conducts;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), 0.0);
	/* between springs the air turns round by itself: some 0.18 K m2/W whatever its height
	 * (EN ISO 6946, table 8, unventilated: known) */
	if (self->law.kind == LRG_SOFT_FILLING_SPRINGS)
		return thickness > 0.025 ? 0.18 : 0.18 * MAX (thickness, 0.0) / 0.025;
	conducts = lrg_stuff_ask_or (self->stuff, "conductivity", 0.04);
	return conducts > 0.0 ? MAX (thickness, 0.0) / conducts : 0.0;
}

LrgSoftFilling *
lrg_soft_filling_copy (LrgSoftFilling *self)
{
	LrgSoftFilling *other;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), NULL);
	other = g_object_new (LRG_TYPE_SOFT_FILLING, NULL);
	other->stuff = lrg_stuff_copy (self->stuff);
	other->mass = self->mass;
	other->wetness = self->wetness;
	other->law = self->law;
	other->use = self->use;
	memcpy (other->pace, self->pace, sizeof self->pace);
	if (self->spring != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		other->spring = other->law.spring = _lrg_soft_filling_make_spring (self);
		lrg_soft_spring_save_state (self->spring, buffer);
		lrg_state_buffer_rewind (buffer);
		(void) lrg_soft_spring_load_state (other->spring, buffer, NULL);
	}
	return other;
}

/* ==== saving ==== */

void
lrg_soft_filling_save_state (LrgSoftFilling *self,
                             LrgStateBuffer *buffer)
{
	gdouble temperature = 293.15;

	g_return_if_fail (LRG_IS_SOFT_FILLING (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_stuff_get_state (self->stuff, &temperature, NULL, NULL);
	lrg_state_buffer_write_uint32 (buffer, STATE_MARK);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->law.kind);
	_lrg_soft_write (buffer, &self->mass, 1);
	_lrg_soft_write (buffer, &self->wetness, 1);
	_lrg_soft_write (buffer, &temperature, 1);
	_lrg_soft_write (buffer, (const gdouble *) &self->use, sizeof (SoftUse) / sizeof (gdouble));
	if (self->spring != NULL)
		lrg_soft_spring_save_state (self->spring, buffer);
}

gboolean
_lrg_soft_use_is_good (const SoftUse *use)
{
	return use->flat >= 0.0 && use->flat <= 0.95 && use->worn >= 0.0 && use->worn <= 0.95 && use->lumped >= 0.0 && use->lumped <= 0.95 && use->used >= 0.0 &&
	       fabs (use->way) <= 1.0 && fabs (use->last) <= 10.0 && fabs (use->slow) <= 1.0;
}

gboolean
lrg_soft_filling_load_state (LrgSoftFilling  *self,
                             LrgStateBuffer  *buffer,
                             GError         **error)
{
	gdouble all[3];
	SoftUse use;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (self), FALSE);
	g_return_val_if_fail (LRG_IS_STATE_BUFFER (buffer), FALSE);
	if (lrg_state_buffer_get_remaining (buffer) < 5u + sizeof all + sizeof use || lrg_state_buffer_read_uint32 (buffer) != STATE_MARK ||
	    lrg_state_buffer_read_uint8 (buffer) != (guint8) self->law.kind || !_lrg_soft_read (buffer, all, 3) ||
	    !_lrg_soft_read (buffer, (gdouble *) &use, sizeof use / sizeof (gdouble)) || all[0] < 0.0 || all[1] < 0.0 || all[2] < 0.0 || !_lrg_soft_use_is_good (&use) ||
	    (self->spring != NULL && !lrg_soft_spring_load_state (self->spring, buffer, NULL)))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "that is no state of such a filling");
		return FALSE;
	}
	self->mass = all[0];
	self->use = use;
	lrg_soft_filling_set_state (self, all[2], all[1]);
	return TRUE;
}

/* ==== the object ==== */

static void
lrg_soft_filling_finalize (GObject *object)
{
	LrgSoftFilling *self = LRG_SOFT_FILLING (object);

	g_clear_pointer (&self->stuff, lrg_stuff_free);
	g_clear_object (&self->spring);
	G_OBJECT_CLASS (lrg_soft_filling_parent_class)->finalize (object);
}

static void
lrg_soft_filling_class_init (LrgSoftFillingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_filling_finalize;
}

static void
lrg_soft_filling_init (LrgSoftFilling *self)
{
	self->pace[0] = self->pace[1] = self->pace[2] = 1.0;
	self->use.way = 1.0;
}
