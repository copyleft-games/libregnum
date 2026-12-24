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

LrgAirSnapshot *
_lrg_air_snapshot_fork (const LrgAirSnapshot *from)
{
	LrgAirSnapshot *self = g_atomic_rc_box_new0 (LrgAirSnapshot);
	gsize           n = air_n_pages (from->n);
	gsize           i;

	*self = *from;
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

guint
lrg_air_snapshot_get_room_at (LrgAirSnapshot *self,
                              const gfloat   *point)
{
	LrgAirCell cell;
	gint       p[3];
	guint      k;

	g_return_val_if_fail (self != NULL && point != NULL, 0);

	for (k = 0; k < 3; k++)
		p[k] = (gint) floorf ((point[k] - self->origin[k]) / self->cell);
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
	const AirFine *fine = NULL;
	gint           known[3] = { -1, -1, -1 };
	guint          k;

	g_return_val_if_fail (self != NULL && origin != NULL && direction != NULL, FALSE);

	length = sqrt ((gdouble) direction[0] * direction[0] + (gdouble) direction[1] * direction[1]
	               + (gdouble) direction[2] * direction[2]);
	g_return_val_if_fail (length > 0.0, FALSE);
	limit = (gdouble) max_distance / self->cell;
	for (k = 0; k < 3; k++)
	{
		o[k] = ((gdouble) origin[k] - self->origin[k]) / self->cell - 0.5;
		d[k] = direction[k] / length;
		size[k] = self->n[k] * AIR_B;
		p[k] = (gint) floor (o[k] + 0.5);
		if (p[k] < 0 || p[k] >= size[k])
			return FALSE;
		step[k] = d[k] >= 0.0 ? 1 : -1;
		delta[k] = d[k] != 0.0 ? fabs (1.0 / d[k]) : G_MAXDOUBLE;
		next[k] = d[k] != 0.0 ? (p[k] + 0.5 * step[k] - o[k]) / d[k] : G_MAXDOUBLE;
	}
	for (;;)
	{
		guint          axis = next[0] < next[1] ? (next[0] < next[2] ? 0u : 2u) : (next[1] < next[2] ? 1u : 2u);
		gint           a[3] = { p[0], p[1], p[2] };      /* the lower end of the way */
		guint          point;
		const AirLink *link;
		gfloat         n[3];
		gdouble        at;
		gdouble        exact;
		gdouble        slope;
		guint          mat = 1;
		gboolean       ahead = step[axis] > 0;

		at = next[axis];
		if (at > limit)
			return FALSE;
		if (!ahead)
			a[axis]--;
		if (a[axis] < 0 || p[axis] + step[axis] >= size[axis])
		{
			/* the side of the grid: a hard wall where it is closed */
			if (self->sides & ((ahead ? LRG_AIR_SIDE_X_MAX : LRG_AIR_SIDE_X_MIN) << (2u * axis)))
				return FALSE;
			memset (n, 0, sizeof n);
			n[axis] = 1.0f;
			goto hit;
		}
		if (fine == NULL || a[0] / AIR_B != known[0] || a[1] / AIR_B != known[1] || a[2] / AIR_B != known[2])
		{
			for (k = 0; k < 3; k++)
				known[k] = a[k] / AIR_B;
			fine = air_fine (self, air_brick_index (self->n, known[0], known[1], known[2]));
		}
		point = (guint) (a[0] % AIR_B + AIR_B * (a[1] % AIR_B + AIR_B * (a[2] % AIR_B)));
		if (!(fine->flags[point] & AIR_BLOCKED (axis)))
		{
			p[axis] += step[axis];
			next[axis] += delta[axis];
			continue;
		}
		link = _lrg_air_fine_find (fine, point, axis);
		memset (n, 0, sizeof n);
		n[axis] = 1.0f;
		if (link != NULL)
		{
			gdouble t = ahead ? link->near_t / 255.0 : 1.0 - link->far_t / 255.0;

			mat = ahead ? link->near_mat : link->far_mat;
			_lrg_air_normal_decode (link->normal, n);
			/* the plane through the point where it crosses the way */
			slope = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
			if (fabs (slope) > 0.02)
			{
				exact = 0.0;
				for (k = 0; k < 3; k++)
					exact += n[k] * (a[k] + (k == axis ? t : 0.0) - o[k]);
				exact /= slope;
				/* round a corner the plane is another one's */
				if (exact >= 0.0 && fabs (exact - at) < 1.5)
					at = exact;
			}
		}
	hit:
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
		return at <= limit;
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
