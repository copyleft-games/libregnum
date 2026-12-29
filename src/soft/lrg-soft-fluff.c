/* lrg-soft-fluff.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftFluff: points that go with the wind.
 */

#include "config.h"

#include <gio/gio.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-fluff.h"
#include "lrg-soft-private.h"

#define STATE_MARK (0x31464c46u)      /* "FLF1" */
#define MOST       (4000u)
#define FLUTTERS   (0.35)             /* of its fall, to all sides: a guess */
#define LIES_FIRM  (2.0)              /* times its fall: a wind that takes up what lies: a guess */

typedef struct
{
	gfloat x[3], v[3];
	gfloat mass;             /* kg */
	gfloat phase;            /* where in its flutter it is, and which way it is turned */
	gfloat lies;             /* 1: on something */
} Piece;

struct _LrgSoftFluff
{
	GObject  parent_instance;

	gdouble  piece, fall;
	gdouble  waits;          /* kg that are no piece yet */
	GArray  *pieces;
	GArray  *points;         /* gfloat */
	guint32  dice;
	guint    tick;
};

G_DEFINE_FINAL_TYPE (LrgSoftFluff, lrg_soft_fluff, G_TYPE_OBJECT)

/* -1 to 1, the same for the same run */
static gfloat
roll (LrgSoftFluff *self)
{
	self->dice = self->dice * 1664525u + 1013904223u;
	return (gfloat) (self->dice >> 8) / 8388608.0f - 1.0f;
}

LrgSoftFluff *
lrg_soft_fluff_new (gdouble piece,
                    gdouble fall)
{
	LrgSoftFluff *self = g_object_new (LRG_TYPE_SOFT_FLUFF, NULL);

	self->piece = piece > 0.0 && isfinite (piece) ? piece : 5e-5;
	self->fall = fall > 0.0 && isfinite (fall) ? fall : 0.3;
	return self;
}

/* too many: two that lie beside each other in the list are as good as one */
static void
thin_out (LrgSoftFluff *self)
{
	guint i, n = 0;

	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *p = &g_array_index (self->pieces, Piece, i);
		Piece       *last = n > 0 ? &g_array_index (self->pieces, Piece, n - 1u) : NULL;

		if (last != NULL && last->lies > 0.0f && p->lies > 0.0f && last->mass < 3.0 * self->piece)
			last->mass += p->mass;
		else
		{
			const Piece keep = *p;

			g_array_index (self->pieces, Piece, n++) = keep;
		}
	}
	/* all in the air: they stand for more */
	if (n > MOST)
	{
		for (i = 0; 2u * i < n; i++)
		{
			Piece keep = g_array_index (self->pieces, Piece, 2u * i);

			if (2u * i + 1u < n)
				keep.mass += g_array_index (self->pieces, Piece, 2u * i + 1u).mass;
			g_array_index (self->pieces, Piece, i) = keep;
		}
		n = i;
		self->piece *= 2.0;
	}
	g_array_set_size (self->pieces, n);
}

void
lrg_soft_fluff_add (LrgSoftFluff *self,
                    gdouble       mass,
                    const gfloat *place,
                    const gfloat *velocity,
                    gdouble       spread)
{
	g_return_if_fail (LRG_IS_SOFT_FLUFF (self) && place != NULL);
	if (!(mass > 0.0) || !isfinite (mass))
		return;
	self->waits += mass;
	while (self->waits >= self->piece)
	{
		Piece p = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, (gfloat) self->piece, 0.0f, 0.0f };
		guint k;

		for (k = 0; k < 3; k++)
		{
			p.x[k] = place[k] + (gfloat) spread * roll (self);
			p.v[k] = (velocity != NULL ? velocity[k] * (1.0f + 0.4f * roll (self)) : 0.0f) + 0.2f * roll (self);
		}
		p.phase = 100.0f * roll (self);
		self->waits -= p.mass;
		g_array_append_val (self->pieces, p);
		if (self->pieces->len > MOST)
			thin_out (self);
	}
	self->waits = MAX (self->waits, 0.0);
}

void
lrg_soft_fluff_step (LrgSoftFluff     *self,
                     gdouble           dt,
                     LrgSoftAirFunc    air,
                     gpointer          user_data,
                     LrgDynamicsWorld *physics)
{
	const guint         n = self != NULL && self->pieces != NULL ? self->pieces->len : 0;
	g_autofree gfloat  *places = NULL, *wind = NULL;
	gboolean            all;
	gfloat              by;
	guint               i, k;

	g_return_if_fail (LRG_IS_SOFT_FLUFF (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));
	if (n == 0)
		return;
	/* what lies is asked four times a second */
	all = self->tick++ % 16u == 0;
	places = g_new (gfloat, 3 * n);
	wind = g_new0 (gfloat, 3 * n);
	if (air != NULL)
	{
		guint m = 0;

		for (i = 0; i < n; i++)
			if (all || g_array_index (self->pieces, Piece, i).lies <= 0.0f)
				memcpy (places + 3 * m++, g_array_index (self->pieces, Piece, i).x, 3 * sizeof (gfloat));
		if (m > 0)
			air (places, wind, 3 * m, user_data);
		/* back to where they belong, from behind */
		for (i = n; i-- > 0;)
			if (all || g_array_index (self->pieces, Piece, i).lies <= 0.0f)
				memmove (wind + 3 * i, wind + 3 * --m, 3 * sizeof (gfloat));
	}
	/* it takes on the speed of the air within the way it falls in g / fall */
	by = (gfloat) -lrg_det_expm1 (-dt * 9.81 / self->fall);
	for (i = 0; i < n; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, i);
		gfloat to[3], way[3];

		if (p->lies > 0.0f)
		{
			if (!all || sqrtf (wind[3 * i] * wind[3 * i] + wind[3 * i + 1] * wind[3 * i + 1] + wind[3 * i + 2] * wind[3 * i + 2]) < LIES_FIRM * self->fall)
				continue;
			p->lies = 0.0f;
			p->x[1] += 0.01f;
			p->v[1] = (gfloat) self->fall;
			/* what lets it go is a gust upwards */
			p->phase += (gfloat) fmod (0.5 * G_PI - (0.7 * p->phase + 1.0), 2.0 * G_PI) / 0.7f;
		}
		p->phase += (gfloat) (dt * 5.0);
		to[0] = wind[3 * i] + (gfloat) (FLUTTERS * self->fall) * (gfloat) lrg_det_sin (p->phase);
		/* and what is uneven in the wind, a quarter of it, lifts and drops it */
		to[1] = wind[3 * i + 1] - (gfloat) self->fall * (1.0f + 0.4f * (gfloat) lrg_det_sin (2.0f * p->phase)) +
		        0.25f * sqrtf (wind[3 * i] * wind[3 * i] + wind[3 * i + 2] * wind[3 * i + 2]) * (gfloat) lrg_det_sin (0.7f * p->phase + 1.0f);
		to[2] = wind[3 * i + 2] + (gfloat) (FLUTTERS * self->fall) * (gfloat) lrg_det_cos (1.3f * p->phase);
		for (k = 0; k < 3; k++)
		{
			p->v[k] += (to[k] - p->v[k]) * by;
			way[k] = p->v[k] * (gfloat) dt;
		}
		if (physics != NULL && way[0] * way[0] + way[1] * way[1] + way[2] * way[2] > 0.0f)
		{
			LrgRayHit hit;

			if (lrg_dynamics_world_raycast (physics, p->x, way, 1.0f, G_MAXUINT32, LRG_DYNAMICS_WORLD_BODY, &hit))
			{
				for (k = 0; k < 3; k++)
					p->x[k] = hit.point[k] + 0.003f * hit.normal[k];
				/* on a floor it stays, down a wall it slides */
				if (hit.normal[1] > 0.5f)
				{
					p->lies = 1.0f;
					memset (p->v, 0, sizeof p->v);
				}
				continue;
			}
		}
		for (k = 0; k < 3; k++)
			p->x[k] += way[k];
	}
}

gdouble
lrg_soft_fluff_get_mass (LrgSoftFluff *self,
                         gdouble      *out_flying)
{
	gdouble all, flying = 0.0;
	guint   i;

	if (out_flying != NULL)
		*out_flying = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_FLUFF (self), 0.0);
	all = self->waits;
	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *p = &g_array_index (self->pieces, Piece, i);

		all += p->mass;
		flying += p->lies > 0.0f ? 0.0 : p->mass;
	}
	if (out_flying != NULL)
		*out_flying = flying;
	return all;
}

gdouble
lrg_soft_fluff_gather (LrgSoftFluff *self,
                       const gfloat *place,
                       gdouble       reach)
{
	gdouble all = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_SOFT_FLUFF (self) && place != NULL, 0.0);
	for (i = self->pieces->len; i-- > 0;)
	{
		const Piece  *p = &g_array_index (self->pieces, Piece, i);
		const gdouble off[3] = { (gdouble) p->x[0] - place[0], (gdouble) p->x[1] - place[1], (gdouble) p->x[2] - place[2] };

		if (soft_length (off) > reach)
			continue;
		all += p->mass;
		g_array_remove_index_fast (self->pieces, i);
	}
	/* the last crumbs are with the last pieces */
	if (self->pieces->len == 0)
	{
		all += self->waits;
		self->waits = 0.0;
	}
	return all;
}

const gfloat *
lrg_soft_fluff_get_points (LrgSoftFluff *self,
                           guint        *out_n_floats)
{
	guint i;

	if (out_n_floats != NULL)
		*out_n_floats = 0;
	g_return_val_if_fail (LRG_IS_SOFT_FLUFF (self), NULL);
	g_array_set_size (self->points, 0);
	for (i = 0; i < self->pieces->len; i++)
		g_array_append_vals (self->points, g_array_index (self->pieces, Piece, i).x, 3);
	if (out_n_floats != NULL)
		*out_n_floats = self->points->len;
	return self->points->len > 0 ? (const gfloat *) (gpointer) self->points->data : NULL;
}

gboolean
lrg_soft_fluff_get_turn (LrgSoftFluff *self,
                         guint         index,
                         gfloat       *out_turn)
{
	const Piece *p;
	gdouble      turn[3], q[4];
	guint        k;

	g_return_val_if_fail (LRG_IS_SOFT_FLUFF (self) && out_turn != NULL, FALSE);
	out_turn[0] = out_turn[1] = out_turn[2] = 0.0f;
	out_turn[3] = 1.0f;
	if (index >= self->pieces->len)
		return FALSE;
	p = &g_array_index (self->pieces, Piece, index);
	/* flat when it lies, else it rocks as it sways */
	turn[0] = p->lies > 0.0f ? 0.1 * lrg_det_sin (p->phase) : 0.8 * lrg_det_cos (p->phase);
	turn[1] = p->phase;
	turn[2] = p->lies > 0.0f ? 0.1 * lrg_det_cos (p->phase) : 0.8 * lrg_det_sin (1.3 * p->phase);
	soft_quat_exp (turn, q);
	for (k = 0; k < 4; k++)
		out_turn[k] = (gfloat) q[k];
	return TRUE;
}

void
lrg_soft_fluff_save_state (LrgSoftFluff   *self,
                           LrgStateBuffer *buffer)
{
	guint i, k;

	g_return_if_fail (LRG_IS_SOFT_FLUFF (self) && LRG_IS_STATE_BUFFER (buffer));
	lrg_state_buffer_write_uint32 (buffer, STATE_MARK);
	lrg_state_buffer_write_uint32 (buffer, self->pieces->len);
	lrg_state_buffer_write_uint32 (buffer, self->dice);
	_lrg_soft_write (buffer, &self->piece, 1);
	_lrg_soft_write (buffer, &self->waits, 1);
	for (i = 0; i < self->pieces->len; i++)
		for (k = 0; k < sizeof (Piece) / sizeof (gfloat); k++)
			lrg_state_buffer_write_float (buffer, ((const gfloat *) &g_array_index (self->pieces, Piece, i))[k]);
}

gboolean
lrg_soft_fluff_load_state (LrgSoftFluff    *self,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	g_autoptr(GArray) pieces = NULL;
	gdouble           all[2];
	guint             n = 0, i, k;
	guint32           dice = 0;

	g_return_val_if_fail (LRG_IS_SOFT_FLUFF (self), FALSE);
	g_return_val_if_fail (LRG_IS_STATE_BUFFER (buffer), FALSE);
	pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	if (lrg_state_buffer_get_remaining (buffer) < 12u || lrg_state_buffer_read_uint32 (buffer) != STATE_MARK)
		goto bad;
	n = lrg_state_buffer_read_uint32 (buffer);
	dice = lrg_state_buffer_read_uint32 (buffer);
	if (n > MOST || !_lrg_soft_read (buffer, all, 2) || !(all[0] > 0.0) || !(all[1] >= 0.0) || lrg_state_buffer_get_remaining (buffer) < n * sizeof (Piece))
		goto bad;
	for (i = 0; i < n; i++)
	{
		gfloat own[sizeof (Piece) / sizeof (gfloat)];
		Piece  p;

		for (k = 0; k < G_N_ELEMENTS (own); k++)
		{
			own[k] = lrg_state_buffer_read_float (buffer);
			if (!isfinite (own[k]))
				goto bad;
		}
		memcpy (&p, own, sizeof p);
		if (p.mass < 0.0f)
			goto bad;
		g_array_append_val (pieces, p);
	}
	self->dice = dice;
	self->piece = all[0];
	self->waits = all[1];
	g_array_unref (self->pieces);
	self->pieces = g_steal_pointer (&pieces);
	return TRUE;
bad:
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "that is no state of fluff");
	return FALSE;
}

static void
lrg_soft_fluff_finalize (GObject *object)
{
	LrgSoftFluff *self = LRG_SOFT_FLUFF (object);

	g_array_unref (self->pieces);
	g_array_unref (self->points);
	G_OBJECT_CLASS (lrg_soft_fluff_parent_class)->finalize (object);
}

static void
lrg_soft_fluff_class_init (LrgSoftFluffClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_fluff_finalize;
}

static void
lrg_soft_fluff_init (LrgSoftFluff *self)
{
	self->pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	self->points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->dice = 12345u;
}
