/* lrg-air-walls.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Which rooms of LrgAirGrid share a closed wall, with what area, material and
 * leakage.
 *
 * Every way between two points that a surface crosses is followed through what
 * is solid to the next open point, at most REACH metres.  The number of such
 * ways along an axis for a square metre of a surface is the part of its normal
 * along it, so that the ways of all three axes, each counted with that part
 * again, add up to the area however the wall is turned.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"

#define REACH 0.75f        /* m; what is thicker counts as having nothing behind it */

G_DEFINE_BOXED_TYPE (LrgAirWall, lrg_air_wall, lrg_air_wall_copy, lrg_air_wall_free)

LrgAirWall *
lrg_air_wall_copy (const LrgAirWall *wall)
{
	return g_memdup2 (wall, sizeof *wall);
}

void
lrg_air_wall_free (LrgAirWall *wall)
{
	g_free (wall);
}

/* A point of level 0 anywhere in the grid: FALSE outside. */
static gboolean
point_at (const LrgAirSnapshot *snap,
          const gint           *p,
          const AirFine       **out_fine,
          guint                *out_point)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (p[k] < 0 || p[k] >= snap->n[k] * AIR_B)
			return FALSE;
	*out_fine = air_fine (snap, air_brick_index (snap->n, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B));
	*out_point = (guint) (p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B)));
	return TRUE;
}

/* The room at open point @p, whose wall lies @sign along @axis.  A cell of
 * level 1 that a thin wall cuts has the number of its larger side, so it is
 * read a little further from the wall. */
static guint16
room_beside (const LrgAirSnapshot *snap,
             const gint           *p,
             guint                 axis,
             gint                  sign)
{
	gint             q[3] = { p[0], p[1], p[2] };
	const AirRooms  *rooms;
	const AirFine   *fine;
	guint            point;
	guint            step;

	for (step = 0; step < 2; step++)
	{
		gint next[3] = { q[0], q[1], q[2] };

		next[axis] -= sign;
		if (!point_at (snap, next, &fine, &point) || (fine->flags[point] & AIR_SOLID))
			break;
		if (sign < 0)
			(void) point_at (snap, q, &fine, &point);
		if (fine->flags[point] & AIR_BLOCKED (axis))
			break;
		q[axis] = next[axis];
	}
	rooms = air_rooms (snap, air_brick_index (snap->n, q[0] / AIR_B, q[1] / AIR_B, q[2] / AIR_B));
	if (rooms == NULL)
		return AIR_NO_ROOM;
	return air_label (rooms, q[0] % AIR_B / 2 + AIR_L1 * (q[1] % AIR_B / 2 + AIR_L1 * (q[2] % AIR_B / 2)));
}

/* Adds @wall, whose means are sums weighted with the area. */
static void
join (LrgAirWall       *sum,
      const LrgAirWall *wall)
{
	guint k;

	sum->area += wall->area;
	sum->leakage += wall->leakage;
	sum->thickness += wall->thickness;
	for (k = 0; k < 3; k++)
	{
		sum->center[k] += wall->center[k];
		sum->normal[k] += wall->normal[k];
		sum->min[k] = MIN (sum->min[k], wall->min[k]);
		sum->max[k] = MAX (sum->max[k], wall->max[k]);
	}
}

static gboolean
same_wall (gconstpointer a,
           gconstpointer b)
{
	/* the two rooms and the two materials */
	return memcmp (a, b, 4 * sizeof (guint)) == 0;
}

static guint
wall_hash (gconstpointer key)
{
	const LrgAirWall *w = key;

	return ((w->room_a * 0x9e3779b1u) ^ w->room_b) * 0x85ebca6bu ^ (w->material_a << 8 | w->material_b);
}

static void
add_wall (GArray           *walls,
          const LrgAirWall *wall)
{
	guint i;

	for (i = walls->len; i > 0; i--)
		if (same_wall (&g_array_index (walls, LrgAirWall, i - 1u), wall))
		{
			join (&g_array_index (walls, LrgAirWall, i - 1u), wall);
			return;
		}
	g_array_append_val (walls, *wall);
}

void
_lrg_air_walls_count (const LrgAirSnapshot *snap,
                      AirRooms             *rooms,
                      gint                  bx,
                      gint                  by,
                      gint                  bz)
{
	const AirFine *fine = air_fine (snap, air_brick_index (snap->n, bx, by, bz));
	const gint     reach = CLAMP ((gint) ceilf (REACH / snap->cell), 1, AIR_B - 1);
	const gfloat   face = snap->cell * snap->cell;
	guint          l;
	guint          k;

	g_clear_pointer (&rooms->walls, g_array_unref);
	rooms->walls = g_array_new (FALSE, TRUE, sizeof (LrgAirWall));
	for (l = 0; l < fine->n_links; l++)
	{
		const AirLink  *link = &fine->links[l];
		const guint     axis = link->axis;
		const gboolean  ahead = !(fine->flags[link->point] & AIR_SOLID);     /* the wall begins here */
		const AirFine  *other;
		LrgAirMaterial *material[2];
		LrgAirWall      wall;
		guint           mat[2] = { link->near_mat, link->far_mat };
		guint16         room[2];
		gint            p[3];
		gint            q[3];
		guint           point;
		gfloat          depth;                  /* cells */
		gfloat          n[3];
		gfloat          part;
		gint            i;
		gboolean        found = FALSE;

		p[0] = bx * AIR_B + link->point % AIR_B;
		p[1] = by * AIR_B + link->point / AIR_B % AIR_B;
		p[2] = bz * AIR_B + link->point / (AIR_B * AIR_B);
		memcpy (q, p, sizeof q);
		q[axis]++;
		if (!point_at (snap, q, &other, &point))
			continue;
		if (!ahead && (other->flags[point] & AIR_SOLID))
			continue;
		depth = 1.0f - (gfloat) link->near_t / 255.0f;
		if (ahead)
			for (i = 0; i <= reach; i++, q[axis]++)
			{
				if (!point_at (snap, q, &other, &point))
					break;
				if (!(other->flags[point] & AIR_SOLID))
				{
					const AirLink *end = link;

					if (i > 0)
					{
						gint before[3] = { q[0], q[1], q[2] };

						before[axis]--;
						(void) point_at (snap, before, &other, &point);
						end = _lrg_air_fine_find (other, point, axis);
					}
					if (end != NULL)
						mat[1] = end->far_mat;
					depth += (gfloat) i - (end != NULL ? (gfloat) end->far_t / 255.0f : 0.0f);
					found = TRUE;
					break;
				}
			}
		else
			/* the end of a wall: only its own when it does not begin near */
			for (i = 1, memcpy (q, p, sizeof q); i <= reach && !found; i++)
			{
				q[axis]--;
				if (!point_at (snap, q, &other, &point))
					break;
				found = !(other->flags[point] & AIR_SOLID);
			}
		if (!ahead && found)
			continue;

		_lrg_air_normal_decode (link->normal, n);
		part = fabsf (n[axis]);
		memset (&wall, 0, sizeof wall);
		if (ahead)
		{
			room[0] = room_beside (snap, p, axis, 1);
			room[1] = found ? room_beside (snap, q, axis, -1) : AIR_NO_ROOM;
			if (!found)
				mat[1] = 0;
		}
		else
		{
			memcpy (q, p, sizeof q);
			q[axis]++;
			room[0] = room_beside (snap, q, axis, -1);
			room[1] = AIR_NO_ROOM;
			mat[0] = link->far_mat;
			mat[1] = 0;
		}
		if (room[0] == AIR_NO_ROOM && room[1] == AIR_NO_ROOM)
			continue;
		if (!found)
			depth = (gfloat) reach;

		/* from the smaller number to the larger, 0 last */
		i = ahead ? 1 : -1;
		if (n[axis] < 0.0f)
			for (k = 0; k < 3; k++)
				n[k] = -n[k];
		if (room[1] != AIR_NO_ROOM && (room[0] == AIR_NO_ROOM || room[1] < room[0]
		                               || (room[0] == room[1] && mat[1] < mat[0])))
		{
			guint swap = room[0];

			room[0] = room[1];
			room[1] = (guint16) swap;
			swap = mat[0];
			mat[0] = mat[1];
			mat[1] = swap;
			i = -i;
		}
		wall.room_a = room[0];
		wall.room_b = room[1];
		wall.material_a = mat[0];
		wall.material_b = mat[1];
		wall.area = part * face;
		wall.thickness = MAX (depth, 0.0f) * snap->cell * part * wall.area;
		material[0] = lrg_air_snapshot_get_material ((LrgAirSnapshot *) snap, mat[0]);
		material[1] = lrg_air_snapshot_get_material ((LrgAirSnapshot *) snap, mat[1]);
		if (material[0] != NULL && material[1] != NULL && room[0] != room[1])
			wall.leakage = wall.area * MIN (lrg_air_material_get_leakage (material[0]),
			                                lrg_air_material_get_leakage (material[1]));
		for (k = 0; k < 3; k++)
		{
			gfloat at = snap->origin[k] + snap->cell * ((gfloat) p[k] + 0.5f + (k == axis ? 0.5f : 0.0f));

			wall.center[k] = at * wall.area;
			wall.normal[k] = n[k] * wall.area * (gfloat) i;
			wall.min[k] = at - (k == axis ? 0.0f : 0.5f * snap->cell);
			wall.max[k] = at + (k == axis ? 0.0f : 0.5f * snap->cell);
		}
		add_wall (rooms->walls, &wall);
	}
}

void
_lrg_air_walls_sum (AirPage *page)
{
	guint i;
	guint j;

	page->walls = g_array_new (FALSE, TRUE, sizeof (LrgAirWall));
	for (i = 0; i < AIR_PAGE; i++)
	{
		const AirRooms *rooms = page->rooms[i];

		for (j = 0; rooms != NULL && rooms->walls != NULL && j < rooms->walls->len; j++)
			add_wall (page->walls, &g_array_index (rooms->walls, LrgAirWall, j));
	}
}

static gint
compare_walls (gconstpointer a,
               gconstpointer b)
{
	const LrgAirWall *x = a;
	const LrgAirWall *y = b;

	if (x->room_a != y->room_a)
		return x->room_a < y->room_a ? -1 : 1;
	if (x->room_b != y->room_b)
		return x->room_b < y->room_b ? -1 : 1;
	if (x->material_a != y->material_a)
		return x->material_a < y->material_a ? -1 : 1;
	return x->material_b < y->material_b ? -1 : x->material_b > y->material_b;
}

void
_lrg_air_walls_table (LrgAirSnapshot *snap)
{
	g_autoptr(GHashTable) known = g_hash_table_new_full (wall_hash, same_wall, (GDestroyNotify) lrg_air_wall_free, NULL);
	GHashTableIter        iter;
	gpointer              key;
	gsize                 i;
	guint                 j;
	guint                 k;

	for (i = 0; i < air_n_pages (snap->n); i++)
	{
		const GArray *walls = snap->pages[i]->walls;

		for (j = 0; walls != NULL && j < walls->len; j++)
		{
			const LrgAirWall *wall = &g_array_index (walls, LrgAirWall, j);
			LrgAirWall       *sum = g_hash_table_lookup (known, wall);

			if (sum != NULL)
				join (sum, wall);
			else
				g_hash_table_add (known, lrg_air_wall_copy (wall));
		}
	}
	g_clear_pointer (&snap->walls, g_array_unref);
	snap->walls = g_array_new (FALSE, TRUE, sizeof (LrgAirWall));
	g_hash_table_iter_init (&iter, known);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		LrgAirWall wall = *(LrgAirWall *) key;
		gfloat     length;

		if (wall.area <= 0.0f)
			continue;
		length = sqrtf (wall.normal[0] * wall.normal[0] + wall.normal[1] * wall.normal[1] + wall.normal[2] * wall.normal[2]);
		wall.thickness /= wall.area;
		for (k = 0; k < 3; k++)
		{
			wall.center[k] /= wall.area;
			/* walls all round a room have no direction */
			wall.normal[k] = length > 0.2f * wall.area ? wall.normal[k] / length : 0.0f;
		}
		g_array_append_val (snap->walls, wall);
	}
	g_array_sort (snap->walls, compare_walls);
}

guint
lrg_air_snapshot_get_n_walls (LrgAirSnapshot *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->walls != NULL ? self->walls->len : 0;
}

const LrgAirWall *
lrg_air_snapshot_get_wall (LrgAirSnapshot *self,
                           guint           index)
{
	g_return_val_if_fail (self != NULL, NULL);
	return index < lrg_air_snapshot_get_n_walls (self) ? &g_array_index (self->walls, LrgAirWall, index) : NULL;
}
