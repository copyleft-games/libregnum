/* lrg-soft-tear.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things that go into a solid soft body: a ball that breaks the skin of a jelly.
 *
 * What pushes at a soft body is pushed back at, but by no more than the material bears: a
 * pressure times the area that presses.  Beyond that it gives way, and what presses goes in.
 * The work that this takes goes by the area and the way alone, so that it hangs little on how
 * large the cubes of the cage are.  With R the radius of what goes in and v its speed:
 *
 *     goes on at  (5 E / 6 + 2 G / (pi R)) sqrt (1 + v / (R r)) + C d v^2 / 2
 *     begins at   the same with the tensile strength in place of 5 E / 6 where that is more
 *
 * 5 E / 6 opens a hole in rubber-like stuff (Gent and Lindley 1959, known); a cut as wide as
 * the thing takes G = K^2 / E for each square metre; r is `tear-rate`, for gels tear harder
 * the faster they are torn, by the root of it (Forte et al. 2015); C is the drag that bullets
 * have in the same stuff.
 *
 * Nothing is cut out: what was in the way is pushed aside, so the body keeps its weight.  The
 * way is a line of places in the shape at rest, as wide as what went along it, and closes to
 * a part of that behind it.  The mesh that is drawn is cut open where it begins and ends.
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-private.h"

#define DENTS          (320.0)      /* fitted to two thresholds, see find_dent () */
#define PAYS           (4.0)        /* radii along which that is taken from its speed; a guess */
#define DRAG           (0.30)       /* `tissue-drag` of LrgWoundSettings: Fackler's ball in gelatine */
#define STAYS_OPEN     (0.35)       /* of its width, once it closed; a guess */
#define CLOSES         (0.12)       /* s that this takes; a guess */
#define SOFTER         (0.5)        /* of the stiffness of a cube that is all channel; a guess */
#define ROUND          (24u)        /* corners round a channel */
#define MOST_WAYS      (32u)
#define MOST_PLACES    (512u)
#define FARTHEST       (4.0)        /* radii from the side of a hole to where its push goes */
#define SLOWEST        (0.05)       /* m/s: what is slower goes in where its weight takes it, if it does */
#define LEAVES         (0.5)        /* of its radius: further from the end of its way it is out of it; chosen */
#define NOTHING        (1.0)        /* m */
#define STANDS         (0.1)        /* s after which what goes no further is held by friction; chosen */
#define CRAWLS         (0.01)       /* m/s: what goes in more slowly than that stands; chosen */
#define FORGETS        (30u)        /* frames without a touch after which it lets go of what made it */

/* where the front of a ball that goes along 0, 0, 1 is asked: the middle, and two rings; and
 * which part of its cross-section each stands for */
static const gdouble front_rings[3][3] = { { 0.0, 1.0, 0.0904 }, { 0.6109, 6.0, 0.0898 }, { 1.2217, 10.0, 0.0371 } };

typedef struct
{
	GArray *points;       /* gdouble: 3 for each corner, at rest */
	GArray *triangles;    /* guint */
} Shape;

/* ==== the law ==== */

gdouble
_lrg_soft_body_bears (const LrgSoftBody *self,
                      gdouble            radius,
                      gdouble            speed,
                      gboolean           inside)
{
	const SoftNumbers *m = &self->numbers;
	gdouble            still;

	if (!(self->tearing > 0.0) || m->tough >= G_MAXDOUBLE || radius <= 0.0)
		return G_MAXDOUBLE;
	still = 5.0 * m->stiffness / 6.0;
	if (!inside && m->breaks < G_MAXDOUBLE)
		still = MAX (still, m->breaks);
	still += 2.0 * m->tough * m->tough / m->stiffness / (G_PI * radius);
	if (m->tear_rate > 0.0)
		still *= sqrt (1.0 + speed / (radius * m->tear_rate));
	return self->tearing * still + 0.5 * DRAG * m->density * speed * speed;
}

/* J that it takes to break the skin.  What is smaller than a cube dents it first by many times its
 * own size, and the cubes cannot show that: without it a ball went in at any speed.  Steel balls of
 * 7 to 11 mm go into 7.5 % gelatine from 20 m/s on, whatever their size (Swain et al. 2014), and those
 * of 4.5 mm into 10 % from 34.5 m/s: so it goes by their volume, and by the stiffness, 220 and 320
 * times that.  A ball as wide as a cube bends the cubes themselves,
 * and nothing is known here of larger ones. */
static gdouble
find_dent (const LrgSoftBody *self,
           gdouble            radius)
{
	return self->tearing * DENTS * self->numbers.stiffness * 4.0 / 3.0 * G_PI * radius * radius * radius * MAX (1.0 - 2.0 * radius / self->size, 0.0);
}

gboolean
_lrg_soft_body_breaks (const LrgSoftBody *self,
                       const SoftGuest   *guest)
{
	const gdouble radius = lrg_physics_shape_get_radius (guest->shape), dent = find_dent (self, radius);
	gdouble       v[3];
	guint         i, k;

	memcpy (v, guest->start_v, sizeof v);
	for (i = 0; i < self->n; i++)
		for (k = 0; k < 3; k++)
			v[k] -= self->v[3 * i + k] / self->n;
	/* by what it brings, or by its weight alone */
	return !guest->moves || 0.5 * guest->mass * soft_dot (v, v) >= dent ||
	       guest->mass * soft_length (guest->gravity) > _lrg_soft_body_bears (self, radius, 0.0, FALSE) * G_PI * radius * radius;
}

/* ==== ways ==== */

static void
free_way (gpointer data)
{
	SoftWay *way = data;

	g_array_unref (way->at);
	g_array_unref (way->age);
	g_free (way);
}

SoftWay *
_lrg_soft_body_find_way (const LrgSoftBody *self,
                         guint              number)
{
	const GPtrArray *all[2] = { self->ways, self->tries };
	guint            a, i;

	for (a = 0; a < 2; a++)
		for (i = 0; all[a] != NULL && i < all[a]->len; i++)
		{
			SoftWay *way = g_ptr_array_index (all[a], i);

			if (way->who == number && !way->done)
				return way;
		}
	return NULL;
}

/* whether it lies where the way ends */
static gboolean
is_at_end (const LrgSoftBody *self,
           const SoftWay     *way,
           const SoftGuest   *guest)
{
	const gdouble *end = &g_array_index (way->at, gdouble, way->at->len - 3u);
	gfloat         shares[8];
	gdouble        off[3];
	const guint    cell = _lrg_soft_body_find_cell (self, end, shares);
	guint          c, k;

	for (k = 0; k < 3; k++)
	{
		off[k] = -guest->place[k];
		for (c = 0; c < 8; c++)
			off[k] += shares[c] * self->x[3 * self->cells[8 * cell + c] + k];
	}
	return soft_length (off) < LEAVES * way->radius;
}

SoftWay *
_lrg_soft_body_claim_way (LrgSoftBody     *self,
                          const SoftGuest *guest)
{
	const gdouble radius = lrg_physics_shape_get_radius (guest->shape);
	guint         i;

	for (i = 0; self->ways != NULL && i < self->ways->len; i++)
	{
		SoftWay *way = g_ptr_array_index (self->ways, i);

		if (way->done || way->who != G_MAXUINT || fabs (way->radius - radius) > 0.01 * radius || !is_at_end (self, way, guest))
			continue;
		way->who = guest->number;
		return way;
	}
	return NULL;
}

/* how far a place is from the line of a way, and which of its places is nearest */
static gdouble
find_off (const SoftWay *way,
          const gdouble *p,
          gdouble       *out_along)
{
	const gdouble *at = (const gdouble *) (gconstpointer) way->at->data;
	const guint    n = way->at->len / 3u;
	gdouble        best = G_MAXDOUBLE;
	guint          i, k;

	*out_along = 0.0;
	for (i = 0; i + 1u < MAX (n, 2u); i++)
	{
		const gdouble *a = at + 3 * i, *b = i + 1u < n ? a + 3 : a;
		gdouble        way_on[3], off[3], length, share, far;

		for (k = 0; k < 3; k++)
		{
			way_on[k] = b[k] - a[k];
			off[k] = p[k] - a[k];
		}
		length = soft_dot (way_on, way_on);
		share = length > 0.0 ? CLAMP (soft_dot (off, way_on) / length, 0.0, 1.0) : 0.0;
		for (k = 0; k < 3; k++)
			off[k] -= share * way_on[k];
		far = soft_length (off);
		if (far < best)
		{
			best = far;
			*out_along = i + share;
		}
	}
	return best;
}

/* how wide it is now @along it, in places */
static gdouble
find_width (const SoftWay *way,
            gdouble        along)
{
	const guint   n = way->at->len / 3u;
	const guint   i = MIN ((guint) along, n - 1u), j = MIN (i + 1u, n - 1u);
	const gdouble age = (1.0 - (along - i)) * g_array_index (way->age, gdouble, i) + (along - i) * g_array_index (way->age, gdouble, j);

	return way->radius * (STAYS_OPEN + (1.0 - STAYS_OPEN) * lrg_det_exp (-age / CLOSES));
}

/* The places at the front of what goes in, for touching.  A gel that is torn fast bears many
 * times what it takes to bend it, and the cubes at the hole would only be swept along.  From a
 * hole outwards the push spreads and gets less with the square of the distance; it goes into
 * the cage from where it is no more than the stiffness. */
static void
place_front (LrgSoftBody *self,
             SoftWay     *way)
{
	const gdouble *end = &g_array_index (way->at, gdouble, way->at->len - 3u);
	gdouble        side[3], up[3], any[3] = { 0.0, 0.0, 0.0 }, size, spreads;
	guint          ring, i, k, n = 0;

	any[fabs (way->way[0]) < 0.6 ? 0 : 1] = 1.0;
	soft_cross (way->way, any, side);
	size = MAX (soft_length (side), 1e-9);
	for (k = 0; k < 3; k++)
		side[k] /= size;
	soft_cross (way->way, side, up);
	spreads = way->radius * CLAMP (sqrt (_lrg_soft_body_bears (self, way->radius, way->speed, TRUE) / self->numbers.stiffness) - 1.0, 0.0, FARTHEST);
	for (ring = 0; ring < G_N_ELEMENTS (front_rings); ring++)
		for (i = 0; i < (guint) front_rings[ring][1]; i++, n++)
		{
			const gdouble turn = 2.0 * G_PI * i / front_rings[ring][1], s = lrg_det_sin (front_rings[ring][0]), c = lrg_det_cos (front_rings[ring][0]);
			gdouble       p[3], off = spreads;
			guint         looks;

			for (looks = 0; looks < 5u; looks++, off = looks < 4u ? 0.6 * off : 0.0)
			{
				for (k = 0; k < 3; k++)
					p[k] = end[k] + (way->radius + off) * (c * way->way[k] + s * (lrg_det_cos (turn) * side[k] + lrg_det_sin (turn) * up[k]));
				way->front_on[n] = _lrg_soft_body_get_inside (self, p) > 0.0;
				if (way->front_on[n])
					break;
			}
			way->front_off[n] = looks < 5u ? off : 0.0;
			way->front_cell[n] = _lrg_soft_body_find_cell (self, p, way->front_shares + 8 * n);
			way->front_part[n] = front_rings[ring][2] / c;
		}
	/* how much is still before it */
	way->ahead = 0.0;
	for (i = 1; i <= 64u; i++)
	{
		gdouble p[3];

		for (k = 0; k < 3; k++)
			p[k] = end[k] + (way->radius + 0.25 * self->size * i) * way->way[k];
		if (_lrg_soft_body_get_inside (self, p) <= 0.0)
			break;
		way->ahead = 0.25 * self->size * i;
	}
}

/* Skin that is where the hole is is skin no more. */
static void
mark_places (LrgSoftBody  *self,
             guint         n,
             const guint  *cell,
             const gfloat *shares,
             guint8      **gone)
{
	guint i, w, c, k;

	if (*gone == NULL)
		*gone = g_new0 (guint8, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		gdouble p[3] = { 0.0, 0.0, 0.0 }, along;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				p[k] += shares[8 * i + c] * self->rest[3 * self->cells[8 * cell[i] + c] + k];
		(*gone)[i] = 0;
		for (w = 0; w < self->ways->len; w++)
		{
			const SoftWay *way = g_ptr_array_index (self->ways, w);

			/* while it is in there all of its width counts */
			if (find_off (way, p, &along) < (way->done ? find_width (way, along) : 1.02 * way->radius))
				(*gone)[i] = 1;
		}
	}
}

void
_lrg_soft_body_mark_fine (LrgSoftBody *self)
{
	guint i;

	for (i = 0; i < SOFT_FINE_SKINS; i++)
		if (self->fine[i] != NULL)
			mark_places (self, self->fine[i]->n, self->fine[i]->cell, self->fine[i]->shares, &self->fine[i]->gone);
}

static void
mark_skin (LrgSoftBody *self)
{
	mark_places (self, self->n_skin, self->skin_cell, self->skin_shares, &self->skin_gone);
	_lrg_soft_body_mark_fine (self);
}

/* What was torn holds together less; nothing is gone, so it weighs what it did. */
static void
weaken (LrgSoftBody *self)
{
	guint c, i, k, w;

	for (c = 0; c < self->n_cells; c++)
	{
		guint in = 0;

		for (i = 0; i < 27u; i++)
		{
			const guint part[3] = { i % 3u, i / 3u % 3u, i / 9u };
			gdouble     p[3], along;

			for (k = 0; k < 3; k++)
				p[k] = self->rest[3 * self->cells[8 * c] + k] + self->size * (part[k] + 0.5) / 3.0;
			for (w = 0; w < self->ways->len; w++)
			{
				const SoftWay *way = g_ptr_array_index (self->ways, w);

				if (find_off (way, p, &along) < way->radius)
				{
					in++;
					break;
				}
			}
		}
		self->fill[c] = MAX (self->solid[c], 0.02f) * (gfloat) (1.0 - SOFTER * in / 27.0);
	}
}

/* there is room for one more: an old one gives way, those that something is in are still looked at */
static gboolean
make_room (LrgSoftBody *self)
{
	guint i;

	for (i = 0; self->ways != NULL && self->ways->len >= MOST_WAYS && i < self->ways->len; i++)
		if (((const SoftWay *) g_ptr_array_index (self->ways, i))->done)
		{
			g_ptr_array_remove_index (self->ways, i);
			break;
		}
	return self->ways == NULL || self->ways->len < MOST_WAYS;
}

/* a push at the place @cell of the body, turned back into the shape at rest */
static gboolean
turn_back (const LrgSoftBody *self,
           guint              cell,
           const gdouble     *push,
           gdouble           *out)
{
	const gdouble size = soft_length (push);
	gdouble       f[9], c[9], whole, longer;
	guint         i, j;

	_lrg_soft_find_stretch (self, cell, f);
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			c[3 * i + j] = f[3 * ((i + 1u) % 3u) + (j + 1u) % 3u] * f[3 * ((i + 2u) % 3u) + (j + 2u) % 3u] - f[3 * ((i + 1u) % 3u) + (j + 2u) % 3u] * f[3 * ((i + 2u) % 3u) + (j + 1u) % 3u];
	whole = f[0] * c[0] + f[1] * c[1] + f[2] * c[2];
	if (whole > 0.05)
	{
		for (i = 0; i < 3; i++)
			out[i] = (c[i] * push[0] + c[3 + i] * push[1] + c[6 + i] * push[2]) / whole;
	}
	else
	{
		const gfloat *r = self->matrix + 9 * cell;

		for (i = 0; i < 3; i++)
			out[i] = r[i] * push[0] + r[3 + i] * push[1] + r[6 + i] * push[2];
	}
	/* pressed flat it would be metres */
	longer = soft_length (out);
	for (i = 0; i < 3 && longer > 3.0 * size; i++)
		out[i] *= 3.0 * size / longer;
	return size > 0.0;
}

static SoftWay *
steal_try (LrgSoftBody *self,
           SoftWay     *way)
{
	guint i;

	if (g_ptr_array_find (self->tries, way, &i))
		(void) g_ptr_array_steal_index (self->tries, i);
	return way;
}

/* What comes at it with enough to get through its skin: the places at its front are laid out where it
 * will meet that, so that it goes in within the frame.  NULL: it misses, or does not get through. */
SoftWay *
_lrg_soft_body_meet (LrgSoftBody     *self,
                     const SoftGuest *guest,
                     gdouble          dt)
{
	const gdouble radius = lrg_physics_shape_get_radius (guest->shape);
	const gdouble age = 0.0;
	SoftWay      *way;
	gdouble       v[3], out[3], rest[3] = { 0.0, 0.0, 0.0 }, speed, far, low = 0.0, high = -1.0, normal[3], depth;
	gfloat        shares[8];
	guint         i, k, n, c, cell = 0;

	if (self->tries != NULL && self->tries->len >= MOST_WAYS)
		return NULL;
	for (k = 0; k < 3; k++)
		v[k] = guest->start_v[k] + 0.5 * dt * guest->gravity[k];
	for (i = 0; i < self->n; i++)
		for (k = 0; k < 3; k++)
			v[k] -= self->v[3 * i + k] / self->n;
	speed = soft_length (v);
	if (speed < SLOWEST)
	{
		/* it only lies there */
		memcpy (v, guest->gravity, sizeof v);
		speed = soft_length (v);
		if (!(speed > 0.0))
			return NULL;
		far = 0.0;
	}
	else
		far = speed * dt;
	for (k = 0; k < 3; k++)
		v[k] /= speed;
	n = (guint) MIN (ceil (4.0 * far / self->size), 256.0);
	for (i = 0; i <= n + 6u; i++)
	{
		gdouble  p[3], way_there = i <= n ? (n > 0 ? far * i / n : 0.0) : 0.5 * (low + high);
		gboolean in;

		for (k = 0; k < 3; k++)
			p[k] = guest->place[k] + (radius + way_there) * v[k];
		in = _lrg_soft_body_probe (self, p, 0.0, -1, TRUE, FALSE, &cell, shares, &depth, normal) && depth >= 0.0;
		if (in && i <= n)
			i = n;
		if (in)
			high = way_there;
		else
			low = way_there;
		if (i == n && high < 0.0)
			return NULL;
		if (i >= n && high <= 0.0)
			break;
	}
	/* once more where it was in */
	{
		gdouble p[3];

		for (k = 0; k < 3; k++)
			p[k] = guest->place[k] + (radius + high) * v[k];
		if (!_lrg_soft_body_probe (self, p, 0.0, -1, TRUE, FALSE, &cell, shares, &depth, normal))
			return NULL;
	}
	if (soft_dot (normal, v) >= 0.0 || !turn_back (self, cell, v, out))
		return NULL;
	speed = soft_length (out);
	for (k = 0; k < 3; k++)
	{
		out[k] /= speed;
		for (c = 0; c < 8; c++)
			rest[k] += shares[c] * self->rest[3 * self->cells[8 * cell + c] + k];
		/* it stands on the skin, about to go in */
		rest[k] -= radius * out[k];
	}
	way = g_new0 (SoftWay, 1);
	way->at = g_array_new (FALSE, FALSE, sizeof (gdouble));
	way->age = g_array_new (FALSE, FALSE, sizeof (gdouble));
	way->who = guest->number;
	way->radius = radius;
	memcpy (way->way, out, sizeof way->way);
	g_array_append_vals (way->at, rest, 3);
	g_array_append_val (way->age, age);
	way->owes = find_dent (self, radius);
	way->pays = PAYS * radius;
	way->speed = soft_length (guest->start_v);
	way->n_front = SOFT_FRONT;
	place_front (self, way);
	if (self->tries == NULL)
		self->tries = g_ptr_array_new_with_free_func (free_way);
	g_ptr_array_add (self->tries, way);
	return way;
}

/* Whether @guest is still in its way.  One that jumped out and came down beside the hole was held by
 * nothing there.  One that rolled about in its hole is where the way ends now, or it slid on through
 * the jelly and out through the side. */
gboolean
_lrg_soft_way_has (LrgSoftBody     *self,
                   SoftWay         *way,
                   const SoftGuest *guest)
{
	gfloat shares[8];
	guint  c, k;

	if (is_at_end (self, way, guest))
	{
		/* it lies there, on something else */
		way->idle = 0;
		return TRUE;
	}
	{
		const gdouble age = 0.0;
		gdouble       depth, normal[3], at[3] = { 0.0, 0.0, 0.0 };
		guint         in;

		if (!_lrg_soft_body_probe (self, guest->place, 0.0, -1, TRUE, FALSE, &in, shares, &depth, normal) || depth <= 0.0)
			return FALSE;
		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				at[k] += shares[c] * self->rest[3 * self->cells[8 * in + c] + k];
		if (way->age->len < MOST_PLACES)
		{
			g_array_append_vals (way->at, at, 3);
			g_array_append_val (way->age, age);
		}
		else
			memcpy (&g_array_index (way->at, gdouble, way->at->len - 3u), at, sizeof at);
	}
	way->moved = TRUE;
	way->idle = 0;
	way->alone = 0.0;
	place_front (self, way);
	return TRUE;
}

/* the touch at place @i of its front, as that lies now */
void
_lrg_soft_way_set_touch (const SoftWay *way,
                         guint          i,
                         SoftTouch     *touch)
{
	touch->a.on.cell.cell = way->front_cell[i];
	touch->a.on.cell.shares = way->front_shares + 8 * i;
	touch->wide = way->radius;
	touch->inside = way->age->len > 1u;
	/* What went through lies on something else, and that holds it.  With friction here as well it
	 * rattled between the two for good: the floor's push is worked out by others, a frame apart. */
	touch->goes = touch->inside && (way->stands < STANDS || way->ahead < 0.5 * way->radius);
	touch->room = way->ahead + 2.0 * way->radius;
	touch->area = way->front_on[i] ? way->front_part[i] * G_PI * way->radius * way->radius : 0.0;
	touch->owes = way->owes > 0.0 ? way->owes / way->pays / (G_PI * way->radius * way->radius) : 0.0;
	/* where there is nothing, it is far off */
	touch->thick = way->front_on[i] ? way->front_off[i] : -NOTHING;
}

/* After a substep: whoever was pushed back at with all that the material has goes in. */
void
_lrg_soft_body_go_in (LrgSoftBody *self)
{
	guint i, j, k;

	for (i = 0; self->touches != NULL && (self->tries != NULL || self->ways != NULL) && i < self->touches->len; i = j)
	{
		const guint who = (guint) (g_array_index (self->touches, SoftTouch, i).key >> 32);
		SoftWay    *way = _lrg_soft_body_find_way (self, who);
		gdouble     a[9] = { 0.0 }, l[9], b[3] = { 0.0, 0.0, 0.0 }, all = 0.0, paid = 0.0, pressed = 0.0, step[3], size;
		guint       cell = 0, m;

		for (j = i; j < self->touches->len && (guint) (g_array_index (self->touches, SoftTouch, j).key >> 32) == who; j++)
		{
			SoftTouch    *touch = &g_array_index (self->touches, SoftTouch, j);
			const gdouble force = touch->on ? soft_length (touch->force) : 0.0;

			if (way == NULL || !touch->front || !touch->on)
				continue;
			way->idle = 0;
			way->speed = soft_length (touch->b.on.body.guest->v);
			for (k = 0; k < 3; k++)
			{
				for (m = 0; m < 3; m++)
					a[3 * k + m] += force * touch->now[k] * touch->now[m];
				a[4 * k] += 0.05 * force;
				/* into the material */
				b[k] += force * touch->given * touch->now[k];
			}
			paid += touch->area * touch->owes * touch->given;
			all += force * touch->given;
			if (force > pressed)
			{
				pressed = force;
				cell = touch->a.on.cell.cell;
			}
			touch->given = 0.0;
		}
		if (way == NULL || !(all > 0.0) || !_lrg_soft_factor (a, l, 3))
			continue;
		_lrg_soft_solve (l, 3, b, 1);
		if (!turn_back (self, cell, b, step))
			continue;
		size = soft_length (step);
		if (!(size > 1e-9))
			continue;
		if (way->age->len == 1u)
		{
			if (!make_room (self))
				continue;
			if (self->ways == NULL)
				self->ways = g_ptr_array_new_with_free_func (free_way);
			g_ptr_array_add (self->ways, steal_try (self, way));
		}
		/* what it was pushed back with beyond what the material bears */
		way->owes = MAX (way->owes - paid, 0.0);
		/* where it stops there is nothing left to go through */
		{
			const guint    n = way->age->len;
			const gdouble *last = &g_array_index (way->at, gdouble, 3u * (n - 1u));
			const gdouble  turns = MIN (size / way->radius, 1.0), age = 0.0;
			gdouble        next[3], from[3] = { 0.0, 0.0, 0.0 };

			/* Where there is nothing before it any more it goes no further that way: over a table the
			 * end of its hole was below that, and the ball slid out through the side. */
			size = soft_dot (step, way->way) - way->ahead - 0.1 * way->radius;
			for (k = 0; k < 3 && size > 0.0; k++)
				step[k] -= size * way->way[k];
			size = MAX (soft_length (step), 1e-12);
			for (k = 0; k < 3; k++)
			{
				next[k] = last[k] + step[k];
				/* its front looks where it goes, but does not turn at once */
				way->way[k] = (1.0 - turns) * way->way[k] + turns * step[k] / size;
				if (n >= 2u)
					from[k] = last[k] - last[(gint) k - 3];
			}
			size = soft_length (way->way);
			for (k = 0; k < 3; k++)
				way->way[k] = size > 0.1 ? way->way[k] / size : step[k] / soft_length (step);
			/* a slow one leaves a place at every eighth of itself, not at every substep */
			if ((n >= 2u && soft_length (from) < 0.125 * way->radius) || n >= MOST_PLACES)
				memcpy (&g_array_index (way->at, gdouble, 3u * (n - 1u)), next, sizeof next);
			else
			{
				g_array_append_vals (way->at, next, 3);
				g_array_append_val (way->age, age);
			}
		}
		way->moved = TRUE;
		way->went += soft_length (step);
		place_front (self, way);
		for (m = i; m < j; m++)
		{
			SoftTouch *touch = &g_array_index (self->touches, SoftTouch, m);

			if (touch->front)
				_lrg_soft_way_set_touch (way, (guint) touch->key & 0xffu, touch);
		}
	}
}

/* It is gone.  When there was nothing before it any more it went out there, and that is a hole too. */
static void
finish_way (SoftWay *way)
{
	way->done = way->moved = TRUE;
	if (way->ahead < 0.5 * way->radius && way->age->len > 1u && way->age->len < MOST_PLACES)
	{
		const gdouble *end = &g_array_index (way->at, gdouble, way->at->len - 3u);
		const gdouble  age = 0.0;
		gdouble        out[3];
		guint          k;

		for (k = 0; k < 3; k++)
			out[k] = end[k] + (way->ahead + 2.0 * way->radius) * way->way[k];
		g_array_append_vals (way->at, out, 3);
		g_array_append_val (way->age, age);
	}
}

/* After a frame: what the ways are now, and what is seen of them. */
void
_lrg_soft_body_tear (LrgSoftBody *self,
                     gdouble      dt)
{
	gboolean another = FALSE, closing = FALSE;
	guint    i, k, w;

	/* what did not get in is asked again when it comes again */
	for (w = self->tries != NULL ? self->tries->len : 0; w > 0; w--)
		if (((SoftWay *) g_ptr_array_index (self->tries, w - 1u))->idle++ > 0)
			g_ptr_array_remove_index (self->tries, w - 1u);
	for (w = 0; self->ways != NULL && w < self->ways->len; w++)
	{
		SoftWay       *way = g_ptr_array_index (self->ways, w);
		const gdouble *end;

		if (!way->done && way->idle > 0 && !way->near)
			/* it is out and away */
			finish_way (way);
		way->near = FALSE;
		end = &g_array_index (way->at, gdouble, way->at->len - 3u);
		another = another || way->moved;
		way->moved = FALSE;
		way->alone = way->idle > 0 ? way->alone + dt : 0.0;
		way->stands = way->went > CRAWLS * dt ? 0.0 : way->stands + dt;
		way->went = 0.0;
		if (!way->done && way->idle++ > FORGETS)
		{
			/* it is out, or was taken away */
			way->done = TRUE;
			another = TRUE;
		}
		for (i = 0; i < way->age->len; i++)
		{
			gdouble *age = &g_array_index (way->age, gdouble, i);
			gdouble  off[3];

			for (k = 0; k < 3; k++)
				off[k] = g_array_index (way->at, gdouble, 3 * i + k) - end[k];
			/* round the thing itself it is as wide as that */
			if (!way->done && way->ahead > 0.0 && soft_length (off) < way->radius)
				continue;
			if (*age < 6.0 * CLOSES)
			{
				*age += dt;
				closing = TRUE;
			}
		}
	}
	if (another)
	{
		mark_skin (self);
		weaken (self);
	}
	if (another || closing)
		_lrg_soft_body_open (self);
}

/* ==== the mesh ==== */

static guint
add_corner (Shape         *shape,
            const gdouble *p)
{
	g_array_append_vals (shape->points, p, 3);
	return shape->points->len / 3u - 1u;
}

/* m from the side of the nearest channel, below 0 within it */
static gdouble
find_clear (const LrgSoftBody *self,
            const gdouble     *p)
{
	gdouble least = G_MAXDOUBLE;
	guint   w;

	for (w = 0; w < self->ways->len; w++)
	{
		const SoftWay *way = g_ptr_array_index (self->ways, w);
		gdouble        along;
		const gdouble  off = find_off (way, p, &along);

		least = MIN (least, off - find_width (way, along));
	}
	return least;
}

typedef gdouble (*Keeps) (const LrgSoftBody *self, const gdouble *p);

/* what of a triangle is where @keeps is above 0 */
static void
clip (const LrgSoftBody *self,
      Shape             *shape,
      const guint       *t,
      Keeps              keeps)
{
	gdouble value[3], corner[3][3];
	guint   out[4], n = 0, i, k;

	for (i = 0; i < 3; i++)
	{
		memcpy (corner[i], &g_array_index (shape->points, gdouble, 3 * t[i]), sizeof corner[i]);
		value[i] = keeps (self, corner[i]);
	}
	if (value[0] <= 0.0 && value[1] <= 0.0 && value[2] <= 0.0)
		return;
	for (i = 0; i < 3; i++)
	{
		const guint j = (i + 1u) % 3u;

		if (value[i] > 0.0)
			out[n++] = t[i];
		if ((value[i] > 0.0) != (value[j] > 0.0))
		{
			gdouble low = value[i] > 0.0 ? 0.0 : 1.0, high = 1.0 - low, p[3];
			guint   round;

			/* where it is 0 between the two */
			for (round = 0; round < 12u; round++)
			{
				const gdouble half = 0.5 * (low + high);

				for (k = 0; k < 3; k++)
					p[k] = corner[i][k] + half * (corner[j][k] - corner[i][k]);
				if (keeps (self, p) > 0.0)
					low = half;
				else
					high = half;
			}
			out[n++] = add_corner (shape, p);
		}
	}
	for (i = 1; i + 1u < n; i++)
	{
		const guint one[3] = { out[0], out[i], out[i + 1u] };

		g_array_append_vals (shape->triangles, one, 3);
	}
}

/* in four, until it is fine enough beside a hole */
static void
split (const LrgSoftBody *self,
       Shape             *shape,
       const guint       *t,
       guint              more)
{
	gdouble p[3][3], middle[3], longest = 0.0, near = G_MAXDOUBLE, fine = G_MAXDOUBLE;
	guint   i, k, w, half[3];

	for (i = 0; i < 3; i++)
		memcpy (p[i], &g_array_index (shape->points, gdouble, 3 * t[i]), sizeof p[i]);
	for (i = 0; i < 3; i++)
	{
		gdouble side[3];

		for (k = 0; k < 3; k++)
		{
			side[k] = p[(i + 1u) % 3u][k] - p[i][k];
			middle[k] = (p[0][k] + p[1][k] + p[2][k]) / 3.0;
		}
		longest = MAX (longest, soft_length (side));
	}
	for (w = 0; w < self->ways->len; w++)
	{
		const SoftWay *way = g_ptr_array_index (self->ways, w);
		gdouble        along;
		const gdouble  off = find_off (way, middle, &along) - way->radius;

		if (off < near)
		{
			near = off;
			fine = 0.3 * way->radius;
		}
	}
	if (near > longest)
	{
		g_array_append_vals (shape->triangles, t, 3);
		return;
	}
	if (more == 0 || longest <= fine)
	{
		clip (self, shape, t, find_clear);
		return;
	}
	for (i = 0; i < 3; i++)
	{
		gdouble q[3];

		for (k = 0; k < 3; k++)
			q[k] = 0.5 * (p[i][k] + p[(i + 1u) % 3u][k]);
		half[i] = add_corner (shape, q);
	}
	{
		const guint parts[4][3] = { { t[0], half[0], half[2] }, { half[0], t[1], half[1] }, { half[2], half[1], t[2] }, { half[0], half[1], half[2] } };

		for (i = 0; i < 4; i++)
			split (self, shape, parts[i], more - 1u);
	}
}

/* the side of a channel: rings along its line, with a round end */
static void
line_channel (const LrgSoftBody *self,
              Shape             *shape,
              const SoftWay     *way)
{
	const guint    n = way->at->len / 3u;
	const gdouble *at = (const gdouble *) (gconstpointer) way->at->data;
	gdouble        side[3], way_on[3] = { way->way[0], way->way[1], way->way[2] };
	guint          before = 0, first = 0, i, k, r, e;
	const guint    caps = 5u;

	if (n < 2u)
		return;
	for (i = 1; i < n; i++)
	{
		gdouble d[3] = { at[3 * i] - at[0], at[3 * i + 1] - at[1], at[3 * i + 2] - at[2] };

		if (soft_length (d) > 1e-6 || i + 1u == n)
		{
			const gdouble size = MAX (soft_length (d), 1e-12);

			for (k = 0; k < 3; k++)
				way_on[k] = d[k] / size;
			break;
		}
	}
	{
		gdouble any[3] = { 0.0, 0.0, 0.0 }, size;

		any[fabs (way_on[0]) < 0.6 ? 0 : 1] = 1.0;
		soft_cross (way_on, any, side);
		size = soft_length (side);
		for (k = 0; k < 3; k++)
			side[k] /= size;
	}
	/* rings of the first end, of the line and of the last end */
	for (i = 0; i < n + 2u * caps; i++)
	{
		const guint   j = i < caps ? 0 : MIN (i - caps, n - 1u);
		const gdouble wide = find_width (way, j);
		gdouble       tilt = 0.0, up[3], size;

		if (i < caps)
			tilt = -0.5 * G_PI * (1.0 - (i + 0.02) / caps);
		else if (i >= n + caps)
			tilt = 0.5 * G_PI * (i - n - caps + 0.98) / caps;
		else if (j > 0)
		{
			gdouble d[3];

			for (k = 0; k < 3; k++)
				d[k] = at[3 * j + k] - at[3 * (j - 1u) + k];
			size = soft_length (d);
			for (k = 0; k < 3 && size > 1e-9; k++)
				way_on[k] = d[k] / size;
		}
		/* its side goes along without turning */
		size = soft_dot (side, way_on);
		for (k = 0; k < 3; k++)
			side[k] -= size * way_on[k];
		size = MAX (soft_length (side), 1e-9);
		for (k = 0; k < 3; k++)
			side[k] /= size;
		soft_cross (way_on, side, up);
		first = shape->points->len / 3u;
		for (r = 0; r < ROUND; r++)
		{
			const gdouble turn = 2.0 * G_PI * r / ROUND;
			gdouble       p[3];

			for (k = 0; k < 3; k++)
				p[k] = at[3 * j + k] + wide * (lrg_det_cos (tilt) * (lrg_det_cos (turn) * side[k] + lrg_det_sin (turn) * up[k]) + lrg_det_sin (tilt) * way_on[k]);
			(void) add_corner (shape, p);
		}
		for (r = 0; r < ROUND && i > 0; r++)
		{
			const guint a = before + r, b = before + (r + 1u) % ROUND, c = first + r, d = first + (r + 1u) % ROUND;
			const guint two[2][3] = { { a, b, c }, { b, d, c } };

			for (e = 0; e < 2; e++)
				clip (self, shape, two[e], _lrg_soft_body_get_inside);
		}
		before = first;
	}
}

/* The mesh as it was made, with holes in it. */
void
_lrg_soft_body_open (LrgSoftBody *self)
{
	Shape       shape = { g_array_new (FALSE, FALSE, sizeof (gdouble)), g_array_new (FALSE, FALSE, sizeof (guint)) };
	g_autofree guint *kept = NULL;
	guint       i, c, k, w, n = 0;

	if (self->whole_points == NULL)
	{
		/* once: what it was before */
		self->whole_n = self->n_vertices;
		self->whole_t = self->n_triangles;
		self->whole_points = g_new0 (gdouble, 3 * self->n_vertices);
		self->whole_triangles = g_memdup2 (self->triangles, 3 * self->n_triangles * sizeof (guint));
		for (i = 0; i < self->n_vertices; i++)
			for (c = 0; c < 8; c++)
				for (k = 0; k < 3; k++)
					self->whole_points[3 * i + k] += self->shares[8 * i + c] * self->rest[3 * self->cells[8 * self->in_cell[i] + c] + k];
	}
	g_array_append_vals (shape.points, self->whole_points, 3 * self->whole_n);
	for (i = 0; i < self->whole_t; i++)
		split (self, &shape, self->whole_triangles + 3 * i, 5);
	for (w = 0; w < self->ways->len; w++)
		line_channel (self, &shape, g_ptr_array_index (self->ways, w));
	/* only corners that are used */
	kept = g_new (guint, shape.points->len / 3u);
	memset (kept, 0xff, shape.points->len / 3u * sizeof *kept);
	for (i = 0; i < shape.triangles->len; i++)
	{
		guint *corner = &g_array_index (shape.triangles, guint, i);

		if (kept[*corner] == G_MAXUINT)
			kept[*corner] = n++;
		*corner = kept[*corner];
	}
	self->n_vertices = n;
	self->n_triangles = shape.triangles->len / 3u;
	g_free (self->triangles);
	self->triangles = g_memdup2 (shape.triangles->data, shape.triangles->len * sizeof (guint));
	g_free (self->in_cell);
	self->in_cell = g_new (guint, MAX (n, 1u));
	g_free (self->shares);
	self->shares = g_new (gfloat, 8 * MAX (n, 1u));
	for (i = 0; i < shape.points->len / 3u; i++)
		if (kept[i] != G_MAXUINT)
			self->in_cell[kept[i]] = _lrg_soft_body_find_cell (self, &g_array_index (shape.points, gdouble, 3 * i), self->shares + 8 * kept[i]);
	g_free (self->out_x);
	g_free (self->out_v);
	g_free (self->out_n);
	self->out_x = g_new0 (gfloat, 3 * MAX (n, 1u));
	self->out_v = g_new0 (gfloat, 3 * MAX (n, 1u));
	self->out_n = g_new0 (gfloat, 3 * MAX (n, 1u));
	self->told = FALSE;
	self->shapes++;
	g_array_unref (shape.points);
	g_array_unref (shape.triangles);
}

/* ==== saving ==== */

void
_lrg_soft_body_save_ways (LrgSoftBody    *self,
                          LrgStateBuffer *buffer)
{
	guint i;

	lrg_state_buffer_write_uint32 (buffer, self->ways->len);
	for (i = 0; i < self->ways->len; i++)
	{
		const SoftWay *way = g_ptr_array_index (self->ways, i);

		lrg_state_buffer_write_uint32 (buffer, way->age->len);
		/* something may still be in it: who, is known by where that lies */
		lrg_state_buffer_write_boolean (buffer, !way->done);
		_lrg_soft_write (buffer, &way->radius, 1);
		_lrg_soft_write (buffer, &way->owes, 1);
		_lrg_soft_write (buffer, &way->pays, 1);
		_lrg_soft_write (buffer, &way->speed, 1);
		_lrg_soft_write (buffer, &way->stands, 1);
		_lrg_soft_write (buffer, way->way, 3);
		_lrg_soft_write (buffer, (const gdouble *) (gconstpointer) way->at->data, way->at->len);
		_lrg_soft_write (buffer, (const gdouble *) (gconstpointer) way->age->data, way->age->len);
	}
}

/* NULL: nonsense */
GPtrArray *
_lrg_soft_body_read_ways (LrgStateBuffer *buffer)
{
	g_autoptr(GPtrArray) ways = g_ptr_array_new_with_free_func (free_way);
	guint                n, i;

	if (lrg_state_buffer_get_remaining (buffer) < 4u || (n = lrg_state_buffer_read_uint32 (buffer)) > MOST_WAYS)
		return NULL;
	for (i = 0; i < n; i++)
	{
		SoftWay *way = g_new0 (SoftWay, 1);
		guint    places, k;

		way->at = g_array_new (FALSE, FALSE, sizeof (gdouble));
		way->age = g_array_new (FALSE, FALSE, sizeof (gdouble));
		g_ptr_array_add (ways, way);
		if (lrg_state_buffer_get_remaining (buffer) < 5u || (places = lrg_state_buffer_read_uint32 (buffer)) < 1u || places > MOST_PLACES)
			return NULL;
		way->done = !lrg_state_buffer_read_boolean (buffer);
		g_array_set_size (way->at, 3 * places);
		g_array_set_size (way->age, places);
		if (!_lrg_soft_read (buffer, &way->radius, 1) || !(way->radius > 0.0) || way->radius > 100.0 || !_lrg_soft_read (buffer, &way->owes, 1) || way->owes < 0.0 ||
		    !_lrg_soft_read (buffer, &way->pays, 1) || way->pays < 0.0 || !_lrg_soft_read (buffer, &way->speed, 1) || way->speed < 0.0 ||
		    !_lrg_soft_read (buffer, &way->stands, 1) || way->stands < 0.0 || !_lrg_soft_read (buffer, way->way, 3) ||
		    !_lrg_soft_read (buffer, (gdouble *) (gpointer) way->at->data, 3 * places) || !_lrg_soft_read (buffer, (gdouble *) (gpointer) way->age->data, places))
			return NULL;
		for (k = 0; k < places; k++)
			if (g_array_index (way->age, gdouble, k) < 0.0)
				return NULL;
		/* who made it has another number now: whoever lies at its end claims it */
		way->who = G_MAXUINT;
		way->n_front = way->done ? 0u : SOFT_FRONT;
	}
	return g_steal_pointer (&ways);
}

void
_lrg_soft_body_take_ways (LrgSoftBody *self,
                          GPtrArray   *ways)
{
	const gboolean had = self->ways != NULL && self->ways->len > 0;
	guint          i;

	g_clear_pointer (&self->ways, g_ptr_array_unref);
	g_clear_pointer (&self->tries, g_ptr_array_unref);
	self->ways = ways;
	if (!had && (ways == NULL || ways->len == 0))
		return;
	if (self->ways == NULL)
		self->ways = g_ptr_array_new_with_free_func (free_way);
	for (i = 0; i < self->ways->len; i++)
		if (!((const SoftWay *) g_ptr_array_index (self->ways, i))->done)
			place_front (self, g_ptr_array_index (self->ways, i));
	mark_skin (self);
	weaken (self);
	_lrg_soft_body_open (self);
}

/* ==== for everybody ==== */

void
lrg_soft_body_set_tearing (LrgSoftBody *self,
                           gdouble      factor)
{
	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_return_if_fail (isfinite (factor) && factor >= 0.0);
	self->tearing = factor;
}

gdouble
lrg_soft_body_get_tearing (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	return self->tearing;
}

gdouble
lrg_soft_body_get_bearing (LrgSoftBody *self,
                           gdouble      radius,
                           gdouble      speed,
                           gboolean     inside)
{
	gdouble bears;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), INFINITY);
	bears = _lrg_soft_body_bears (self, radius, MAX (speed, 0.0), inside);
	return bears < G_MAXDOUBLE ? bears : INFINITY;
}

guint
lrg_soft_body_get_n_channels (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0);
	return self->ways != NULL ? self->ways->len : 0;
}

gboolean
lrg_soft_body_get_channel (LrgSoftBody *self,
                           guint        index,
                           gdouble     *out_length,
                           gdouble     *out_radius,
                           gboolean    *out_through)
{
	const SoftWay *way;
	gdouble        length = 0.0, before[3] = { 0.0, 0.0, 0.0 };
	gboolean       was_in = FALSE, through = FALSE;
	guint          i, j, k;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (self->ways == NULL || index >= self->ways->len)
		return FALSE;
	way = g_ptr_array_index (self->ways, index);
	/* what of the line of its front is within */
	for (i = 0; i < way->age->len; i++)
	{
		const gdouble *at = &g_array_index (way->at, gdouble, 3 * i);
		gdouble        d[3], front[3];

		for (k = 0; k < 3; k++)
		{
			const gdouble *next = i + 1u < way->age->len ? at + 3 : at, *last = i + 1u < way->age->len ? at : at - (i > 0 ? 3 : 0);

			d[k] = next[k] - last[k];
		}
		for (k = 0; k < 3; k++)
			front[k] = at[k] + way->radius * d[k] / MAX (soft_length (d), 1e-12);
		for (j = 1; i > 0 && j <= 8u; j++)
		{
			gdouble    p[3], step = 0.0;
			gboolean   in;

			for (k = 0; k < 3; k++)
			{
				p[k] = before[k] + (front[k] - before[k]) * j / 8.0;
				step += (front[k] - before[k]) * (front[k] - before[k]);
			}
			in = _lrg_soft_body_get_inside (self, p) > 0.0;
			if (in)
				length += sqrt (step) / 8.0;
			else if (was_in)
				through = TRUE;
			was_in = in || was_in;
		}
		memcpy (before, front, sizeof before);
	}
	if (out_length != NULL)
		*out_length = length;
	if (out_radius != NULL)
		*out_radius = find_width (way, 0.0);
	if (out_through != NULL)
		*out_through = through;
	return TRUE;
}

void
lrg_soft_body_close_channels (LrgSoftBody *self)
{
	guint c;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	g_clear_pointer (&self->tries, g_ptr_array_unref);
	if (self->ways == NULL || self->ways->len == 0)
		return;
	g_ptr_array_set_size (self->ways, 0);
	mark_skin (self);
	for (c = 0; c < self->n_cells; c++)
		self->fill[c] = MAX (self->solid[c], 0.02f);
	_lrg_soft_body_open (self);
	_lrg_soft_thing_look (LRG_SOFT_THING (self))->kind->wake (LRG_SOFT_THING (self));
}
