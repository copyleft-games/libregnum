/* lrg-air-snapshot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSnapshot: reading the grid.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"

G_DEFINE_BOXED_TYPE (LrgAirCell, lrg_air_cell, lrg_air_cell_copy, lrg_air_cell_free)
G_DEFINE_BOXED_TYPE (LrgAirRoom, lrg_air_room, lrg_air_room_copy, lrg_air_room_free)
G_DEFINE_BOXED_TYPE (LrgAirOpening, lrg_air_opening, lrg_air_opening_copy, lrg_air_opening_free)
G_DEFINE_BOXED_TYPE (LrgAirHit, lrg_air_hit, lrg_air_hit_copy, lrg_air_hit_free)
G_DEFINE_BOXED_TYPE (LrgAirSnapshot, lrg_air_snapshot, lrg_air_snapshot_ref, lrg_air_snapshot_unref)

LrgAirCell *
lrg_air_cell_copy (const LrgAirCell *cell)
{
	return g_memdup2 (cell, sizeof *cell);
}

void
lrg_air_cell_free (LrgAirCell *cell)
{
	g_free (cell);
}

LrgAirRoom *
lrg_air_room_copy (const LrgAirRoom *room)
{
	return g_memdup2 (room, sizeof *room);
}

void
lrg_air_room_free (LrgAirRoom *room)
{
	g_free (room);
}

LrgAirOpening *
lrg_air_opening_copy (const LrgAirOpening *opening)
{
	return g_memdup2 (opening, sizeof *opening);
}

void
lrg_air_opening_free (LrgAirOpening *opening)
{
	g_free (opening);
}

LrgAirHit *
lrg_air_hit_copy (const LrgAirHit *hit)
{
	return g_memdup2 (hit, sizeof *hit);
}

void
lrg_air_hit_free (LrgAirHit *hit)
{
	g_free (hit);
}

/* ==========================================================================
 * Shared parts
 * ========================================================================== */

/* These are made once and never go away. */
#define SHARED_PART(type, name, extra, fill) \
	type * \
	name (void) \
	{ \
		static type *part = NULL; \
		\
		if (g_once_init_enter_pointer (&part)) \
		{ \
			type *p = g_atomic_rc_box_alloc0 (sizeof (type) + (extra)); \
			\
			fill; \
			g_once_init_leave_pointer (&part, p); \
		} \
		return part; \
	}

SHARED_PART (AirFine, _lrg_air_fine_open, 0, (void) p)
SHARED_PART (AirFine, _lrg_air_fine_solid, 0,
             memset (p->flags, AIR_SOLID | AIR_BLOCKED (0) | AIR_BLOCKED (1) | AIR_BLOCKED (2), sizeof p->flags))
SHARED_PART (AirCoarse, _lrg_air_coarse_open, 0,
             {
	             guint i;

	             for (i = 0; i < AIR_N1 + AIR_N2; i++)
	             {
		             p->cells[i].volume = (guint16) AIR_UNIT;
		             p->cells[i].face[0] = p->cells[i].face[1] = p->cells[i].face[2] = (guint16) AIR_UNIT;
	             }
             })
SHARED_PART (AirCoarse, _lrg_air_coarse_solid, 0, (void) p)

static void
clear_share (gpointer data)
{
	g_clear_pointer (&((AirRoomShare *) data)->walls, g_array_unref);
}

void
_lrg_air_rooms_clear (gpointer rooms)
{
	AirRooms *self = rooms;

	g_clear_pointer (&self->labels, g_free);
	_lrg_air_rooms_drop_counts (self);
}

void
_lrg_air_rooms_drop_counts (AirRooms *self)
{
	guint i;

	for (i = 0; self->shares != NULL && i < self->shares->len; i++)
		clear_share (&g_array_index (self->shares, AirRoomShare, i));
	g_clear_pointer (&self->shares, g_array_unref);
	g_clear_pointer (&self->faces, g_array_unref);
	g_clear_pointer (&self->walls, g_array_unref);
}

const AirLink *
_lrg_air_fine_find (const AirFine *fine,
                    guint          point,
                    guint          axis)
{
	guint row = point / AIR_B;
	guint i;

	for (i = fine->row[row]; i < fine->row[row + 1u]; i++)
		if (fine->links[i].point == point && fine->links[i].axis == axis)
			return &fine->links[i];
	return NULL;
}

void
_lrg_air_normal_encode (const gfloat *n,
                        gint8        *out)
{
	gfloat sum = fabsf (n[0]) + fabsf (n[1]) + fabsf (n[2]);
	gfloat u = sum > 0.0f ? n[0] / sum : 0.0f;
	gfloat v = sum > 0.0f ? n[1] / sum : 0.0f;

	if (n[2] < 0.0f)
	{
		gfloat a = (1.0f - fabsf (v)) * (u >= 0.0f ? 1.0f : -1.0f);
		gfloat b = (1.0f - fabsf (u)) * (v >= 0.0f ? 1.0f : -1.0f);

		u = a;
		v = b;
	}
	out[0] = (gint8) lrintf (u * 127.0f);
	out[1] = (gint8) lrintf (v * 127.0f);
}

void
_lrg_air_normal_decode (const gint8 *in,
                        gfloat      *out)
{
	gfloat u = (gfloat) in[0] / 127.0f;
	gfloat v = (gfloat) in[1] / 127.0f;
	gfloat length;

	out[2] = 1.0f - fabsf (u) - fabsf (v);
	if (out[2] < 0.0f)
	{
		gfloat a = (1.0f - fabsf (v)) * (u >= 0.0f ? 1.0f : -1.0f);

		v = (1.0f - fabsf (u)) * (v >= 0.0f ? 1.0f : -1.0f);
		u = a;
	}
	out[0] = u;
	out[1] = v;
	length = sqrtf (u * u + v * v + out[2] * out[2]);
	out[0] /= length;
	out[1] /= length;
	out[2] /= length;
}

/* ==========================================================================
 * The snapshot
 * ========================================================================== */

AirPage *
_lrg_air_page_new (void)
{
	AirPage *page = g_atomic_rc_box_new0 (AirPage);
	guint    i;

	for (i = 0; i < AIR_PAGE; i++)
	{
		page->fine[i] = g_atomic_rc_box_acquire (_lrg_air_fine_open ());
		page->coarse[i] = g_atomic_rc_box_acquire (_lrg_air_coarse_open ());
	}
	return page;
}

static void
page_clear (gpointer data)
{
	AirPage *self = data;
	guint    i;

	for (i = 0; i < AIR_PAGE; i++)
	{
		g_atomic_rc_box_release (self->fine[i]);
		g_atomic_rc_box_release (self->coarse[i]);
		if (self->rooms[i] != NULL)
			g_atomic_rc_box_release_full (self->rooms[i], _lrg_air_rooms_clear);
	}
	_lrg_air_page_forget (self);
}

/* Drops what the bricks add up to. */
void
_lrg_air_page_forget (AirPage *page)
{
	guint i;

	for (i = 0; page->shares != NULL && i < page->shares->len; i++)
		clear_share (&g_array_index (page->shares, AirRoomShare, i));
	g_clear_pointer (&page->shares, g_array_unref);
	g_clear_pointer (&page->faces, g_array_unref);
	g_clear_pointer (&page->walls, g_array_unref);
}

AirPage *
_lrg_air_page_edit (LrgAirSnapshot *snap,
                    gsize           brick)
{
	AirPage **at = &snap->pages[brick / AIR_PAGE];
	AirPage  *page;
	guint     i;

	if ((*at)->serial == snap->serial)
		return *at;
	page = g_atomic_rc_box_new0 (AirPage);
	*page = **at;
	page->serial = snap->serial;
	page->shares = NULL;
	page->faces = NULL;
	page->walls = NULL;
	for (i = 0; i < AIR_PAGE; i++)
	{
		(void) g_atomic_rc_box_acquire (page->fine[i]);
		(void) g_atomic_rc_box_acquire (page->coarse[i]);
		if (page->rooms[i] != NULL)
			(void) g_atomic_rc_box_acquire (page->rooms[i]);
	}
	g_atomic_rc_box_release_full (*at, page_clear);
	*at = page;
	return page;
}

guint64
_lrg_air_snapshot_next_number (void)
{
	static gsize last = 0;

	/* grids are worked on by threads of their own */
	return (guint64) (gsize) g_atomic_pointer_add (&last, 1) + 1u;
}

guint64
_lrg_air_snapshot_get_number (const LrgAirSnapshot *self)
{
	return self->number;
}

LrgAirSnapshot *
_lrg_air_snapshot_fork (const LrgAirSnapshot *from)
{
	LrgAirSnapshot *self = g_atomic_rc_box_new0 (LrgAirSnapshot);
	gsize           n = air_n_pages (from->n);
	gsize           i;

	*self = *from;
	self->number = _lrg_air_snapshot_next_number ();
	self->pages = g_new (AirPage *, n);
	for (i = 0; i < n; i++)
		self->pages[i] = g_atomic_rc_box_acquire (from->pages[i]);
	self->room_table = NULL;
	self->openings = NULL;
	self->walls = NULL;
	self->materials = NULL;
	return self;
}

LrgAirSnapshot *
lrg_air_snapshot_ref (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_atomic_rc_box_acquire (self);
}

static void
snapshot_clear (gpointer data)
{
	LrgAirSnapshot *self = data;
	gsize           n = air_n_pages (self->n);
	gsize           i;

	for (i = 0; i < n; i++)
		g_atomic_rc_box_release_full (self->pages[i], page_clear);
	g_free (self->pages);
	g_clear_pointer (&self->room_table, g_array_unref);
	g_clear_pointer (&self->openings, g_array_unref);
	g_clear_pointer (&self->walls, g_array_unref);
	g_clear_pointer (&self->materials, g_ptr_array_unref);
}

void
lrg_air_snapshot_unref (LrgAirSnapshot *self)
{
	g_return_if_fail (self != NULL);
	g_atomic_rc_box_release_full (self, snapshot_clear);
}

guint64
lrg_air_snapshot_get_serial (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->serial;
}

gboolean
lrg_air_snapshot_get_changed_box (LrgAirSnapshot *self,
                                  guint64         serial,
                                  gfloat         *out_min,
                                  gfloat         *out_max)
{
	gfloat   edge;
	gboolean any = FALSE;
	gsize    n;
	gsize    i;
	guint    k;

	g_return_val_if_fail (self != NULL && out_min != NULL && out_max != NULL, FALSE);

	edge = self->cell * (gfloat) AIR_B;
	n = air_n_bricks (self->n);
	for (k = 0; k < 3; k++)
		out_min[k] = out_max[k] = self->origin[k];
	if (serial >= self->serial)
		return FALSE;
	for (i = 0; i < n; i++)
	{
		const AirPage *page = self->pages[i / AIR_PAGE];
		gint           c[3];

		if (page->newest <= serial)
		{
			i += AIR_PAGE - 1u;     /* i is the first of a page here */
			continue;
		}
		if (page->changed[i % AIR_PAGE] <= serial)
			continue;
		c[0] = (gint) (i % (gsize) self->n[0]);
		c[1] = (gint) (i / (gsize) self->n[0] % (gsize) self->n[1]);
		c[2] = (gint) (i / (gsize) self->n[0] / (gsize) self->n[1]);
		for (k = 0; k < 3; k++)
		{
			gfloat lo = self->origin[k] + edge * (gfloat) c[k];

			out_min[k] = any ? MIN (out_min[k], lo) : lo;
			out_max[k] = any ? MAX (out_max[k], lo + edge) : lo + edge;
		}
		any = TRUE;
	}
	return any;
}

void
lrg_air_snapshot_get_origin (LrgAirSnapshot *self,
                             gfloat         *out)
{
	g_return_if_fail (self != NULL && out != NULL);
	memcpy (out, self->origin, sizeof self->origin);
}

gfloat
lrg_air_snapshot_get_cell_size (LrgAirSnapshot *self,
                                guint           level)
{
	g_return_val_if_fail (self != NULL && level < LRG_AIR_N_LEVELS, 0.0f);
	return self->cell * (gfloat) (1u << level);
}

void
lrg_air_snapshot_get_n_cells (LrgAirSnapshot *self,
                              guint           level,
                              guint          *out)
{
	guint k;

	g_return_if_fail (self != NULL && level < LRG_AIR_N_LEVELS && out != NULL);
	for (k = 0; k < 3; k++)
		out[k] = (guint) self->n[k] * ((guint) AIR_B >> level);
}

LrgAirSides
lrg_air_snapshot_get_open_sides (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, LRG_AIR_SIDE_NONE);
	return self->sides;
}

/* A point of level 0 and the ways from it as a cell. */
static void
fine_cell (LrgAirSnapshot *self,
           const gint     *p,
           const gint     *b,
           LrgAirCell     *out)
{
	const AirFine *fine = air_fine (self, air_brick_index (self->n, b[0], b[1], b[2]));
	guint          point = (guint) (p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B)));
	gfloat         extent = 0.0f;
	gfloat         area[2] = { 0.0f, 0.0f };
	guint          k;

	if (fine->flags[point] & AIR_SOLID)
		return;
	for (k = 0; k < 3; k++)
	{
		const AirLink *link;
		gfloat         n[3];
		guint          side;

		out->face[k] = fine->flags[point] & AIR_BLOCKED (k) ? 0.0f : 1.0f;
		if (p[k] == self->n[k] * AIR_B - 1 && !(self->sides & (LRG_AIR_SIDE_X_MAX << (2u * k))))
			out->face[k] = 0.0f;
		/* the surface ahead, then the one behind */
		for (side = 0; side < 2; side++)
		{
			guint  mat;
			gfloat t;

			if (side == 0)
				link = fine->flags[point] & AIR_BLOCKED (k) ? _lrg_air_fine_find (fine, point, k) : NULL;
			else
			{
				gint           q[3] = { p[0], p[1], p[2] };
				const AirFine *other;
				guint          at;

				if (--q[k] < 0)
					continue;
				other = air_fine (self, air_brick_index (self->n, q[0] / AIR_B, q[1] / AIR_B, q[2] / AIR_B));
				at = (guint) (q[0] % AIR_B + AIR_B * (q[1] % AIR_B + AIR_B * (q[2] % AIR_B)));
				link = other->flags[at] & AIR_BLOCKED (k) ? _lrg_air_fine_find (other, at, k) : NULL;
			}
			if (link == NULL)
				continue;
			mat = side == 0 ? link->near_mat : link->far_mat;
			t = (gfloat) (side == 0 ? link->near_t : link->far_t) / 255.0f;
			_lrg_air_normal_decode (link->normal, n);
			extent += (t - 0.5f) * n[k] * n[k];
			if (out->material == 0 || out->material == mat)
			{
				out->material = mat;
				area[0] += fabsf (n[k]);
			}
			else
			{
				out->material2 = mat;
				area[1] += fabsf (n[k]);
			}
		}
	}
	out->volume = CLAMP (1.0f + extent, 0.1f, 2.0f);
	out->wall_area = area[0] + area[1];
	out->share = out->wall_area > 0.0f ? area[0] / out->wall_area : 0.0f;
}

gboolean
lrg_air_snapshot_get_cell (LrgAirSnapshot *self,
                           guint           level,
                           gint            x,
                           gint            y,
                           gint            z,
                           LrgAirCell     *out)
{
	const AirCoarseCell *cell;
	const AirRooms      *rooms;
	gint                 p[3];
	gint                 b[3];
	gint                 edge;
	gsize                brick;
	guint                k;

	g_return_val_if_fail (self != NULL && level < LRG_AIR_N_LEVELS && out != NULL, FALSE);

	p[0] = x;
	p[1] = y;
	p[2] = z;
	memset (out, 0, sizeof *out);
	edge = AIR_B >> level;
	for (k = 0; k < 3; k++)
	{
		if (p[k] < 0 || p[k] >= self->n[k] * edge)
			return FALSE;
		b[k] = p[k] / edge;
	}
	brick = air_brick_index (self->n, b[0], b[1], b[2]);
	rooms = air_rooms (self, brick);
	if (level == 0)
	{
		fine_cell (self, p, b, out);
		if (rooms != NULL && out->volume > 0.0f)
			out->room = air_label (rooms, (p[0] % AIR_B) / 2 + AIR_L1 * ((p[1] % AIR_B) / 2 + AIR_L1 * ((p[2] % AIR_B) / 2)));
		return TRUE;
	}
	cell = &air_coarse (self, brick)->cells[(level == 1 ? 0 : AIR_N1) + p[0] % edge + edge * (p[1] % edge + edge * (p[2] % edge))];
	out->volume = (gfloat) cell->volume / AIR_UNIT;
	for (k = 0; k < 3; k++)
	{
		out->face[k] = (gfloat) cell->face[k] / AIR_UNIT;
		if (p[k] == self->n[k] * edge - 1 && !(self->sides & (LRG_AIR_SIDE_X_MAX << (2u * k))))
			out->face[k] = 0.0f;
	}
	out->wall_area = (gfloat) cell->wall / AIR_UNIT;
	out->material = cell->mat[0];
	out->material2 = cell->mat[1];
	out->share = (gfloat) cell->share / 255.0f;
	if (rooms != NULL && cell->volume > 0)
	{
		if (level == 1)
			out->room = air_label (rooms, p[0] % edge + edge * (p[1] % edge + edge * (p[2] % edge)));
		else
		{
			/* the first of its eight that has a room */
			for (k = 0; k < 8 && out->room == AIR_NO_ROOM; k++)
				out->room = air_label (rooms, 2 * (p[0] % edge) + (gint) (k & 1u)
				                              + AIR_L1 * (2 * (p[1] % edge) + (gint) (k >> 1 & 1u)
				                                          + AIR_L1 * (2 * (p[2] % edge) + (gint) (k >> 2))));
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Which side of a wall a place is on
 * ========================================================================== */

/* The way from point @p to the next one along @axis (@s is 1 or -1) and, when
 * a surface crosses it, how far from @p and with which normal. */
static const AirLink *
surface_beside (const LrgAirSnapshot *self,
                const gint           *p,
                guint                 axis,
                gint                  s,
                gdouble              *out_t,
                gfloat               *out_normal)
{
	gint           a[3] = { p[0], p[1], p[2] };
	const AirFine *fine;
	const AirLink *link;
	guint          point;

	if (s < 0)
		a[axis]--;
	if (a[axis] < 0 || p[axis] + s >= self->n[axis] * AIR_B)
		return NULL;
	fine = air_fine (self, air_brick_index (self->n, a[0] / AIR_B, a[1] / AIR_B, a[2] / AIR_B));
	point = (guint) (a[0] % AIR_B + AIR_B * (a[1] % AIR_B + AIR_B * (a[2] % AIR_B)));
	if (!(fine->flags[point] & AIR_BLOCKED (axis)))
		return NULL;
	link = _lrg_air_fine_find (fine, point, axis);
	if (link == NULL)
		return NULL;
	*out_t = (s > 0 ? link->near_t : link->far_t) / 255.0;
	_lrg_air_normal_decode (link->normal, out_normal);
	return link;
}

/* Whether a surface crosses that way.  @fine is the brick of the last call and
 * @known where it is. */
static inline gboolean
is_blocked (const LrgAirSnapshot  *self,
            const gint            *p,
            guint                  axis,
            gint                   s,
            const AirFine        **fine,
            gint                  *known)
{
	gint a[3] = { p[0], p[1], p[2] };

	if (s < 0)
		a[axis]--;
	if (a[0] / AIR_B != known[0] || a[1] / AIR_B != known[1] || a[2] / AIR_B != known[2])
	{
		known[0] = a[0] / AIR_B;
		known[1] = a[1] / AIR_B;
		known[2] = a[2] / AIR_B;
		*fine = air_fine (self, air_brick_index (self->n, known[0], known[1], known[2]));
	}
	return ((*fine)->flags[a[0] % AIR_B + AIR_B * (a[1] % AIR_B + AIR_B * (a[2] % AIR_B))] & AIR_BLOCKED (axis)) != 0;
}

/* How far @o is behind the surfaces between it and the point @p: 0 when there
 * are none, below 0 when it is not the place of that point. */
static gdouble
behind_surfaces (const LrgAirSnapshot *self,
                 const gdouble        *o,
                 const gint           *p)
{
	gdouble worst = 0.0;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		const gint s = o[k] >= p[k] ? 1 : -1;
		gfloat     n[3];
		gdouble    t;
		gdouble    side = 0.0;
		guint      j;

		if (surface_beside (self, p, k, s, &t, n) == NULL)
			continue;
		if (n[k] * (gfloat) s > 0.0f)
			for (j = 0; j < 3; j++)
				n[j] = -n[j];
		for (j = 0; j < 3; j++)
			side += n[j] * (o[j] - p[j] - (j == k ? s * t : 0.0));
		/* on the surface itself is not behind it: distances are kept in
		 * 1/255 of a cell */
		if (side < -0.004)
			worst = MIN (worst, side);
	}
	return worst;
}

/* The point of the lattice nearest to @point, which is at @o in points.  FALSE
 * beyond the grid, and for what is no number: as a gint that is any. */
static gboolean
nearest_point (const LrgAirSnapshot *self,
               const gfloat         *point,
               gdouble              *o,
               gint                 *p)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		o[k] = ((gdouble) point[k] - self->origin[k]) / self->cell - 0.5;
		if (!(o[k] + 0.5 >= 0.0 && o[k] + 0.5 < (gdouble) self->n[k] * AIR_B))
			return FALSE;
		p[k] = (gint) floor (o[k] + 0.5);
	}
	return TRUE;
}

/* The point of the lattice that @o (in points) belongs to: the nearest, unless
 * a surface is between the two.  A wall can stand anywhere between two points,
 * so what is close to it is often nearer to a point behind it, and what is in
 * a corner to one behind both walls.  The eight points around are looked at in
 * the groups that are joined by open ways; the nearest of a group speaks for
 * it, and the first group with nothing in between has it.  Returns how far
 * behind a surface it still is, in cells: 0, or it is inside something. */
static gdouble
settle_point (const LrgAirSnapshot *self,
              const gdouble        *o,
              gint                 *p)
{
	const AirFine *fine = NULL;
	gint           known[3] = { -1, -1, -1 };
	gint           base[3];
	gint           best[3] = { p[0], p[1], p[2] };
	gdouble        least = G_MAXDOUBLE;
	guint          left = 0xffu;
	guint          k;

	if (!(air_fine (self, air_brick_index (self->n, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B))
	          ->flags[p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B))] & AIR_SOLID)
	    && behind_surfaces (self, o, p) >= 0.0)
		return 0.0;
	for (k = 0; k < 3; k++)
		base[k] = CLAMP ((gint) floor (o[k]), 0, MAX (self->n[k] * AIR_B - 2, 0));
	while (left != 0u)
	{
		gdouble near2 = G_MAXDOUBLE;
		gdouble cost;
		gint    q[3];
		guint   first = 0;
		guint   group;
		guint   grown;
		guint   i;

		for (i = 0; i < 8; i++)
		{
			gdouble far2 = 0.0;

			for (k = 0; k < 3; k++)
				far2 += (o[k] - base[k] - (i >> k & 1u)) * (o[k] - base[k] - (i >> k & 1u));
			if (left >> i & 1u && far2 < near2)
			{
				near2 = far2;
				first = i;
			}
		}
		for (k = 0; k < 3; k++)
			q[k] = base[k] + (gint) (first >> k & 1u);
		cost = -behind_surfaces (self, o, q);
		if (air_fine (self, air_brick_index (self->n, q[0] / AIR_B, q[1] / AIR_B, q[2] / AIR_B))
		        ->flags[q[0] % AIR_B + AIR_B * (q[1] % AIR_B + AIR_B * (q[2] % AIR_B))] & AIR_SOLID)
			cost += 0.01;
		if (cost < least)
		{
			least = cost;
			memcpy (best, q, sizeof q);
		}
		if (cost <= 0.0)
			break;
		/* what is joined to it has the same answer */
		group = 1u << first;
		do
		{
			grown = group;
			for (i = 0; i < 8; i++)
				for (k = 0; k < 3; k++)
				{
					const guint other = i ^ 1u << k;
					gint        r[3] = { base[0] + (gint) (i & 1u), base[1] + (gint) (i >> 1 & 1u), base[2] + (gint) (i >> 2) };

					if (group >> i & 1u && !(group >> other & 1u)
					    && !is_blocked (self, r, k, i >> k & 1u ? -1 : 1, &fine, known))
						group |= 1u << other;
				}
		}
		while (group != grown);
		left &= ~group;
	}
	memcpy (p, best, sizeof best);
	return least;
}

AirInside
_lrg_air_snapshot_look (const LrgAirSnapshot *self,
                        const gfloat         *point)
{
	gdouble o[3];
	gint    p[3];
	gdouble behind;

	if (!nearest_point (self, point, o, p))
		return AIR_INSIDE_SOLID;
	behind = settle_point (self, o, p);
	if (air_fine (self, air_brick_index (self->n, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B))
	        ->flags[p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B))] & AIR_SOLID)
		return AIR_INSIDE_SOLID;
	return behind > 0.0 ? AIR_INSIDE_THIN : AIR_INSIDE_NOTHING;
}

gboolean
_lrg_air_snapshot_is_solid (const LrgAirSnapshot *self,
                            const gfloat         *point)
{
	return _lrg_air_snapshot_look (self, point) == AIR_INSIDE_SOLID;
}

guint
lrg_air_snapshot_get_room_at (LrgAirSnapshot *self,
                              const gfloat   *point)
{
	LrgAirCell cell;
	gdouble    o[3];
	gint       p[3];

	g_return_val_if_fail (self != NULL && point != NULL, 0);

	if (!nearest_point (self, point, o, p))
		return 0;
	(void) settle_point (self, o, p);
	if (!lrg_air_snapshot_get_cell (self, 0, p[0], p[1], p[2], &cell))
		return 0;
	return cell.room;
}

guint
lrg_air_snapshot_get_n_rooms (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->room_table->len;
}

const LrgAirRoom *
lrg_air_snapshot_get_room (LrgAirSnapshot *self,
                           guint           index)
{
	g_return_val_if_fail (self != NULL, NULL);
	return index < self->room_table->len ? &g_array_index (self->room_table, LrgAirRoom, index) : NULL;
}

const LrgAirRoom *
lrg_air_snapshot_find_room (LrgAirSnapshot *self,
                            guint           id)
{
	guint i;

	g_return_val_if_fail (self != NULL, NULL);
	for (i = 0; i < self->room_table->len; i++)
		if (g_array_index (self->room_table, LrgAirRoom, i).id == id)
			return &g_array_index (self->room_table, LrgAirRoom, i);
	return NULL;
}

guint
lrg_air_snapshot_get_n_openings (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->openings->len;
}

const LrgAirOpening *
lrg_air_snapshot_get_opening (LrgAirSnapshot *self,
                              guint           index)
{
	g_return_val_if_fail (self != NULL, NULL);
	return index < self->openings->len ? &g_array_index (self->openings, LrgAirOpening, index) : NULL;
}

LrgAirMaterial *
lrg_air_snapshot_get_material (LrgAirSnapshot *self,
                               guint           number)
{
	g_return_val_if_fail (self != NULL, NULL);
	return number >= 1 && number <= self->materials->len ? g_ptr_array_index (self->materials, number - 1u) : NULL;
}

/* ==========================================================================
 * Rays
 * ========================================================================== */

gboolean
lrg_air_snapshot_trace (LrgAirSnapshot *self,
                        const gfloat   *origin,
                        const gfloat   *direction,
                        gfloat          max_distance,
                        LrgAirHit      *out_hit)
{
	gdouble        o[3];          /* in points: point i is at i */
	gdouble        d[3];
	gdouble        next[3];       /* distance to the next face along each axis */
	gdouble        delta[3];
	gint           p[3];
	gint           step[3];
	gint           size[3];
	gdouble        length;
	gdouble        limit;
	gdouble        before = 0.0;  /* where it came into the cell of p */
	const AirFine *fine = NULL;
	gint           known[3] = { -1, -1, -1 };
	guint          k;

	g_return_val_if_fail (self != NULL && origin != NULL && direction != NULL, FALSE);

	length = sqrt ((gdouble) direction[0] * direction[0] + (gdouble) direction[1] * direction[1]
	               + (gdouble) direction[2] * direction[2]);
	if (!isfinite (length))
		return FALSE;       /* to or from a place that is none */
	g_return_val_if_fail (length > 0.0, FALSE);
	limit = (gdouble) max_distance / self->cell;
	if (!nearest_point (self, origin, o, p))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		d[k] = direction[k] / length;
		size[k] = self->n[k] * AIR_B;
	}
	(void) settle_point (self, o, p);
	for (k = 0; k < 3; k++)
	{
		step[k] = d[k] >= 0.0 ? 1 : -1;
		delta[k] = d[k] != 0.0 ? fabs (1.0 / d[k]) : G_MAXDOUBLE;
		next[k] = d[k] != 0.0 ? (p[k] + 0.5 * step[k] - o[k]) / d[k] : G_MAXDOUBLE;
	}
	for (;;)
	{
		guint          axis = 3;
		gfloat         n[3];
		gfloat         m[3];
		gdouble        t;
		gdouble        at = G_MAXDOUBLE;      /* where it leaves the cell of p */
		gdouble        first = G_MAXDOUBLE;   /* where it meets a surface */
		guint          mat = 1;
		guint          i;

		/* Most points have no surface beside them, and inside a brick four
		 * bytes say so. */
		{
			const guint x = (guint) p[0] % AIR_B;
			const guint y = (guint) p[1] % AIR_B;
			const guint z = (guint) p[2] % AIR_B;

			if (x > 0 && y > 0 && z > 0 && p[0] + 1 < size[0] && p[1] + 1 < size[1] && p[2] + 1 < size[2])
			{
				const guint8 *flags;
				const guint   point = x + AIR_B * (y + AIR_B * z);

				if (p[0] / AIR_B != known[0] || p[1] / AIR_B != known[1] || p[2] / AIR_B != known[2])
				{
					known[0] = p[0] / AIR_B;
					known[1] = p[1] / AIR_B;
					known[2] = p[2] / AIR_B;
					fine = air_fine (self, air_brick_index (self->n, known[0], known[1], known[2]));
				}
				flags = fine->flags + point;
				if (((flags[0] & (AIR_BLOCKED (0) | AIR_BLOCKED (1) | AIR_BLOCKED (2))) | (flags[-1] & AIR_BLOCKED (0))
				     | (flags[-(gint) AIR_B] & AIR_BLOCKED (1)) | (flags[-(gint) (AIR_B * AIR_B)] & AIR_BLOCKED (2))) == 0)
				{
					axis = next[0] < next[1] ? (next[0] < next[2] ? 0u : 2u) : (next[1] < next[2] ? 1u : 2u);
					at = MAX (next[axis], before);
					if (at > limit)
						return FALSE;
					p[axis] += step[axis];
					next[axis] += delta[axis];
					before = at;
					continue;
				}
			}
		}
		/* The surfaces beside this point, each a plane.  What lies between a
		 * point and a surface belongs to the point, also behind the middle of
		 * the way to the next one, so there is no leaving on that side.  Of
		 * the planes in a corner the first counts, also when it is on the side
		 * the ray does not go to: walls can be slanted. */
		for (i = 0; i < 6; i++)
		{
			const gint     s = i < 3 ? step[i] : -step[i - 3u];
			const AirLink *link = NULL;
			gdouble        slope;
			gdouble        exact = 0.0;
			guint          j;

			k = i % 3u;
			if (p[k] + s >= 0 && p[k] + s < size[k] && is_blocked (self, p, k, s, &fine, known))
				link = surface_beside (self, p, k, s, &t, m);
			if (link == NULL)
			{
				if (i < 3 && MAX (next[k], before) < at)
				{
					at = MAX (next[k], before);
					axis = k;
				}
				continue;
			}
			slope = m[0] * d[0] + m[1] * d[1] + m[2] * d[2];
			/* along a wall or away from it */
			if (fabs (slope) < 1e-9 || (slope > 0.0) != (m[k] * (gfloat) s > 0.0f))
				continue;
			for (j = 0; j < 3; j++)
				exact += m[j] * (p[j] + (j == k ? s * t : 0.0) - o[j]);
			/* never before it came here: there was no wall then */
			exact = MAX (exact / slope, before);
			if (exact >= first)
				continue;
			first = exact;
			mat = s > 0 ? link->near_mat : link->far_mat;
			memcpy (n, m, sizeof n);
		}
		if (first <= at)
		{
			if (first == G_MAXDOUBLE)
				return FALSE;
			at = first;
			goto hit;
		}
		if (at > limit)
			return FALSE;
		if (p[axis] + step[axis] >= 0 && p[axis] + step[axis] < size[axis])
		{
			p[axis] += step[axis];
			next[axis] += delta[axis];
			before = at;
			continue;
		}
		/* the side of the grid: a hard wall where it is closed */
		if (self->sides & ((step[axis] > 0 ? LRG_AIR_SIDE_X_MAX : LRG_AIR_SIDE_X_MIN) << (2u * axis)))
			return FALSE;
		memset (n, 0, sizeof n);
		n[axis] = 1.0f;
	hit:
		if (at > limit)
			return FALSE;
		if (out_hit != NULL)
		{
			gdouble facing = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];

			out_hit->distance = (gfloat) (at * self->cell);
			out_hit->material = mat;
			for (k = 0; k < 3; k++)
			{
				out_hit->position[k] = (gfloat) (origin[k] + d[k] * at * self->cell);
				out_hit->normal[k] = facing > 0.0 ? -n[k] : n[k];
			}
		}
		return TRUE;
	}
}

gsize
lrg_air_snapshot_get_memory (LrgAirSnapshot *self)
{
	gsize total = sizeof *self;
	gsize n;
	gsize i;

	g_return_val_if_fail (self != NULL, 0);

	n = air_n_bricks (self->n);
	total += n * (3u * sizeof (gpointer) + sizeof (guint64));
	for (i = 0; i < n; i++)
	{
		if (air_fine (self, i) != _lrg_air_fine_open () && air_fine (self, i) != _lrg_air_fine_solid ())
			total += sizeof (AirFine) + air_fine (self, i)->n_links * sizeof (AirLink);
		if (air_coarse (self, i) != _lrg_air_coarse_open () && air_coarse (self, i) != _lrg_air_coarse_solid ())
			total += sizeof (AirCoarse);
		if (air_rooms (self, i) != NULL)
			total += sizeof (AirRooms);
		if (air_rooms (self, i) != NULL && air_rooms (self, i)->labels != NULL)
			total += AIR_N1 * sizeof (guint16) + air_rooms (self, i)->shares->len * sizeof (AirRoomShare)
			         + air_rooms (self, i)->faces->len * sizeof (AirRoomFace);
	}
	return total;
}
