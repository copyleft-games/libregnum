/* lrg-soft-thing.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What rods and soft bodies share: material, detail, saving.
 */

#include "config.h"

#include <gio/gio.h>

#include "lrg-soft-private.h"

#define STATE_MARK (0x31544653u)      /* "SFT1" */

typedef SoftThing LrgSoftThingPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (LrgSoftThing, lrg_soft_thing, G_TYPE_OBJECT)

SoftThing *
_lrg_soft_thing_look (LrgSoftThing *self)
{
	return lrg_soft_thing_get_instance_private (self);
}

static void
lrg_soft_thing_finalize (GObject *object)
{
	g_clear_pointer (&_lrg_soft_thing_look (LRG_SOFT_THING (object))->stuff, lrg_stuff_free);
	g_clear_pointer (&_lrg_soft_thing_look (LRG_SOFT_THING (object))->heat, _lrg_soft_heat_free);
	G_OBJECT_CLASS (lrg_soft_thing_parent_class)->finalize (object);
}

static void
lrg_soft_thing_class_init (LrgSoftThingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_thing_finalize;
}

static void
lrg_soft_thing_init (LrgSoftThing *self)
{
	SoftThing *it = _lrg_soft_thing_look (self);

	it->detail = 1.0;
	it->others = TRUE;
}

/* ==== numbers ==== */

void
_lrg_soft_read_matrix (const gfloat *matrix,
                       gdouble      *out_place,
                       gdouble      *out_turn)
{
	const gdouble trace = (gdouble) matrix[0] + matrix[5] + matrix[10];
	guint         k;

	for (k = 0; k < 3; k++)
		out_place[k] = matrix[12 + k];
	if (trace > 0.0)
	{
		out_turn[3] = 0.5 * sqrt (1.0 + trace);
		for (k = 0; k < 3; k++)
			out_turn[k] = 0.25 * ((gdouble) matrix[4 * ((k + 1u) % 3u) + (k + 2u) % 3u] - matrix[4 * ((k + 2u) % 3u) + (k + 1u) % 3u]) / out_turn[3];
	}
	else
	{
		const guint   i = matrix[0] > matrix[5] ? (matrix[0] > matrix[10] ? 0u : 2u) : (matrix[5] > matrix[10] ? 1u : 2u);
		const guint   j = (i + 1u) % 3u, l = (i + 2u) % 3u;
		const gdouble root = sqrt (MAX (1.0 + (gdouble) matrix[5 * i] - matrix[5 * j] - matrix[5 * l], 1e-12));

		out_turn[i] = 0.5 * root;
		out_turn[j] = 0.5 * ((gdouble) matrix[4 * i + j] + matrix[4 * j + i]) / root;
		out_turn[l] = 0.5 * ((gdouble) matrix[4 * i + l] + matrix[4 * l + i]) / root;
		out_turn[3] = 0.5 * ((gdouble) matrix[4 * j + l] - matrix[4 * l + j]) / root;
	}
	soft_quat_normalize (out_turn);
}

void
_lrg_soft_read_numbers (const LrgStuff *stuff,
                        SoftNumbers    *out)
{
	gdouble wetness = 0.0;
	gdouble yields;

	lrg_stuff_get_state (stuff, NULL, &wetness, NULL);
	/* a material that says nothing is rubber: 1000 kg/m3 and 3 MPa */
	out->density = MAX (lrg_stuff_ask_or (stuff, "density", 1000.0), 1.0);
	out->stiffness = MAX (lrg_stuff_ask_or (stuff, "stiffness", 3e6), 1.0);
	out->poisson = CLAMP (lrg_stuff_ask_or (stuff, "poisson-ratio", 0.3), -0.5, 0.4999);
	out->shear = MAX (lrg_stuff_ask_or (stuff, "shear-stiffness", out->stiffness / (2.0 * (1.0 + out->poisson))), 0.1);
	out->damping = CLAMP (lrg_stuff_ask_or (stuff, "damping", 0.05), 0.0, 3.0);
	out->breaks = lrg_stuff_ask_or (stuff, "tensile-strength", G_MAXDOUBLE);
	yields = lrg_stuff_ask_or (stuff, "yield-strength", G_MAXDOUBLE);
	out->yields = yields > 0.0 ? yields : G_MAXDOUBLE;
	out->strain = MAX (lrg_stuff_ask_or (stuff, "strain-at-break", G_MAXDOUBLE), 0.0);
	out->porosity = CLAMP (lrg_stuff_ask_or (stuff, "porosity", 0.0), 0.0, 0.999);
	out->tough = lrg_stuff_ask_or (stuff, "toughness", G_MAXDOUBLE);
	out->tear_rate = MAX (lrg_stuff_ask_or (stuff, "tear-rate", 0.0), 0.0);
	out->wetness = isfinite (wetness) ? MAX (wetness, 0.0) : 0.0;
}

void
_lrg_soft_write (LrgStateBuffer *buffer,
                 const gdouble  *numbers,
                 gsize           n)
{
	gsize i;

	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, numbers[i]);
}

gboolean
_lrg_soft_read (LrgStateBuffer *buffer,
                gdouble        *out_numbers,
                gsize           n)
{
	gsize i;

	if (lrg_state_buffer_get_remaining (buffer) / sizeof (gdouble) < n)
		return FALSE;
	for (i = 0; i < n; i++)
	{
		out_numbers[i] = lrg_state_buffer_read_double (buffer);
		if (!isfinite (out_numbers[i]))
			return FALSE;
	}
	return TRUE;
}

/* ==== for the outside ==== */

const gfloat *
lrg_soft_thing_get_points (LrgSoftThing *self,
                           guint        *out_n_floats)
{
	guint         n = 0;
	const gfloat *points;

	g_return_val_if_fail (LRG_IS_SOFT_THING (self), NULL);
	points = _lrg_soft_thing_look (self)->kind->get_points (self, &n);
	if (out_n_floats != NULL)
		*out_n_floats = n;
	return n > 0 ? points : NULL;
}

const gfloat *
lrg_soft_thing_get_velocities (LrgSoftThing *self,
                               guint        *out_n_floats)
{
	guint         n = 0;
	const gfloat *points;

	g_return_val_if_fail (LRG_IS_SOFT_THING (self), NULL);
	points = _lrg_soft_thing_look (self)->kind->get_velocities (self, &n);
	if (out_n_floats != NULL)
		*out_n_floats = n;
	return n > 0 ? points : NULL;
}

gboolean
lrg_soft_thing_get_bounds (LrgSoftThing *self,
                           gfloat       *out_low,
                           gfloat       *out_high)
{
	const gfloat *points;
	guint         n = 0;
	guint         i, k;

	g_return_val_if_fail (LRG_IS_SOFT_THING (self), FALSE);
	g_return_val_if_fail (out_low != NULL && out_high != NULL, FALSE);
	points = lrg_soft_thing_get_points (self, &n);
	for (k = 0; k < 3; k++)
	{
		out_low[k] = n > 0 ? G_MAXFLOAT : 0.0f;
		out_high[k] = n > 0 ? -G_MAXFLOAT : 0.0f;
	}
	for (i = 0; i < n; i++)
	{
		out_low[i % 3u] = MIN (out_low[i % 3u], points[i]);
		out_high[i % 3u] = MAX (out_high[i % 3u], points[i]);
	}
	return n > 0;
}

gdouble
lrg_soft_thing_get_mass (LrgSoftThing *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), 0.0);
	return _lrg_soft_thing_look (self)->kind->get_mass (self);
}

void
lrg_soft_thing_get_energy (LrgSoftThing *self,
                           gdouble      *out_moving,
                           gdouble      *out_strained)
{
	gdouble moving = 0.0;
	gdouble strained = 0.0;

	g_return_if_fail (LRG_IS_SOFT_THING (self));
	_lrg_soft_thing_look (self)->kind->get_energy (self, &moving, &strained);
	if (out_moving != NULL)
		*out_moving = moving;
	if (out_strained != NULL)
		*out_strained = strained;
}

gboolean
lrg_soft_thing_push (LrgSoftThing *self,
                     guint         point,
                     const gfloat *impulse)
{
	gdouble by[3];
	guint   k;

	g_return_val_if_fail (LRG_IS_SOFT_THING (self), FALSE);
	g_return_val_if_fail (impulse != NULL, FALSE);
	for (k = 0; k < 3; k++)
	{
		by[k] = impulse[k];
		if (!isfinite (by[k]))
			return FALSE;
	}
	return _lrg_soft_thing_look (self)->kind->push (self, point, by);
}

const LrgStuff *
lrg_soft_thing_get_stuff (LrgSoftThing *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), NULL);
	return _lrg_soft_thing_look (self)->stuff;
}

void
lrg_soft_thing_set_state (LrgSoftThing *self,
                          gdouble       temperature,
                          gdouble       wetness)
{
	SoftThing *it;
	gdouble    was[2] = { NAN, NAN };

	g_return_if_fail (LRG_IS_SOFT_THING (self));
	it = _lrg_soft_thing_look (self);
	lrg_stuff_get_state (it->stuff, &was[0], &was[1], NULL);
	/* asked again and again with the same: nothing to do */
	if ((was[0] == temperature || (isnan (was[0]) && isnan (temperature))) && (was[1] == wetness || (isnan (was[1]) && isnan (wetness))))
		return;
	lrg_stuff_set_state (it->stuff, temperature, wetness, NAN);
	it->states++;
	it->kind->renew (self);
	it->kind->wake (self);
}

void
lrg_soft_thing_set_detail (LrgSoftThing *self,
                           gdouble       detail)
{
	g_return_if_fail (LRG_IS_SOFT_THING (self));
	_lrg_soft_thing_look (self)->detail = isfinite (detail) ? CLAMP (detail, 0.0, 1.0) : 1.0;
}

gdouble
lrg_soft_thing_get_detail (LrgSoftThing *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), 0.0);
	return _lrg_soft_thing_look (self)->detail;
}

void
lrg_soft_thing_set_touches (LrgSoftThing *self,
                            gboolean      others,
                            gboolean      itself)
{
	SoftThing *it;

	g_return_if_fail (LRG_IS_SOFT_THING (self));
	it = _lrg_soft_thing_look (self);
	it->others = others;
	it->itself = itself;
}

gboolean
lrg_soft_thing_is_asleep (LrgSoftThing *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), FALSE);
	return _lrg_soft_thing_look (self)->kind->is_asleep (self);
}

void
lrg_soft_thing_wake (LrgSoftThing *self)
{
	g_return_if_fail (LRG_IS_SOFT_THING (self));
	_lrg_soft_thing_look (self)->kind->wake (self);
}

void
lrg_soft_thing_save_state (LrgSoftThing   *self,
                           LrgStateBuffer *buffer)
{
	g_return_if_fail (LRG_IS_SOFT_THING (self));
	g_return_if_fail (LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, STATE_MARK);
	_lrg_soft_thing_look (self)->kind->save (self, buffer);
}

gboolean
lrg_soft_thing_load_state (LrgSoftThing    *self,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), FALSE);
	g_return_val_if_fail (LRG_IS_STATE_BUFFER (buffer), FALSE);
	if (lrg_state_buffer_get_remaining (buffer) < 4u || lrg_state_buffer_read_uint32 (buffer) != STATE_MARK ||
	    !_lrg_soft_thing_look (self)->kind->load (self, buffer))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "that is no state of this soft thing");
		return FALSE;
	}
	return TRUE;
}
