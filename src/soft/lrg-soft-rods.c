/* lrg-soft-rods.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftRods: making, holding, cutting and joining strands.  How they move is in
 * lrg-soft-chain.c.
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-private.h"

#define MOST_NODES  (4096u)
#define MOST_FRAMES (4096u)


G_DEFINE_FINAL_TYPE (LrgSoftRods, lrg_soft_rods, LRG_TYPE_SOFT_THING)

enum
{
	SIGNAL_SNAPPED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_soft_end_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SOFT_END_START, "LRG_SOFT_END_START", "start" },
			{ LRG_SOFT_END_FAR, "LRG_SOFT_END_FAR", "far" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSoftEnd", values));
	}
	return type;
}

GType
lrg_soft_hold_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SOFT_HOLD_FREE, "LRG_SOFT_HOLD_FREE", "free" },
			{ LRG_SOFT_HOLD_PINNED, "LRG_SOFT_HOLD_PINNED", "pinned" },
			{ LRG_SOFT_HOLD_CLAMPED, "LRG_SOFT_HOLD_CLAMPED", "clamped" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSoftHold", values));
	}
	return type;
}

/* ==== the arrays ==== */

/* all that a node has and that has to be kept */
#define N_KEPT (21u)

static void
list_kept (LrgSoftRods *self,
           gdouble    **out[N_KEPT],
           guint       *out_width)
{
	gdouble   **all[N_KEPT] = { &self->x, &self->q, &self->v, &self->w, &self->x1, &self->q1, &self->v1, &self->w1, &self->radius, &self->extra, &self->force,
		                        &self->length, &self->made, &self->set, &self->strain, &self->strain1, &self->mass, &self->turns, &self->stiff, &self->air, &self->drags };
	const guint width[N_KEPT] = { 3, 4, 3, 3, 3, 4, 3, 3, 1, 1, 3, 1, 6, 6, 6, 6, 1, 3, 6, 3, 2 };

	memcpy (out, all, sizeof all);
	memcpy (out_width, width, sizeof width);
}

static void
make_room (LrgSoftRods *self,
           guint        n)
{
	gdouble **kept[N_KEPT];
	guint     width[N_KEPT];
	guint     room;
	guint     i;

	if (n <= self->room)
		return;
	room = MAX (n, 2u * self->room);
	list_kept (self, kept, width);
	for (i = 0; i < N_KEPT; i++)
	{
		*kept[i] = g_renew (gdouble, *kept[i], (gsize) width[i] * room);
		memset (*kept[i] + (gsize) width[i] * self->room, 0, (gsize) width[i] * (room - self->room) * sizeof (gdouble));
	}
	/* those of a step alone */
	g_free (self->xs);
	g_free (self->qs);
	g_free (self->vh);
	g_free (self->wh);
	g_free (self->stress);
	g_free (self->d);
	g_free (self->e);
	g_free (self->f);
	g_free (self->l);
	g_free (self->g);
	g_free (self->move);
	g_free (self->still);
	self->xs = g_new0 (gdouble, 3 * (gsize) room);
	self->qs = g_new0 (gdouble, 4 * (gsize) room);
	self->vh = g_new0 (gdouble, 3 * (gsize) room);
	self->wh = g_new0 (gdouble, 3 * (gsize) room);
	self->stress = g_new0 (gdouble, 6 * (gsize) room);
	self->d = g_new0 (gdouble, 36 * (gsize) room);
	self->e = g_new0 (gdouble, 36 * (gsize) room);
	self->f = g_new0 (gdouble, 36 * (gsize) room);
	self->l = g_new0 (gdouble, 36 * (gsize) room);
	self->g = g_new0 (gdouble, 6 * (gsize) room);
	self->move = g_new0 (gdouble, 6 * (gsize) room);
	self->still = g_new0 (gdouble, 3 * (gsize) room);
	g_free (self->out_x);
	g_free (self->out_v);
	g_free (self->out_q);
	g_free (self->out_r);
	self->out_x = g_new0 (gfloat, 3 * (gsize) room);
	self->out_v = g_new0 (gfloat, 3 * (gsize) room);
	self->out_q = g_new0 (gfloat, 4 * (gsize) room);
	self->out_r = g_new0 (gfloat, room);
	self->room = room;
}

/* @n nodes from one place to another, which may overlap */
static void
move_nodes (LrgSoftRods *self,
            guint        from,
            guint        to,
            guint        n)
{
	gdouble **kept[N_KEPT];
	guint     width[N_KEPT];
	guint     i;

	if (from == to || n == 0)
		return;
	list_kept (self, kept, width);
	for (i = 0; i < N_KEPT; i++)
		memmove (*kept[i] + (gsize) width[i] * to, *kept[i] + (gsize) width[i] * from, (gsize) width[i] * n * sizeof (gdouble));
}

static gint
compare_places (gconstpointer a,
                gconstpointer b,
                gpointer      user_data)
{
	const GArray *strands = user_data;
	const guint   x = g_array_index (strands, SoftStrand, *(const guint *) a).first;
	const guint   y = g_array_index (strands, SoftStrand, *(const guint *) b).first;

	return x < y ? -1 : x > y;
}

/* no holes: strands move up */
static void
close_ranks (LrgSoftRods *self)
{
	g_autoptr(GArray) order = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             at = 0;
	guint             i;

	for (i = 0; i < self->strands->len; i++)
		if (g_array_index (self->strands, SoftStrand, i).n > 0)
			g_array_append_val (order, i);
	g_array_sort_with_data (order, compare_places, self->strands);
	for (i = 0; i < order->len; i++)
	{
		SoftStrand *strand = &g_array_index (self->strands, SoftStrand, g_array_index (order, guint, i));

		move_nodes (self, strand->first, at, strand->n);
		strand->first = at;
		strand->quiet = 0;             /* for what it is measured by does not come along */
		at += strand->n;
	}
	self->n = at;
	self->layout++;
	_lrg_soft_rods_refresh (self);
}

static SoftStrand *
find_strand (LrgSoftRods *self,
             guint        strand)
{
	SoftStrand *s;

	if (strand >= self->strands->len)
		return NULL;
	s = &g_array_index (self->strands, SoftStrand, strand);
	return s->n > 0 ? s : NULL;
}

static void
wake_strand (SoftStrand *strand)
{
	strand->asleep = FALSE;
	strand->quiet = 0;
}

/* ==== shapes ==== */

/* the shortest turn from @a to @b, both of length 1 */
static void
turn_to (const gdouble *a,
         const gdouble *b,
         gdouble       *out)
{
	const gdouble w = 1.0 + soft_dot (a, b);

	if (w < 1e-9)
	{
		/* right about: over any way across */
		const gdouble other[3] = { fabs (a[0]) < 0.6 ? 1.0 : 0.0, fabs (a[0]) < 0.6 ? 0.0 : 1.0, 0.0 };

		soft_cross (a, other, out);
		out[3] = 0.0;
	}
	else
	{
		soft_cross (a, b, out);
		out[3] = w;
	}
	soft_quat_normalize (out);
}

static gboolean
find_tangents (const gfloat *points,
               guint         n,
               gdouble      *out)
{
	guint i, k;

	for (i = 0; i < n; i++)
	{
		gdouble a[3] = { 0.0, 0.0, 0.0 }, b[3] = { 0.0, 0.0, 0.0 };
		gdouble size;

		for (k = 0; k < 3; k++)
		{
			if (i > 0)
				a[k] = (gdouble) points[3 * i + k] - points[3 * i - 3 + k];
			if (i + 1u < n)
				b[k] = (gdouble) points[3 * i + 3 + k] - points[3 * i + k];
			if (!isfinite (points[3 * i + k]))
				return FALSE;
		}
		if ((i > 0 && soft_length (a) < 1e-7) || (i + 1u < n && soft_length (b) < 1e-7))
			return FALSE;
		for (k = 0; k < 3; k++)
			out[3 * i + k] = (i > 0 ? a[k] / soft_length (a) : 0.0) + (i + 1u < n ? b[k] / soft_length (b) : 0.0);
		size = soft_length (out + 3 * i);
		if (size < 1e-6)
			return FALSE;          /* it goes right back */
		for (k = 0; k < 3; k++)
			out[3 * i + k] /= size;
	}
	/* the ends point as an arc through the last points does */
	for (i = 0; i < 2 && n > 2; i++)
	{
		gdouble      *end = out + (i == 0 ? 0u : 3 * (n - 1u));
		const gdouble *next = i == 0 ? end + 3 : end - 3;
		const gdouble along = soft_dot (end, next);
		gdouble       t[3];
		gdouble       size;

		for (k = 0; k < 3; k++)
			t[k] = 2.0 * along * end[k] - next[k];
		size = soft_length (t);
		for (k = 0; k < 3 && along > 0.5; k++)
			end[k] = t[k] / size;
	}
	return TRUE;
}

guint
lrg_soft_rods_add (LrgSoftRods  *self,
                   const gfloat *points,
                   guint         n_points,
                   const gfloat *radii,
                   guint         n_radii)
{
	g_autofree gdouble *tangents = NULL;
	SoftStrand          strand = { 0 };
	guint               i, k;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), LRG_SOFT_NO_STRAND);
	g_return_val_if_fail (points != NULL && radii != NULL, LRG_SOFT_NO_STRAND);
	if (n_points < 2 || n_points > MOST_NODES || (n_radii != 1 && n_radii != n_points))
		return LRG_SOFT_NO_STRAND;
	for (i = 0; i < n_radii; i++)
		if (!(radii[i] > 0.0f) || !isfinite (radii[i]))
			return LRG_SOFT_NO_STRAND;
	tangents = g_new (gdouble, 3 * n_points);
	if (!find_tangents (points, n_points, tangents))
		return LRG_SOFT_NO_STRAND;
	make_room (self, self->n + n_points);
	strand.first = self->n;
	strand.n = n_points;
	strand.bending = strand.curl = strand.flat = 1.0;
	strand.fresh = TRUE;
	strand.hold[0].body = strand.hold[1].body = LRG_DYNAMICS_WORLD_BODY;
	for (i = 0; i < n_points; i++)
	{
		const guint at = self->n + i;
		gdouble     by[4];

		for (k = 0; k < 3; k++)
		{
			self->x[3 * at + k] = self->x1[3 * at + k] = points[3 * i + k];
			self->v[3 * at + k] = self->v1[3 * at + k] = self->w[3 * at + k] = self->w1[3 * at + k] = 0.0;
			self->force[3 * at + k] = self->air[3 * at + k] = 0.0;
		}
		self->drags[2 * at] = self->drags[2 * at + 1] = 0.0;
		self->radius[at] = radii[n_radii == 1 ? 0 : i];
		self->extra[at] = 0.0;
		/* carried along without a twist */
		if (i == 0)
		{
			const gdouble z[3] = { 0.0, 0.0, 1.0 };

			turn_to (z, tangents, self->q + 4 * at);
		}
		else
		{
			turn_to (tangents + 3 * i - 3, tangents + 3 * i, by);
			soft_quat_multiply (by, self->q + 4 * at - 4, self->q + 4 * at);
			soft_quat_normalize (self->q + 4 * at);
		}
		memcpy (self->q1 + 4 * at, self->q + 4 * at, 4 * sizeof (gdouble));
	}
	for (i = 0; i < n_points; i++)
	{
		const guint at = self->n + i;

		memset (self->set + 6 * at, 0, 6 * sizeof (gdouble));
		memset (self->made + 6 * at, 0, 6 * sizeof (gdouble));
		self->length[at] = 0.0;
		if (i + 1u < n_points)
		{
			gdouble way[3];

			for (k = 0; k < 3; k++)
				way[k] = self->x[3 * at + 3 + k] - self->x[3 * at + k];
			self->length[at] = soft_length (way);
			_lrg_soft_measure_piece (self->x + 3 * at, self->q + 4 * at, self->x + 3 * at + 3, self->q + 4 * at + 4, self->length[at], self->made + 6 * at);
		}
		memcpy (self->strain + 6 * at, self->made + 6 * at, 6 * sizeof (gdouble));
		memcpy (self->strain1 + 6 * at, self->made + 6 * at, 6 * sizeof (gdouble));
	}
	self->n += n_points;
	self->layout++;
	g_array_append_val (self->strands, strand);
	_lrg_soft_rods_refresh (self);
	return self->strands->len - 1u;
}

gboolean
lrg_soft_rods_remove (LrgSoftRods *self,
                      guint        strand)
{
	SoftStrand *s;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	s = find_strand (self, strand);
	if (s == NULL)
		return FALSE;
	s->n = 0;
	close_ranks (self);
	return TRUE;
}

guint
lrg_soft_rods_get_n_strands (LrgSoftRods *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), 0);
	return self->strands->len;
}

gboolean
lrg_soft_rods_get_strand (LrgSoftRods *self,
                          guint        strand,
                          guint       *out_first,
                          guint       *out_n_points)
{
	const SoftStrand *s;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	s = find_strand (self, strand);
	if (out_first != NULL)
		*out_first = s != NULL ? s->first : 0;
	if (out_n_points != NULL)
		*out_n_points = s != NULL ? s->n : 0;
	return s != NULL;
}

guint
lrg_soft_rods_get_layout (LrgSoftRods *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), 0);
	return self->layout;
}

gdouble
lrg_soft_rods_get_length (LrgSoftRods *self,
                          guint        strand)
{
	const SoftStrand *s;
	gdouble           all = 0.0;
	guint             i;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), 0.0);
	s = find_strand (self, strand);
	for (i = 0; s != NULL && i + 1u < s->n; i++)
		all += self->length[s->first + i];
	return all;
}

/* ==== where they are ==== */

static void
start_afresh (LrgSoftRods *self,
              SoftStrand  *s)
{
	guint i;

	for (i = s->first; i < s->first + s->n; i++)
	{
		memcpy (self->x1 + 3 * i, self->x + 3 * i, 3 * sizeof (gdouble));
		memcpy (self->q1 + 4 * i, self->q + 4 * i, 4 * sizeof (gdouble));
		memcpy (self->v1 + 3 * i, self->v + 3 * i, 3 * sizeof (gdouble));
		memcpy (self->w1 + 3 * i, self->w + 3 * i, 3 * sizeof (gdouble));
		if (i + 1u < s->first + s->n)
			_lrg_soft_measure_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, self->length[i], self->strain + 6 * i);
		memcpy (self->strain1 + 6 * i, self->strain + 6 * i, 6 * sizeof (gdouble));
	}
	s->fresh = TRUE;
	wake_strand (s);
	self->told = FALSE;
}

static gboolean
get_holder (LrgSoftRods    *self,
            const SoftHold *hold,
            gdouble        *out_x,
            gdouble        *out_q)
{
	const SoftFrame *frame;

	memset (out_x, 0, 3 * sizeof *out_x);
	memset (out_q, 0, 3 * sizeof *out_q);
	out_q[3] = 1.0;
	if (hold->body != LRG_DYNAMICS_WORLD_BODY)
	{
		LrgSoftWorld *world = _lrg_soft_thing_look (LRG_SOFT_THING (self))->world;

		return world != NULL && _lrg_soft_world_get_pose (world, hold->body, out_x, out_q);
	}
	if (hold->frame >= self->frames->len)
		return TRUE;
	frame = &g_array_index (self->frames, SoftFrame, hold->frame);
	if (frame->known)
	{
		memcpy (out_x, frame->x, sizeof frame->x);
		memcpy (out_q, frame->q, sizeof frame->q);
	}
	return TRUE;
}

/* holds an end where it is now */
static gboolean
grip (LrgSoftRods *self,
      SoftStrand  *s,
      guint        end)
{
	SoftHold   *hold = &s->hold[end];
	const guint i = s->first + (end == 0 ? 0u : s->n - 1u);
	gdouble     x[3], q[4], back[4], way[3];
	guint       k;

	if (hold->how == LRG_SOFT_HOLD_FREE)
		return TRUE;
	if (!get_holder (self, hold, x, q))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		way[k] = self->x[3 * i + k] - x[k];
		back[k] = -q[k];
	}
	back[3] = q[3];
	soft_quat_apply_back (q, way, hold->x);
	soft_quat_multiply (back, self->q + 4 * i, hold->q);
	soft_quat_normalize (hold->q);
	return TRUE;
}

gboolean
lrg_soft_rods_place (LrgSoftRods  *self,
                     guint         strand,
                     const gfloat *points,
                     guint         n_points)
{
	g_autofree gdouble *tangents = NULL;
	SoftStrand         *s;
	guint               i, k;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	g_return_val_if_fail (points != NULL, FALSE);
	s = find_strand (self, strand);
	if (s == NULL || n_points != s->n)
		return FALSE;
	tangents = g_new (gdouble, 3 * n_points);
	if (!find_tangents (points, n_points, tangents))
		return FALSE;
	for (i = 0; i < n_points; i++)
	{
		const guint   at = s->first + i;
		const gdouble along[3] = { 0.0, 0.0, 1.0 };
		gdouble       way[3], by[4], q[4];

		if (i == 0)
			memcpy (q, self->q + 4 * at, sizeof q);
		else
		{
			gdouble rest[3];

			/* as it is twisted at rest, from the node before */
			for (k = 0; k < 3; k++)
				rest[k] = self->length[at - 1u] * (s->curl * self->made[6 * (at - 1u) + 3 + k] + self->set[6 * (at - 1u) + 3 + k]);
			soft_quat_exp (rest, by);
			soft_quat_multiply (self->q + 4 * (at - 1u), by, q);
		}
		soft_quat_apply (q, along, way);
		turn_to (way, tangents + 3 * i, by);
		soft_quat_multiply (by, q, self->q + 4 * at);
		soft_quat_normalize (self->q + 4 * at);
		for (k = 0; k < 3; k++)
		{
			self->x[3 * at + k] = points[3 * i + k];
			self->v[3 * at + k] = self->w[3 * at + k] = 0.0;
		}
	}
	start_afresh (self, s);
	(void) grip (self, s, 0);
	(void) grip (self, s, 1);
	return TRUE;
}

gboolean
lrg_soft_rods_set_flat (LrgSoftRods  *self,
                        guint         strand,
                        gdouble       ratio,
                        const gfloat *side,
                        gboolean      boxed)
{
	SoftStrand *s;
	gdouble     way[3], here[3], by[4];
	gdouble     angle;
	guint       i, k;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	g_return_val_if_fail (side != NULL, FALSE);
	s = find_strand (self, strand);
	if (s == NULL || !(ratio >= 1.0) || ratio > 1000.0 || !isfinite (side[0]) || !isfinite (side[1]) || !isfinite (side[2]))
		return FALSE;
	for (k = 0; k < 3; k++)
		way[k] = side[k];
	soft_quat_apply_back (self->q + 4 * s->first, way, here);
	if (lrg_det_hypot (here[0], here[1]) < 1e-6 * soft_length (way) || soft_length (way) <= 0.0)
		return FALSE;              /* along the strand is no side */
	angle = lrg_det_atan2 (here[1], here[0]);
	way[0] = way[1] = 0.0;
	way[2] = angle;
	soft_quat_exp (way, by);
	for (i = s->first; i < s->first + s->n; i++)
	{
		gdouble *all[] = { self->made + 6 * i, self->made + 6 * i + 3, self->set + 6 * i, self->set + 6 * i + 3,
			               self->strain + 6 * i, self->strain + 6 * i + 3, self->strain1 + 6 * i, self->strain1 + 6 * i + 3 };

		soft_quat_multiply (self->q + 4 * i, by, self->q + 4 * i);
		soft_quat_multiply (self->q1 + 4 * i, by, self->q1 + 4 * i);
		for (k = 0; k < G_N_ELEMENTS (all); k++)
		{
			const gdouble x = all[k][0], y = all[k][1];

			all[k][0] = lrg_det_cos (angle) * x + lrg_det_sin (angle) * y;
			all[k][1] = lrg_det_cos (angle) * y - lrg_det_sin (angle) * x;
		}
	}
	for (k = 0; k < 2; k++)
		soft_quat_multiply (s->hold[k].q, by, s->hold[k].q);
	s->flat = ratio;
	s->boxed = boxed;
	s->pace = 0.0;
	wake_strand (s);
	_lrg_soft_rods_refresh (self);
	return TRUE;
}

/* ==== what holds them ==== */

static SoftFrame *
ensure_frame (LrgSoftRods *self,
              guint        frame)
{
	static const SoftFrame still = { { 0.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 1.0 }, { 0.0, 0.0, 0.0 }, { 0.0, 0.0, 0.0, 1.0 }, FALSE };

	while (self->frames->len <= frame)
		g_array_append_val (self->frames, still);
	return &g_array_index (self->frames, SoftFrame, frame);
}

static gboolean
matrix_is_good (const gfloat *matrix)
{
	guint i;

	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return FALSE;
	return TRUE;
}

static void
wake_held (LrgSoftRods *self,
           guint        frame)
{
	guint i, k;

	for (i = 0; i < self->strands->len; i++)
	{
		SoftStrand *s = &g_array_index (self->strands, SoftStrand, i);

		for (k = 0; k < 2; k++)
			if (s->n > 0 && s->hold[k].how != LRG_SOFT_HOLD_FREE && s->hold[k].body == LRG_DYNAMICS_WORLD_BODY && s->hold[k].frame == frame)
				wake_strand (s);
	}
}

void
lrg_soft_rods_set_frame (LrgSoftRods  *self,
                         guint         frame,
                         const gfloat *matrix)
{
	SoftFrame *f;
	gdouble    x[3], q[4], turn[3];

	g_return_if_fail (LRG_IS_SOFT_RODS (self));
	g_return_if_fail (frame < MOST_FRAMES && matrix != NULL && matrix_is_good (matrix));
	f = ensure_frame (self, frame);
	_lrg_soft_read_matrix (matrix, x, q);
	if (!f->known)
	{
		memcpy (f->x0, x, sizeof x);
		memcpy (f->q0, q, sizeof q);
	}
	soft_quat_between (q, f->q, turn);
	if (!f->known || fabs (x[0] - f->x[0]) + fabs (x[1] - f->x[1]) + fabs (x[2] - f->x[2]) > 1e-6 || soft_length (turn) > 1e-5)
		wake_held (self, frame);
	memcpy (f->x, x, sizeof x);
	memcpy (f->q, q, sizeof q);
	f->known = TRUE;
}

/* As it is, but turned by @by about @about, and that is at @to then. */
static void
carry_strand (LrgSoftRods   *self,
              SoftStrand    *s,
              const gdouble *by,
              const gdouble *about,
              const gdouble *to)
{
	guint j, k;

	for (j = s->first; j < s->first + s->n; j++)
	{
		gdouble *places[2] = { self->x + 3 * j, self->x1 + 3 * j };
		gdouble *turns[2] = { self->q + 4 * j, self->q1 + 4 * j };
		gdouble *ways[4] = { self->v + 3 * j, self->v1 + 3 * j, self->w + 3 * j, self->w1 + 3 * j };

		for (k = 0; k < 2; k++)
		{
			gdouble arm[3];
			guint   c;

			for (c = 0; c < 3; c++)
				arm[c] = places[k][c] - about[c];
			soft_quat_apply (by, arm, places[k]);
			for (c = 0; c < 3; c++)
				places[k][c] += to[c];
			soft_quat_multiply (by, turns[k], turns[k]);
			soft_quat_normalize (turns[k]);
		}
		for (k = 0; k < 4; k++)
			soft_quat_apply (by, ways[k], ways[k]);
	}
	wake_strand (s);
}

static void
find_turn (const gdouble *from,
           const gdouble *to,
           gdouble       *out)
{
	const gdouble back[4] = { -from[0], -from[1], -from[2], from[3] };

	soft_quat_multiply (to, back, out);
}

static void
put_frame (SoftFrame     *f,
           const gdouble *x,
           const gdouble *q)
{
	memcpy (f->x, x, sizeof f->x);
	memcpy (f->q, q, sizeof f->q);
	memcpy (f->x0, x, sizeof f->x0);
	memcpy (f->q0, q, sizeof f->q0);
	f->known = TRUE;
}

void
lrg_soft_rods_jump_frame (LrgSoftRods  *self,
                          guint         frame,
                          const gfloat *matrix)
{
	SoftFrame *f;
	gdouble    x[3], q[4], by[4];
	guint      i, k;

	g_return_if_fail (LRG_IS_SOFT_RODS (self));
	g_return_if_fail (frame < MOST_FRAMES && matrix != NULL && matrix_is_good (matrix));
	f = ensure_frame (self, frame);
	_lrg_soft_read_matrix (matrix, x, q);
	find_turn (f->q, q, by);
	for (i = 0; i < self->strands->len; i++)
	{
		SoftStrand *s = &g_array_index (self->strands, SoftStrand, i);
		gboolean    held = FALSE;

		for (k = 0; k < 2; k++)
			held = held || (s->hold[k].how != LRG_SOFT_HOLD_FREE && s->hold[k].body == LRG_DYNAMICS_WORLD_BODY && s->hold[k].frame == frame);
		if (s->n > 0 && held)
			carry_strand (self, s, by, f->x, x);
	}
	put_frame (f, x, q);
	self->told = FALSE;
}

void
_lrg_soft_rods_carry (LrgSoftRods  *self,
                      const gfloat *from,
                      const gfloat *to)
{
	gdouble was[3], had[4], x[3], q[4], by[4];
	guint   i;

	_lrg_soft_read_matrix (from, was, had);
	_lrg_soft_read_matrix (to, x, q);
	find_turn (had, q, by);
	for (i = 0; i < self->strands->len; i++)
		if (g_array_index (self->strands, SoftStrand, i).n > 0)
			carry_strand (self, &g_array_index (self->strands, SoftStrand, i), by, was, x);
	put_frame (ensure_frame (self, 0), x, q);
	self->told = FALSE;
}

static gboolean
hold (LrgSoftRods *self,
      guint        strand,
      LrgSoftEnd   end,
      LrgSoftHold  how,
      guint        frame,
      guint        body)
{
	SoftStrand *s = find_strand (self, strand);
	SoftHold    was;

	if (s == NULL || (guint) end > 1u || (guint) how > (guint) LRG_SOFT_HOLD_CLAMPED)
		return FALSE;
	was = s->hold[end];
	s->hold[end].how = how;
	s->hold[end].frame = frame;
	s->hold[end].body = body;
	if (!grip (self, s, end))
	{
		s->hold[end] = was;
		return FALSE;
	}
	s->fresh = TRUE;
	s->pace = 0.0;
	wake_strand (s);
	_lrg_soft_rods_refresh (self);
	return TRUE;
}

gboolean
lrg_soft_rods_hold (LrgSoftRods *self,
                    guint        strand,
                    LrgSoftEnd   end,
                    LrgSoftHold  how,
                    guint        frame)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	g_return_val_if_fail (frame < MOST_FRAMES, FALSE);
	return hold (self, strand, end, how, frame, LRG_DYNAMICS_WORLD_BODY);
}

gboolean
lrg_soft_rods_hold_body (LrgSoftRods *self,
                         guint        strand,
                         LrgSoftEnd   end,
                         LrgSoftHold  how,
                         guint        body)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	if (body == LRG_DYNAMICS_WORLD_BODY)
		return FALSE;
	return hold (self, strand, end, how, 0, body);
}

/* ==== what weighs on them ==== */

gboolean
lrg_soft_rods_set_extra_mass (LrgSoftRods  *self,
                              guint         strand,
                              const gfloat *mass,
                              guint         n_mass)
{
	SoftStrand *s;
	guint       i;
	gboolean    other = FALSE;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	g_return_val_if_fail (mass != NULL, FALSE);
	s = find_strand (self, strand);
	if (s == NULL || (n_mass != 1 && n_mass != s->n))
		return FALSE;
	for (i = 0; i < n_mass; i++)
		if (!(mass[i] >= 0.0f) || !isfinite (mass[i]))
			return FALSE;
	for (i = 0; i < s->n; i++)
	{
		other = other || self->extra[s->first + i] != mass[n_mass == 1 ? 0 : i];
		self->extra[s->first + i] = mass[n_mass == 1 ? 0 : i];
	}
	if (other)
	{
		wake_strand (s);
		_lrg_soft_rods_refresh (self);
	}
	return TRUE;
}

gboolean
lrg_soft_rods_set_softness (LrgSoftRods *self,
                            guint        strand,
                            gdouble      bending,
                            gdouble      curl)
{
	SoftStrand *s;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	s = find_strand (self, strand);
	if (s == NULL || !(bending >= 0.0) || !isfinite (bending) || !(curl >= 0.0) || !isfinite (curl))
		return FALSE;
	bending = MAX (bending, 1e-6);
	if (bending != s->bending || curl != s->curl)
	{
		s->bending = bending;
		s->curl = curl;
		wake_strand (s);
		_lrg_soft_rods_refresh (self);
	}
	return TRUE;
}

gboolean
lrg_soft_rods_set_force (LrgSoftRods  *self,
                         const gfloat *force,
                         guint         n_floats)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	if (force == NULL)
	{
		memset (self->force, 0, 3 * self->n * sizeof (gdouble));
		return TRUE;
	}
	if (n_floats != 3 * self->n)
		return FALSE;
	for (i = 0; i < n_floats; i++)
		if (!isfinite (force[i]))
			return FALSE;
	for (i = 0; i < n_floats; i++)
		self->force[i] = force[i];
	return TRUE;
}

void
lrg_soft_rods_set_drag (LrgSoftRods *self,
                        gdouble      width)
{
	g_return_if_fail (LRG_IS_SOFT_RODS (self));
	self->drag = isfinite (width) ? MAX (width, 0.0) : 1.0;
}

/* ==== cutting and joining ==== */

/* node @to becomes what is @t of the way from node @a to the one after it */
static void
make_between (LrgSoftRods *self,
              guint        a,
              gdouble      t,
              guint        to)
{
	gdouble *straight[] = { self->x, self->v, self->w, self->x1, self->v1, self->w1, self->force };
	gdouble *turned[] = { self->q, self->q1 };
	gdouble  kept[7][3], keep[2][4];
	gdouble  radius = (1.0 - t) * self->radius[a] + t * self->radius[a + 1u];
	gdouble  extra = (1.0 - t) * self->extra[a] + t * self->extra[a + 1u];
	guint    i, k;

	for (i = 0; i < 7; i++)
		for (k = 0; k < 3; k++)
			kept[i][k] = (1.0 - t) * straight[i][3 * a + k] + t * straight[i][3 * a + 3 + k];
	for (i = 0; i < 2; i++)
	{
		gdouble way[3];

		soft_quat_between (turned[i] + 4 * a + 4, turned[i] + 4 * a, way);
		for (k = 0; k < 3; k++)
			way[k] *= t;
		memcpy (keep[i], turned[i] + 4 * a, sizeof keep[i]);
		soft_quat_turn (keep[i], way);
	}
	for (i = 0; i < 7; i++)
		memcpy (straight[i] + 3 * to, kept[i], sizeof kept[i]);
	for (i = 0; i < 2; i++)
		memcpy (turned[i] + 4 * to, keep[i], sizeof keep[i]);
	self->radius[to] = radius;
	self->extra[to] = extra;
}

static void
measure_again (LrgSoftRods *self,
               guint        i)
{
	_lrg_soft_measure_piece (self->x + 3 * i, self->q + 4 * i, self->x + 3 * i + 3, self->q + 4 * i + 4, self->length[i], self->strain + 6 * i);
	_lrg_soft_measure_piece (self->x1 + 3 * i, self->q1 + 4 * i, self->x1 + 3 * i + 3, self->q1 + 4 * i + 4, self->length[i], self->strain1 + 6 * i);
}

guint
lrg_soft_rods_cut (LrgSoftRods *self,
                   guint        strand,
                   gdouble      at)
{
	SoftStrand *s;
	SoftStrand  piece;
	guint       i, a, from, n_old, n_new;
	gdouble     l, t;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), LRG_SOFT_NO_STRAND);
	s = find_strand (self, strand);
	if (s == NULL || !(at > 0.0) || !(at < lrg_soft_rods_get_length (self, strand) * (1.0 - 1e-9)))
		return LRG_SOFT_NO_STRAND;
	for (i = 0; i + 2u < s->n && at >= self->length[s->first + i]; i++)
		at -= self->length[s->first + i];
	make_room (self, self->n + s->n + 2u);
	a = s->first + i;
	l = self->length[a];
	t = CLAMP (at / l, 1e-3, 1.0 - 1e-3);
	piece = *s;
	/* the piece that comes off: a node at the cut and those after it.  Where that would
	 * leave a stub, the node beside the cut moves there instead. */
	from = self->n + 1u;
	n_new = s->n - i - 1u;
	move_nodes (self, a + 1u, from, n_new);
	make_between (self, a, t, self->n);
	self->length[self->n] = (1.0 - t) * l;
	memcpy (self->made + 6 * self->n, self->made + 6 * a, 6 * sizeof (gdouble));
	memcpy (self->set + 6 * self->n, self->set + 6 * a, 6 * sizeof (gdouble));
	if (t > 0.75 && n_new > 1)
	{
		self->length[from] += (1.0 - t) * l;
		make_between (self, self->n, 0.0, from);
		measure_again (self, from);
		piece.first = from;
		piece.n = n_new;
	}
	else
	{
		measure_again (self, self->n);
		piece.first = self->n;
		piece.n = n_new + 1u;
	}
	/* the one that keeps its number */
	n_old = i + 2u;
	if (t < 0.25 && i > 0)
	{
		make_between (self, a, t, a);
		self->length[a - 1u] += t * l;
		measure_again (self, a - 1u);
		n_old = i + 1u;
	}
	else
	{
		make_between (self, a, t, a + 1u);
		self->length[a] = t * l;
		measure_again (self, a);
	}
	self->n = from + n_new;
	s->n = n_old;
	piece.touches = NULL;          /* those stay with the other */
	piece.hold[0].how = LRG_SOFT_HOLD_FREE;
	s->hold[1].how = LRG_SOFT_HOLD_FREE;
	piece.pace = s->pace = 0.0;
	piece.snaps = s->snaps = FALSE;
	wake_strand (s);
	wake_strand (&piece);
	g_array_append_val (self->strands, piece);
	close_ranks (self);
	return self->strands->len - 1u;
}

gboolean
lrg_soft_rods_join (LrgSoftRods *self,
                    guint        strand,
                    guint        other)
{
	SoftStrand *a, *b;
	guint       last, first, at, k;
	gdouble     way[3];
	gdouble     gap;

	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), FALSE);
	a = find_strand (self, strand);
	b = find_strand (self, other);
	if (a == NULL || b == NULL || a == b || a->n + b->n > MOST_NODES || a->flat != b->flat || a->boxed != b->boxed)
		return FALSE;
	make_room (self, self->n + a->n + b->n);
	at = self->n;
	move_nodes (self, a->first, at, a->n);
	move_nodes (self, b->first, at + a->n, b->n);
	last = at + a->n - 1u;
	first = last + 1u;
	for (k = 0; k < 3; k++)
		way[k] = self->x[3 * first + k] - self->x[3 * last + k];
	gap = soft_length (way);
	/* the second strand may be turned about its line against the first: its own strains are in
	 * its own nodes, so only the piece between knows of it */
	if (gap < 0.05 * self->length[last - 1u])
	{
		/* they touch: one node of the two, half way */
		move_nodes (self, first + 1u, first, b->n - 1u);
		for (k = 0; k < 3; k++)
			self->x[3 * last + k] += 0.5 * way[k];
		/* the first piece of the other hangs on this node now; what it is turned by stays */
		memcpy (self->length + last, self->length + b->first, sizeof (gdouble));
		memcpy (self->set + 6 * last, self->set + 6 * b->first, 6 * sizeof (gdouble));
		_lrg_soft_measure_piece (self->x + 3 * last, self->q + 4 * last, self->x + 3 * last + 3, self->q + 4 * last + 4, self->length[last], self->made + 6 * last);
		for (k = 0; k < 6; k++)
			self->made[6 * last + k] -= self->set[6 * last + k];
		a->n += b->n - 1u;
	}
	else
	{
		self->length[last] = gap;
		memset (self->set + 6 * last, 0, 6 * sizeof (gdouble));
		_lrg_soft_measure_piece (self->x + 3 * last, self->q + 4 * last, self->x + 3 * first, self->q + 4 * first, gap, self->made + 6 * last);
		a->n += b->n;
	}
	a->first = at;
	a->hold[1] = b->hold[1];
	a->pace = 0.0;
	b->n = 0;
	self->n = at + a->n;
	start_afresh (self, a);
	close_ranks (self);
	return TRUE;
}

/* ==== handing out ==== */

static void
tell (LrgSoftRods *self)
{
	guint i;

	if (self->told)
		return;
	for (i = 0; i < 3 * self->n; i++)
	{
		self->out_x[i] = (gfloat) self->x[i];
		self->out_v[i] = (gfloat) self->v[i];
	}
	for (i = 0; i < 4 * self->n; i++)
		self->out_q[i] = (gfloat) self->q[i];
	for (i = 0; i < self->n; i++)
		self->out_r[i] = (gfloat) self->radius[i];
	self->told = TRUE;
}

static const gfloat *
rods_get_points (LrgSoftThing *thing,
                 guint        *out_n_floats)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);

	tell (self);
	*out_n_floats = 3 * self->n;
	return self->out_x;
}

static const gfloat *
rods_get_velocities (LrgSoftThing *thing,
                     guint        *out_n_floats)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);

	tell (self);
	*out_n_floats = 3 * self->n;
	return self->out_v;
}

const gfloat *
lrg_soft_rods_get_frames (LrgSoftRods *self,
                          guint       *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), NULL);
	tell (self);
	if (out_n_floats != NULL)
		*out_n_floats = 4 * self->n;
	return self->n > 0 ? self->out_q : NULL;
}

const gfloat *
lrg_soft_rods_get_radii (LrgSoftRods *self,
                         guint       *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_SOFT_RODS (self), NULL);
	tell (self);
	if (out_n_floats != NULL)
		*out_n_floats = self->n;
	return self->n > 0 ? self->out_r : NULL;
}

static gdouble
rods_get_mass (LrgSoftThing *thing)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	gdouble      all = 0.0;
	guint        i;

	for (i = 0; i < self->n; i++)
		all += self->mass[i];
	return all;
}

static void
rods_get_energy (LrgSoftThing *thing,
                 gdouble      *out_moving,
                 gdouble      *out_strained)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	guint        s, i, k;

	for (s = 0; s < self->strands->len; s++)
	{
		const SoftStrand *strand = &g_array_index (self->strands, SoftStrand, s);

		for (i = strand->first; i < strand->first + strand->n; i++)
		{
			gdouble spin[3];

			soft_quat_apply_back (self->q + 4 * i, self->w + 3 * i, spin);
			*out_moving += 0.5 * self->mass[i] * soft_dot (self->v + 3 * i, self->v + 3 * i);
			for (k = 0; k < 3; k++)
				*out_moving += 0.5 * self->turns[3 * i + k] * spin[k] * spin[k];
			for (k = 0; k < 6 && i + 1u < strand->first + strand->n; k++)
			{
				const gdouble off = self->strain[6 * i + k] - (k >= 3 ? strand->curl : 1.0) * self->made[6 * i + k] - self->set[6 * i + k];

				*out_strained += 0.5 * self->length[i] * self->stiff[6 * i + k] * off * off;
			}
			if (i + 1u < strand->first + strand->n)
				*out_strained += _lrg_soft_strand_get_fold (self, i);
		}
	}
}

static gboolean
rods_push (LrgSoftThing  *thing,
           guint          point,
           const gdouble *impulse)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	guint        s, k;

	for (s = 0; s < self->strands->len; s++)
	{
		SoftStrand *strand = &g_array_index (self->strands, SoftStrand, s);

		if (point < strand->first || point >= strand->first + strand->n)
			continue;
		for (k = 0; k < 3; k++)
		{
			self->v[3 * point + k] += impulse[k] / self->mass[point];
			self->v1[3 * point + k] += impulse[k] / self->mass[point];
		}
		wake_strand (strand);
		self->told = FALSE;
		return TRUE;
	}
	return FALSE;
}

static gboolean
rods_is_asleep (LrgSoftThing *thing)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	guint        s;

	for (s = 0; s < self->strands->len; s++)
	{
		const SoftStrand *strand = &g_array_index (self->strands, SoftStrand, s);

		if (strand->n > 0 && !strand->asleep)
			return FALSE;
	}
	return TRUE;
}

static void
rods_wake (LrgSoftThing *thing)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	guint        s;

	for (s = 0; s < self->strands->len; s++)
		wake_strand (&g_array_index (self->strands, SoftStrand, s));
}

static void
rods_renew (LrgSoftThing *thing)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);

	_lrg_soft_read_numbers (_lrg_soft_thing_look (thing)->stuff, &self->numbers);
	_lrg_soft_rods_refresh (self);
}

void
_lrg_soft_rods_end_step (LrgSoftRods *self,
                         gdouble      dt)
{
	const guint n = self->strands->len;
	guint       i;

	for (i = 0; i < self->frames->len; i++)
	{
		SoftFrame *frame = &g_array_index (self->frames, SoftFrame, i);

		memcpy (frame->x0, frame->x, sizeof frame->x);
		memcpy (frame->q0, frame->q, sizeof frame->q);
	}
	self->told = FALSE;
	if (_lrg_soft_thing_look (LRG_SOFT_THING (self))->heat != NULL)
		_lrg_soft_thing_warm (LRG_SOFT_THING (self), dt);
	/* whoever hears of it may load another state, with fewer of them */
	for (i = 0; i < MIN (n, self->strands->len); i++)
	{
		SoftStrand *strand = &g_array_index (self->strands, SoftStrand, i);
		gdouble     at = 0.0;
		guint       k, piece;

		if (strand->n == 0 || !strand->snaps)
			continue;
		strand->snaps = FALSE;
		/* a stub as long as it is thick is not broken any further */
		if (self->length[strand->first + strand->snap_at] < 4.0 * self->radius[strand->first + strand->snap_at])
			continue;
		for (k = 0; k < strand->snap_at; k++)
			at += self->length[strand->first + k];
		at += 0.5 * self->length[strand->first + strand->snap_at];
		piece = lrg_soft_rods_cut (self, i, at);
		if (piece != LRG_SOFT_NO_STRAND)
			g_signal_emit (self, signals[SIGNAL_SNAPPED], 0, i, piece);
	}
}

/* ==== saving ==== */

static void
rods_save (LrgSoftThing   *thing,
           LrgStateBuffer *buffer)
{
	LrgSoftRods *self = LRG_SOFT_RODS (thing);
	gdouble    **kept[N_KEPT];
	guint        width[N_KEPT];
	guint        i, k;

	lrg_state_buffer_write_uint32 (buffer, 1);
	lrg_state_buffer_write_uint32 (buffer, self->strands->len);
	lrg_state_buffer_write_uint32 (buffer, self->frames->len);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	for (i = 0; i < self->strands->len; i++)
	{
		const SoftStrand *s = &g_array_index (self->strands, SoftStrand, i);

		lrg_state_buffer_write_uint32 (buffer, s->first);
		lrg_state_buffer_write_uint32 (buffer, s->n);
		lrg_state_buffer_write_uint32 (buffer, s->quiet);
		lrg_state_buffer_write_uint8 (buffer, (guint8) ((s->boxed ? 1u : 0u) | (s->fresh ? 2u : 0u) | (s->asleep ? 4u : 0u) | (s->lately ? 8u : 0u)));
		_lrg_soft_write (buffer, &s->bending, 1);
		_lrg_soft_write (buffer, &s->curl, 1);
		_lrg_soft_write (buffer, &s->flat, 1);
		_lrg_soft_write (buffer, &s->pace, 1);
		_lrg_soft_write (buffer, s->swing, 2);
		_lrg_soft_write (buffer, &s->h, 1);
		for (k = 0; k < 2; k++)
		{
			lrg_state_buffer_write_uint8 (buffer, (guint8) s->hold[k].how);
			lrg_state_buffer_write_uint32 (buffer, s->hold[k].frame);
			lrg_state_buffer_write_uint32 (buffer, s->hold[k].body);
			_lrg_soft_write (buffer, s->hold[k].x, 3);
			_lrg_soft_write (buffer, s->hold[k].q, 4);
		}
	}
	for (i = 0; i < self->frames->len; i++)
	{
		const SoftFrame *f = &g_array_index (self->frames, SoftFrame, i);

		_lrg_soft_write (buffer, f->x, 3);
		_lrg_soft_write (buffer, f->q, 4);
		lrg_state_buffer_write_boolean (buffer, f->known);
	}
	/* the last ones follow from the others */
	list_kept (self, kept, width);
	for (i = 0; i < 16u; i++)
		_lrg_soft_write (buffer, *kept[i], (gsize) width[i] * self->n);
}

static gboolean
rods_load (LrgSoftThing   *thing,
           LrgStateBuffer *buffer)
{
	LrgSoftRods            *self = LRG_SOFT_RODS (thing);
	g_autoptr(LrgSoftRods)  other = lrg_soft_rods_new (_lrg_soft_thing_look (thing)->stuff);
	gdouble               **kept[N_KEPT];
	gdouble               **mine[N_KEPT];
	guint                   width[N_KEPT];
	guint                   n_strands, n_frames, n;
	guint                   filled = 0;
	guint                   i, k;

	if (lrg_state_buffer_get_remaining (buffer) < 16u || lrg_state_buffer_read_uint32 (buffer) != 1u)
		return FALSE;
	n_strands = lrg_state_buffer_read_uint32 (buffer);
	n_frames = lrg_state_buffer_read_uint32 (buffer);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (n_frames > MOST_FRAMES || n > lrg_state_buffer_get_remaining (buffer) / sizeof (gdouble) || n_strands > lrg_state_buffer_get_remaining (buffer) / 100u)
		return FALSE;
	for (i = 0; i < n_strands; i++)
	{
		SoftStrand s = { 0 };
		guint8     flags;

		s.first = lrg_state_buffer_read_uint32 (buffer);
		s.n = lrg_state_buffer_read_uint32 (buffer);
		(void) lrg_state_buffer_read_uint32 (buffer);
		flags = lrg_state_buffer_read_uint8 (buffer);
		s.boxed = (flags & 1u) != 0;
		s.fresh = (flags & 2u) != 0;
		s.asleep = (flags & 4u) != 0;
		s.lately = (flags & 8u) != 0;
		if (!_lrg_soft_read (buffer, &s.bending, 1) || !_lrg_soft_read (buffer, &s.curl, 1) || !_lrg_soft_read (buffer, &s.flat, 1) || !_lrg_soft_read (buffer, &s.pace, 1) ||
		    !_lrg_soft_read (buffer, s.swing, 2) || !_lrg_soft_read (buffer, &s.h, 1))
			return FALSE;
		if (s.bending <= 0.0 || s.curl < 0.0 || !(s.flat >= 1.0) || s.flat > 1000.0 || s.pace < 0.0 || s.swing[0] < 0.0 || s.swing[1] < 0.0 || s.h < 0.0 || s.n == 1u || s.n > MOST_NODES)
			return FALSE;
		for (k = 0; k < 2; k++)
		{
			s.hold[k].how = (LrgSoftHold) lrg_state_buffer_read_uint8 (buffer);
			s.hold[k].frame = lrg_state_buffer_read_uint32 (buffer);
			s.hold[k].body = lrg_state_buffer_read_uint32 (buffer);
			if ((guint) s.hold[k].how > (guint) LRG_SOFT_HOLD_CLAMPED || s.hold[k].frame >= MOST_FRAMES || !_lrg_soft_read (buffer, s.hold[k].x, 3) ||
			    !_lrg_soft_read (buffer, s.hold[k].q, 4) || (s.hold[k].how != LRG_SOFT_HOLD_FREE && !soft_quat_is_good (s.hold[k].q)))
				return FALSE;
		}
		/* one after the other, all of them, in the order they were made or cut */
		if (s.n > 0)
			filled += s.n;
		if (s.n > 0 && (s.first > n || s.n > n - s.first))
			return FALSE;
		g_array_append_val (other->strands, s);
	}
	if (filled != n)
		return FALSE;
	{
		g_autofree guint8 *used = g_new0 (guint8, MAX (n, 1u));

		for (i = 0; i < n_strands; i++)
		{
			const SoftStrand *s = &g_array_index (other->strands, SoftStrand, i);

			for (k = 0; k < s->n; k++)
				if (used[s->first + k]++ != 0)
					return FALSE;
		}
	}
	for (i = 0; i < n_frames; i++)
	{
		SoftFrame f;

		if (!_lrg_soft_read (buffer, f.x, 3) || !_lrg_soft_read (buffer, f.q, 4) || !soft_quat_is_good (f.q))
			return FALSE;
		f.known = lrg_state_buffer_read_boolean (buffer);
		memcpy (f.x0, f.x, sizeof f.x);
		memcpy (f.q0, f.q, sizeof f.q);
		g_array_append_val (other->frames, f);
	}
	make_room (other, n);
	list_kept (other, kept, width);
	for (i = 0; i < 16u; i++)
		if (!_lrg_soft_read (buffer, *kept[i], (gsize) width[i] * n))
			return FALSE;
	for (i = 0; i < n_strands; i++)
	{
		const SoftStrand *s = &g_array_index (other->strands, SoftStrand, i);

		for (k = s->first; k < s->first + s->n; k++)
		{
			if (!(other->radius[k] > 0.0) || other->extra[k] < 0.0 || (k + 1u < s->first + s->n && !(other->length[k] > 0.0)) ||
			    !soft_quat_is_good (other->q + 4 * k) || !soft_quat_is_good (other->q1 + 4 * k))
				return FALSE;
		}
	}
	/* good: what was read becomes this one's */
	make_room (self, n);
	list_kept (self, mine, width);
	for (i = 0; i < 16u; i++)
		memcpy (*mine[i], *kept[i], (gsize) width[i] * n * sizeof (gdouble));
	self->n = n;
	for (i = 0; i < self->strands->len; i++)
		g_clear_pointer (&g_array_index (self->strands, SoftStrand, i).touches, g_array_unref);
	g_array_set_size (self->strands, 0);
	if (n_strands > 0)
		g_array_append_vals (self->strands, other->strands->data, n_strands);
	g_array_set_size (self->frames, 0);
	if (n_frames > 0)
		g_array_append_vals (self->frames, other->frames->data, n_frames);
	self->layout++;
	_lrg_soft_rods_refresh (self);
	return TRUE;
}

/* ==== the type ==== */

static const SoftKind rods_kind = {
	rods_get_points,
	rods_get_velocities,
	rods_get_mass,
	rods_get_energy,
	rods_push,
	rods_is_asleep,
	rods_wake,
	rods_renew,
	rods_save,
	rods_load
};

static void
lrg_soft_rods_finalize (GObject *object)
{
	LrgSoftRods *self = LRG_SOFT_RODS (object);
	gdouble    **kept[N_KEPT];
	guint        width[N_KEPT];
	guint        i;

	list_kept (self, kept, width);
	for (i = 0; i < N_KEPT; i++)
		g_free (*kept[i]);
	g_free (self->xs);
	g_free (self->qs);
	g_free (self->vh);
	g_free (self->wh);
	g_free (self->stress);
	g_free (self->d);
	g_free (self->e);
	g_free (self->f);
	g_free (self->l);
	g_free (self->g);
	g_free (self->move);
	g_free (self->still);
	g_free (self->out_x);
	g_free (self->out_v);
	g_free (self->out_q);
	g_free (self->out_r);
	for (i = 0; i < self->strands->len; i++)
		g_clear_pointer (&g_array_index (self->strands, SoftStrand, i).touches, g_array_unref);
	g_array_unref (self->strands);
	g_array_unref (self->frames);
	G_OBJECT_CLASS (lrg_soft_rods_parent_class)->finalize (object);
}

/* ==== for levels ==== */

void
_lrg_soft_rods_rename_bodies (LrgSoftRods *self,
                              guint        near_body,
                              guint        far_body)
{
	guint i, k;

	for (i = 0; i < self->strands->len; i++)
		for (k = 0; k < 2; k++)
		{
			SoftStrand *s = &g_array_index (self->strands, SoftStrand, i);

			if (s->hold[k].how != LRG_SOFT_HOLD_FREE && s->hold[k].body != LRG_DYNAMICS_WORLD_BODY && (k == 0 ? near_body : far_body) != LRG_DYNAMICS_WORLD_BODY)
				s->hold[k].body = k == 0 ? near_body : far_body;
		}
}

gdouble
_lrg_soft_rods_get_set (LrgSoftRods *self)
{
	gdouble most = 0.0;
	guint   s, i;

	for (s = 0; s < self->strands->len; s++)
	{
		const SoftStrand *strand = &g_array_index (self->strands, SoftStrand, s);

		for (i = strand->first; i + 1u < strand->first + strand->n; i++)
			most = MAX (most, lrg_det_hypot (self->set[6 * i + 3], self->set[6 * i + 4]) * self->radius[i] + fabs (self->set[6 * i + 2]));
	}
	return most;
}

static void
lrg_soft_rods_class_init (LrgSoftRodsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_rods_finalize;

	/**
	 * LrgSoftRods::snapped:
	 * @self: the rods
	 * @strand: the one that snapped; it keeps the part with its start
	 * @piece: the part that came off
	 *
	 * After the step in which one was pulled or bent further than it can be.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_soft_rods_init (LrgSoftRods *self)
{
	_lrg_soft_thing_look (LRG_SOFT_THING (self))->kind = &rods_kind;
	self->strands = g_array_new (FALSE, FALSE, sizeof (SoftStrand));
	self->frames = g_array_new (FALSE, FALSE, sizeof (SoftFrame));
	self->drag = 1.0;
	make_room (self, 16);
}

LrgSoftRods *
lrg_soft_rods_new (const LrgStuff *stuff)
{
	LrgSoftRods *self;

	g_return_val_if_fail (stuff != NULL, NULL);
	self = g_object_new (LRG_TYPE_SOFT_RODS, NULL);
	_lrg_soft_thing_look (LRG_SOFT_THING (self))->stuff = lrg_stuff_copy (stuff);
	rods_renew (LRG_SOFT_THING (self));
	return self;
}
