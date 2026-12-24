/* lrg-liquid-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidFlow: the shallow water equations on every floor of a snapshot.
 *
 * Each column of cells is parted into spans of open air with a floor and a
 * ceiling; links join spans side by side, with sill, lintel and width of the
 * opening.  Between floors the flux is that of HLLC, or the exact one where a
 * side is dry, with Audusse's reconstruction over steps (2004), so still water
 * stays still, and slopes limited for second order (MUSCL-Hancock).  Sills,
 * narrow gaps and openings under water follow the laws of weirs and orifices.
 * What leaves one span enters another, and never more than there is.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-flow.h"
#include "lrg-liquid-flow-private.h"
#include "../core/lrg-worker-team-private.h"

G_DEFINE_BOXED_TYPE (LrgLiquidFall, lrg_liquid_fall, lrg_liquid_fall_copy, lrg_liquid_fall_free)

#define DRY        (1e-5)   /* m: thinner than this is no liquid */
#define SLOT       (0.1)    /* how much room a full span has above its ceiling */
#define ORIFICE    (0.61)   /* discharge coefficient of a sharp opening */
#define WEIR       (0.544)  /* critical flow, (2/3)^1.5 */
#define OPEN_MIN   (0.02f)
#define FLOOR_OPEN (0.3f)   /* a hole in a floor smaller than this is none */
#define COURANT    (0.48)
#define MAX_STEPS  (400)
#define GRAIN      (512)    /* spans or links a worker takes at once */

typedef struct
{
	gfloat floor;
	gfloat room;         /* metres to the ceiling */
	gfloat area;         /* of its floor, in cells */
	gint32 x;
	gint32 z;
	gint32 y0;           /* first and last cell */
	gint32 y1;
	gint32 next[4];      /* the widest neighbour at -x, +x, -z, +z, or -1 */
	gfloat wall[4];      /* closed share of each side */
	guint8 outside;      /* bits of sides where the place ends openly */
	guint8 sky;
} Span;

typedef struct
{
	guint32 a;
	guint32 b;
	guint8  dir;         /* 0 along x, 1 along z */
	guint8  narrow;      /* a sill, a gap: hydraulics decide */
	guint8  taken;       /* somebody else took what falls */
	guint32 when;        /* the step its flux is of */
	gfloat  sill;
	gfloat  top;
	gfloat  width;       /* in cells */
	gdouble q;           /* m2/s from a to b */
	gdouble momentum[3]; /* of a and b across, and along the edge */
	guint32 fell;        /* the advance @fallen is of */
	gdouble fallen;      /* m3 */
} Link;

typedef struct
{
	gfloat  point[3];
	gfloat  radius;
	gdouble rate;
	gfloat  velocity[3];
} Source;

/* Somebody who takes what falls. */
typedef struct
{
	LrgLiquidSpillFunc func;
	gdouble            height;
	gpointer           data;
	GDestroyNotify     destroy;
	gboolean           set;          /* by lrg_liquid_flow_set_spill() */
} Taker;

struct _LrgLiquidFlow
{
	GObject            parent_instance;

	LrgLiquid         *liquid;
	LrgAirSnapshot    *snapshot;
	guint              level;
	gdouble            dx;
	gdouble            origin[3];
	gint               lo[3];          /* cells of the snapshot worked on */
	gint               n[3];

	GArray            *spans;
	GArray            *links;
	guint32           *column;         /* n0 * n2: first span of each, */
	guint32           *column_n;       /* how many, */
	guint32           *column_room;    /* and how many there is room for */
	GArray            *link_of;        /* guint32: the links of every span */
	GArray            *free_links;     /* guint32: that can be used again */
	guint              n_live;         /* spans that are floors */
	guint              room;           /* spans there is state for */

	/* per span */
	guint32           *first_link;     /* into link_of, */
	guint32           *n_links;
	guint32           *link_room;      /* and how many fit there */
	gdouble           *h;              /* metres, with what bodies displace */
	gdouble           *mx;             /* m2/s */
	gdouble           *mz;
	gdouble           *old_h;
	gdouble           *next_h;
	gdouble           *slope;          /* 6: eta, u, w along x, then z */
	gdouble           *sum;            /* 4: out, h, mx, mz */
	guint8            *active;
	GArray            *wet;            /* guint32: spans to look at */
	GArray            *busy;           /* guint32: links with a wet end */
	guint32            now;            /* number of the step */
	guint32            round;          /* and of the advance */
	LrgWorkerTeam     *team;
	gdouble            dt;             /* of the step, for the workers */
	gdouble            fastest[64];

	gdouble            gravity;
	gdouble            manning;
	gboolean           outer;
	gdouble            outer_level;
	gdouble            rain;           /* m/s */
	GArray            *sources;

	LrgAirVelocityFunc wind;
	gpointer           wind_data;
	GDestroyNotify     wind_destroy;
	GArray            *takers;

	gdouble            displaced;      /* m3 bodies take */
	gdouble            owed;           /* m3 they left without room to fill */
	gfloat             owed_at[3];
	gdouble            added;
	gdouble            left;
	gdouble            spilled;

	GArray            *falls;
	gboolean           still;
	guint              calm;           /* advances without movement */
	gboolean           surface_dirty;
	LrgWaterSurface   *shown;          /* weak: who got the mesh */
};

static void lrg_liquid_flow_field_init (LrgLiquidFieldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidFlow, lrg_liquid_flow, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, lrg_liquid_flow_field_init))

#define SPAN(self, i) (&g_array_index ((self)->spans, Span, (i)))
#define LINK(self, i) (&g_array_index ((self)->links, Link, (i)))
#define LINK_OF(self, e) (g_array_index ((self)->link_of, guint32, (e)))
#define LAST_LINK(self, s) ((self)->first_link[s] + (self)->n_links[s])
#define LAST_SPAN(self, c) ((self)->column[c] + (self)->column_n[c])

LrgLiquidFall *
lrg_liquid_fall_copy (const LrgLiquidFall *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_fall_free (LrgLiquidFall *self)
{
	g_free (self);
}

/* The height to which liquid would rise in a pipe on top. */
static inline gdouble
head_of (const Span *s,
         gdouble     h)
{
	return h <= s->room ? s->floor + h : s->floor + s->room + (h - s->room) / SLOT;
}

static void
disturb (LrgLiquidFlow *self)
{
	self->still = FALSE;
	self->calm = 0;
	self->surface_dirty = TRUE;
}

static void
activate (LrgLiquidFlow *self,
          guint32        i)
{
	if (!self->active[i])
	{
		self->active[i] = 1;
		g_array_append_val (self->wet, i);
	}
}

/* ==========================================================================
 * Floors out of cells
 * ========================================================================== */

/* The spans of one column, appended to @out. */
static void
scan_column (LrgLiquidFlow *self,
             gint           x,
             gint           z,
             GArray        *out)
{
	const LrgAirSides sides = lrg_air_snapshot_get_open_sides (self->snapshot);
	guint             grid[3];
	gint              y;
	gint              start = -1;
	gfloat            up = 0.0f;       /* open area to the cell above */
	gfloat            first = 0.0f;    /* air in the first cell */
	gfloat            area = 0.0f;     /* summed over cells that are not first */
	gfloat            last = 0.0f;
	gint              n_area = 0;
	LrgAirCell        cell;

	lrg_air_snapshot_get_n_cells (self->snapshot, self->level, grid);
	for (y = 0; y <= self->n[1]; y++)
	{
		gboolean open = FALSE;

		memset (&cell, 0, sizeof cell);
		if (y < self->n[1])
		{
			lrg_air_snapshot_get_cell (self->snapshot, self->level, self->lo[0] + x, self->lo[1] + y, self->lo[2] + z, &cell);
			open = cell.volume > OPEN_MIN;
		}
		if (start >= 0 && (!open || up < FLOOR_OPEN))
		{
			Span    s;
			gdouble deep;
			guint   k;

			memset (&s, 0, sizeof s);
			s.x = x;
			s.z = z;
			s.y0 = start;
			s.y1 = y - 1;
			/* the last cell may have some of the ceiling in it */
			if (n_area > 1)
				area = (area - last) / (gfloat) (n_area - 1);
			s.area = n_area > 0 ? area : MIN (first, 1.0f);
			s.area = CLAMP (s.area, 0.1f, 2.0f);
			deep = CLAMP (first / s.area, 0.05, 2.0);
			s.floor = (gfloat) (self->origin[1] + (start + 1 - deep) * self->dx);
			s.room = (gfloat) (self->origin[1] + y * self->dx - s.floor);
			if (y == self->n[1])
			{
				s.sky = up > FLOOR_OPEN && self->lo[1] + y == (gint) grid[1] && (sides & LRG_AIR_SIDE_Y_MAX) != 0;
				/* it goes on above the box, unless that ends at a ceiling */
				if (up > FLOOR_OPEN)
					s.room = 1000.0f;
			}
			if (self->lo[0] + x == 0 && (sides & LRG_AIR_SIDE_X_MIN))
				s.outside |= 1;
			if (self->lo[0] + x == (gint) grid[0] - 1 && (sides & LRG_AIR_SIDE_X_MAX))
				s.outside |= 2;
			if (self->lo[2] + z == 0 && (sides & LRG_AIR_SIDE_Z_MIN))
				s.outside |= 4;
			if (self->lo[2] + z == (gint) grid[2] - 1 && (sides & LRG_AIR_SIDE_Z_MAX))
				s.outside |= 8;
			for (k = 0; k < 4; k++)
			{
				s.next[k] = -1;
				s.wall[k] = 1.0f;
			}
			g_array_append_val (out, s);
			start = -1;
		}
		if (open && start < 0)
		{
			start = y;
			first = cell.volume;
			area = 0.0f;
			n_area = 0;
		}
		else if (open)
		{
			area += cell.volume;
			last = cell.volume;
			n_area++;
		}
		up = cell.face[1];
	}
}

/* The openings between two columns side by side. */
static void
scan_links (LrgLiquidFlow *self,
            guint32        ca,
            guint32        cb,
            guint          dir)
{
	guint32 a = self->column[ca];
	guint32 b = self->column[cb];

	while (a < LAST_SPAN (self, ca) && b < LAST_SPAN (self, cb))
	{
		const Span *sa = SPAN (self, a);
		const Span *sb = SPAN (self, b);
		gint        y0 = MAX (sa->y0, sb->y0);
		gint        y1 = MIN (sa->y1, sb->y1);
		gint        y;
		gint        from = -1;
		gfloat      face_first = 0.0f;
		gfloat      face_last = 0.0f;
		gfloat      width = 0.0f;

		for (y = y0; y <= y1 + 1; y++)
		{
			gfloat f = 0.0f;

			if (y <= y1)
			{
				LrgAirCell cell;

				lrg_air_snapshot_get_cell (self->snapshot, self->level, self->lo[0] + sa->x, self->lo[1] + y,
				                           self->lo[2] + sa->z, &cell);
				f = cell.face[dir * 2];
			}
			if (f > OPEN_MIN)
			{
				if (from < 0)
				{
					from = y;
					face_first = f;
					width = 0.0f;
				}
				/* what thin air a floor leaves in a cell counts for the one
				 * above, so the first can have more than a face */
				if (y == from + 1 || width <= 0.0f)
					width = MIN (f, 1.0f);
				else
					width = MAX (width, MIN (f, 1.0f));
				face_last = f;
			}
			else if (from >= 0)
			{
				Link  l;
				guint full;

				memset (&l, 0, sizeof l);
				l.a = a;
				l.b = b;
				l.dir = (guint8) dir;
				l.width = MIN (width, 1.0f);
				full = (guint) (y - from);
				l.sill = (gfloat) (self->origin[1] + (from + 1 - MIN (face_first / width, 2.0f)) * self->dx);
				l.top = (gfloat) (self->origin[1] + (full > 1 ? y - 1 + MIN (face_last / width, 1.0f) : y) * self->dx);
				/* faces open down to where both floors are, or a layer above when
				 * one floor's thin air was counted there: no sill */
				l.sill = from == y0 && face_first / width > 0.95f ? MAX (sa->floor, sb->floor)
				                                                  : MAX (l.sill, MAX (sa->floor, sb->floor));
				/* open up to the ceiling, or to the sky */
				if (y > MIN (sa->y1, sb->y1) || l.top > MIN (sa->floor + sa->room, sb->floor + sb->room))
					l.top = MIN (sa->floor + sa->room, sb->floor + sb->room);
				l.narrow = l.width < 0.6f || l.sill > MAX (sa->floor, sb->floor) + 0.03f;
				if (l.top > l.sill + 0.005f)
					g_array_append_val (self->links, l);
				from = -1;
			}
		}
		if (sa->y1 < sb->y1)
			a++;
		else
			b++;
	}
}

/* What follows from the links of a span: who is beside it, and its walls. */
static void
relate (LrgLiquidFlow *self,
        guint32        i)
{
	Span   *s = SPAN (self, i);
	guint32 e;
	guint   k;

	for (k = 0; k < 4; k++)
	{
		s->next[k] = -1;
		s->wall[k] = 1.0f;
	}
	for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
	{
		const Link   *l = LINK (self, LINK_OF (self, e));
		const guint32 other = l->a == i ? l->b : l->a;

		k = l->dir * 2u + (l->a == i ? 1u : 0u);
		s->wall[k] = MAX (0.0f, s->wall[k] - l->width);
		/* the one whose floor is nearest */
		if (!l->narrow && (s->next[k] < 0 || fabsf (SPAN (self, s->next[k])->floor - s->floor) >
		                                         fabsf (SPAN (self, other)->floor - s->floor)))
			s->next[k] = (gint32) other;
	}
}

static void
add_link (LrgLiquidFlow *self,
          guint32        i,
          guint32        number)
{
	if (self->n_links[i] == self->link_room[i])
	{
		/* a longer list at the end; the old one is left */
		const guint32 from = self->first_link[i];
		const guint32 to = self->link_of->len;

		self->link_room[i] = self->link_room[i] * 2 + 4;
		g_array_set_size (self->link_of, to + self->link_room[i]);
		memcpy (&LINK_OF (self, to), &LINK_OF (self, from), sizeof (guint32) * self->n_links[i]);
		self->first_link[i] = to;
	}
	LINK_OF (self, self->first_link[i] + self->n_links[i]++) = number;
}

static gint
span_at (LrgLiquidFlow *self,
         gint           x,
         gint           z,
         gdouble        y)
{
	guint32 c;
	guint32 i;
	gint    found = -1;

	if (x < 0 || z < 0 || x >= self->n[0] || z >= self->n[2])
		return -1;
	c = (guint32) (x + self->n[0] * z);
	for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
	{
		if (found < 0 || SPAN (self, i)->floor <= y + 0.3 * self->dx)
			found = (gint) i;
	}
	return found;
}

static gint
span_near (LrgLiquidFlow *self,
           const gfloat  *p)
{
	return span_at (self, (gint) floor ((p[0] - self->origin[0]) / self->dx),
	                (gint) floor ((p[2] - self->origin[2]) / self->dx), p[1]);
}

static gpointer
more_of (gpointer data,
         gsize    size,
         guint    old,
         guint    now)
{
	guint8 *more = g_realloc_n (data, now, size);

	memset (more + size * old, 0, size * (now - old));
	return more;
}

/* Room for the state of every span. */
static void
resize_state (LrgLiquidFlow *self)
{
	const guint old = self->room;
	const guint n = self->spans->len + self->spans->len / 8 + 64;

	if (self->spans->len <= old)
		return;
	self->room = n;
	self->first_link = more_of (self->first_link, sizeof (guint32), old, n);
	self->n_links = more_of (self->n_links, sizeof (guint32), old, n);
	self->link_room = more_of (self->link_room, sizeof (guint32), old, n);
	self->h = more_of (self->h, sizeof (gdouble), old, n);
	self->mx = more_of (self->mx, sizeof (gdouble), old, n);
	self->mz = more_of (self->mz, sizeof (gdouble), old, n);
	self->old_h = more_of (self->old_h, sizeof (gdouble), old, n);
	self->next_h = more_of (self->next_h, sizeof (gdouble), old, n);
	self->slope = more_of (self->slope, sizeof (gdouble) * 6, old, n);
	self->sum = more_of (self->sum, sizeof (gdouble) * 4, old, n);
	self->active = more_of (self->active, sizeof (guint8), old, n);
}

/* Puts a volume as near to a span as there is room, for liquid a solid pushed
 * away. */
static gdouble
place_near (LrgLiquidFlow *self,
            gint           x,
            gint           z,
            gdouble        ground,
            gdouble        surface,
            gdouble        volume)
{
	const gdouble cell = self->dx * self->dx;
	gint          r;

	for (r = 0; r < 64; r++)
	{
		gint    found[64];
		guint   n = 0;
		gdouble area = 0.0;
		gint    i;
		gint    j;
		guint   k;

		for (j = -r; j <= r; j++)
		{
			for (i = -r; i <= r; i += (ABS (j) == r || r == 0) ? 1 : 2 * r)
			{
				gint s = span_at (self, x + i, z + j, surface);

				/* on the same storey */
				if (s >= 0 && n < G_N_ELEMENTS (found) && SPAN (self, s)->floor < surface + 0.01 &&
				    SPAN (self, s)->floor + SPAN (self, s)->room > ground)
				{
					found[n++] = s;
					area += SPAN (self, s)->area;
				}
			}
		}
		if (n == 0)
			continue;
		for (k = 0; k < n; k++)
		{
			self->h[found[k]] += volume / (area * cell);
			activate (self, (guint32) found[k]);
		}
		return volume;
	}
	return 0.0;
}

/* A floor as it was before a change, with what was on it. */
typedef struct
{
	Span    span;
	gdouble h;
	gdouble mx;
	gdouble mz;
} Past;

/* The new links from @first on: into places that are free, and into the lists
 * of their ends.  Those ends are added to @touched. */
static void
sort_in_links (LrgLiquidFlow *self,
               guint          first,
               GArray        *touched)
{
	guint kept = first;
	guint i;

	for (i = first; i < self->links->len; i++)
	{
		const Link l = *LINK (self, i);
		guint32    number = kept;

		if (self->free_links->len > 0)
		{
			number = g_array_index (self->free_links, guint32, self->free_links->len - 1);
			g_array_set_size (self->free_links, self->free_links->len - 1);
		}
		else
			kept++;
		*LINK (self, number) = l;
		add_link (self, l.a, number);
		add_link (self, l.b, number);
		if (touched != NULL)
		{
			g_array_append_val (touched, l.a);
			g_array_append_val (touched, l.b);
		}
	}
	g_array_set_size (self->links, kept);
}

/* Reads all floors. */
static void
build (LrgLiquidFlow *self)
{
	const guint columns = (guint) (self->n[0] * self->n[2]);
	guint       c;
	guint       i;

	self->column = g_new0 (guint32, columns);
	self->column_n = g_new0 (guint32, columns);
	self->column_room = g_new0 (guint32, columns);
	for (c = 0; c < columns; c++)
	{
		self->column[c] = self->spans->len;
		scan_column (self, (gint) c % self->n[0], (gint) c / self->n[0], self->spans);
		self->column_n[c] = self->column_room[c] = self->spans->len - self->column[c];
	}
	self->n_live = self->spans->len;
	resize_state (self);
	for (c = 0; c < columns; c++)
	{
		if ((gint) c % self->n[0] + 1 < self->n[0])
			scan_links (self, c, c + 1, 0);
		if ((gint) c / self->n[0] + 1 < self->n[2])
			scan_links (self, c, c + (guint) self->n[0], 1);
	}
	sort_in_links (self, 0, NULL);
	for (i = 0; i < self->spans->len; i++)
		relate (self, i);
	disturb (self);
}

/* Reads the floors in the columns @lo to @hi again and moves the liquid over.
 * What this costs does not depend on how large the rest is. */
static void
rebuild (LrgLiquidFlow *self,
         const gint    *lo,
         const gint    *hi)
{
	const gdouble     cell = self->dx * self->dx;
	const guint       links = self->links->len;
	g_autoptr(GArray) past = g_array_new (FALSE, FALSE, sizeof (Past));
	g_autoptr(GArray) fresh = g_array_new (FALSE, FALSE, sizeof (Span));
	g_autoptr(GArray) touched = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint             n;
	gint              x;
	gint              z;
	guint32           i;
	guint32           e;
	guint             k;

	/* what was there goes */
	for (z = lo[1]; z <= hi[1]; z++)
		for (x = lo[0]; x <= hi[0]; x++)
		{
			const guint c = (guint) (x + self->n[0] * z);

			for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
			{
				Past was;

				was.span = *SPAN (self, i);
				was.h = self->h[i];
				was.mx = self->mx[i];
				was.mz = self->mz[i];
				g_array_append_val (past, was);
				for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
				{
					const guint32 number = LINK_OF (self, e);
					Link         *l = LINK (self, number);
					guint32       other;

					if (l->a == l->b)
						continue;
					other = l->a == i ? l->b : l->a;
					g_array_append_val (touched, other);
					g_array_append_val (self->free_links, number);
					l->a = l->b = G_MAXUINT32;
				}
			}
		}
	for (k = 0; k < touched->len; k++)
	{
		guint32 to;

		i = g_array_index (touched, guint32, k);
		to = self->first_link[i];
		for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
		{
			const guint32 number = LINK_OF (self, e);

			if (LINK (self, number)->a != G_MAXUINT32)
				LINK_OF (self, to++) = number;
		}
		self->n_links[i] = to - self->first_link[i];
	}
	/* what is there now, in the same place when it fits */
	for (z = lo[1]; z <= hi[1]; z++)
		for (x = lo[0]; x <= hi[0]; x++)
		{
			const guint c = (guint) (x + self->n[0] * z);
			guint32     first;

			g_array_set_size (fresh, 0);
			scan_column (self, x, z, fresh);
			self->n_live += fresh->len;
			self->n_live -= self->column_n[c];
			for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
			{
				memset (SPAN (self, i), 0, sizeof (Span));
				self->n_links[i] = 0;
				self->h[i] = self->mx[i] = self->mz[i] = self->old_h[i] = 0.0;
				self->active[i] = 0;
			}
			if (fresh->len > self->column_room[c])
			{
				self->column[c] = self->spans->len;
				self->column_room[c] = fresh->len + 1;
				g_array_set_size (self->spans, self->spans->len + fresh->len + 1);
				memset (SPAN (self, self->column[c]), 0, sizeof (Span) * (fresh->len + 1));
				resize_state (self);
			}
			self->column_n[c] = fresh->len;
			first = self->column[c];
			for (i = 0; i < fresh->len; i++)
			{
				const guint32 number = first + i;

				*SPAN (self, number) = g_array_index (fresh, Span, i);
				g_array_append_val (touched, number);
			}
		}
	for (k = 0, n = 0; k < self->wet->len; k++)
	{
		i = g_array_index (self->wet, guint32, k);
		if (self->active[i])
			g_array_index (self->wet, guint32, n++) = i;
	}
	g_array_set_size (self->wet, n);
	for (z = MAX (lo[1] - 1, 0); z <= hi[1]; z++)
		for (x = MAX (lo[0] - 1, 0); x <= hi[0]; x++)
		{
			const guint c = (guint) (x + self->n[0] * z);

			if (z >= lo[1] && x + 1 < self->n[0])
				scan_links (self, c, c + 1, 0);
			if (x >= lo[0] && z + 1 < self->n[2])
				scan_links (self, c, c + (guint) self->n[0], 1);
		}
	sort_in_links (self, links, touched);
	for (k = 0; k < touched->len; k++)
		relate (self, g_array_index (touched, guint32, k));

	/* the liquid */
	for (k = 0; k < past->len; k++)
	{
		const Past   *was = &g_array_index (past, Past, k);
		const Span   *s = &was->span;
		const guint   col = (guint) (s->x + self->n[0] * s->z);
		const gdouble v = was->h * s->area;
		const gdouble eta = s->floor + MIN (was->h, (gdouble) s->room);
		gint          to = -1;

		if (was->h == 0.0)
			continue;
		/* where its surface is now: in the same air, or below it where the
		 * floor has gone */
		for (i = self->column[col]; i < LAST_SPAN (self, col); i++)
		{
			const Span *t = SPAN (self, i);

			if (t->floor < eta + 0.01 && t->floor + t->room > s->floor)
				to = (gint) i;
		}
		if (to < 0)
		{
			self->left += v * cell - place_near (self, s->x, s->z, s->floor, eta, v * cell);
			continue;
		}
		self->h[to] += v / SPAN (self, to)->area;
		self->mx[to] += was->mx * s->area / SPAN (self, to)->area;
		self->mz[to] += was->mz * s->area / SPAN (self, to)->area;
		activate (self, (guint32) to);
	}
	disturb (self);
}

/* ==========================================================================
 * One step
 * ========================================================================== */

/* The flux between two states (depth, across, along): mass, across, along. */
static inline void
riemann (gdouble  g,
         gdouble  hl,
         gdouble  ul,
         gdouble  vl,
         gdouble  hr,
         gdouble  ur,
         gdouble  vr,
         gdouble *f)
{
	gdouble cl = sqrt (g * hl);
	gdouble cr = sqrt (g * hr);
	gdouble hs;
	gdouble us;
	gdouble sl;
	gdouble sr;
	gdouble sm;

	if (hr <= DRY)
	{
		/* a dam break onto dry ground: exact */
		if (ul - cl >= 0.0)
			hs = hl, us = ul;
		else if (ul + 2.0 * cl <= 0.0)
			hs = us = 0.0;
		else
		{
			us = (ul + 2.0 * cl) / 3.0;
			hs = us * us / g;
		}
		f[0] = hs * us;
		f[1] = hs * us * us + 0.5 * g * hs * hs;
		f[2] = f[0] * vl;
		return;
	}
	if (hl <= DRY)
	{
		riemann (g, hr, -ur, vr, 0.0, 0.0, 0.0, f);
		f[0] = -f[0];
		f[2] = -f[2];
		return;
	}
	us = 0.5 * (ul + ur) + cl - cr;
	hs = 0.5 * (cl + cr) + 0.25 * (ul - ur);
	hs = hs > 0.0 ? hs * hs / g : 0.0;
	sl = MIN (ul - cl, us - sqrt (g * hs));
	sr = MAX (ur + cr, us + sqrt (g * hs));
	if (sl >= 0.0)
	{
		f[0] = hl * ul;
		f[1] = hl * ul * ul + 0.5 * g * hl * hl;
		f[2] = f[0] * vl;
		return;
	}
	if (sr <= 0.0)
	{
		f[0] = hr * ur;
		f[1] = hr * ur * ur + 0.5 * g * hr * hr;
		f[2] = f[0] * vr;
		return;
	}
	f[0] = (sr * hl * ul - sl * hr * ur + sl * sr * (hr - hl)) / (sr - sl);
	f[1] = (sr * (hl * ul * ul + 0.5 * g * hl * hl) - sl * (hr * ur * ur + 0.5 * g * hr * hr) +
	        sl * sr * (hr * ur - hl * ul)) / (sr - sl);
	sm = (sl * hr * (ur - sr) - sr * hl * (ul - sl)) / (hr * (ur - sr) - hl * (ul - sl));
	f[2] = f[0] * (sm >= 0.0 ? vl : vr);
}

static inline gdouble
limit (gdouble a,
       gdouble b)
{
	gdouble c;

	if (a * b <= 0.0)
		return 0.0;
	/* monotonized central */
	c = 0.5 * (a + b);
	if (a > 0.0)
		return MIN (c, 2.0 * MIN (a, b));
	return MAX (c, 2.0 * MAX (a, b));
}

/* Whether friction in the liquid stops it before a wave has crossed a cell:
 * honey nearly always, water when it is thinner than a millimetre. */
static inline gboolean
creeps (LrgLiquidFlow *self,
        gdouble        depth)
{
	const gdouble nu = self->liquid->viscosity / self->liquid->density;

	return depth * depth * sqrt (self->gravity * depth) < 0.75 * nu * self->dx;
}

/* Flow through a sill, a gap, or an opening under water, per metre, from the
 * law for each: critical over a crest, Villemonte's factor when it is drowned,
 * an orifice when it is full. */
static gdouble
hydraulic (gdouble g,
           gdouble up,
           gdouble down,
           gdouble approach,
           gdouble sill,
           gdouble top,
           gboolean crest)
{
	gdouble h1 = up - sill + approach * approach / (2.0 * g);
	gdouble h2 = MAX (down - sill, 0.0);
	gdouble q;

	if (h1 <= 0.0)
		return 0.0;
	q = WEIR * sqrt (g) * h1 * sqrt (h1);
	if (h2 > 0.0)
	{
		gdouble r = h2 / h1;

		/* a broad crest is drowned only when the liquid on it stands at four
		 * fifths, a thin one earlier */
		if (crest)
			r = CLAMP ((r - 0.8) / 0.2, 0.0, 1.0);
		q *= r < 1.0 ? pow (1.0 - r * sqrt (r), 0.385) : 0.0;
	}
	if (up > top)
	{
		gdouble open = top - sill;
		gdouble middle = sill + 0.5 * open;
		gdouble drop;

		/* it shoots out against the level below only when that covers the
		 * opening; Villemonte's factor sees to it that equal levels rest */
		drop = up - middle - MAX (down - middle, 0.0) * CLAMP ((down - top) / (0.5 * open), 0.0, 1.0);

		q = MIN (q, ORIFICE * open * sqrt (2.0 * g * MAX (drop, 0.0)));
	}
	return q;
}

static void
find_slopes (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          k;

	for (k = first; k < last; k++)
	{
		const guint32 i = g_array_index (self->wet, guint32, k);
		const Span   *s = SPAN (self, i);
		const gdouble h = self->h[i];
		gdouble      *out = &self->slope[i * 6];
		guint         d;

		memset (out, 0, 6 * sizeof (gdouble));
		if (h < 0.002 || h > s->room)
			continue;
		for (d = 0; d < 2; d++)
		{
			const gint32 p = s->next[d * 2];
			const gint32 q = s->next[d * 2 + 1];
			const Span  *sp;
			const Span  *sq;
			gdouble      hp;
			gdouble      hq;

			if (p < 0 || q < 0)
				continue;
			hp = self->h[p];
			hq = self->h[q];
			sp = SPAN (self, p);
			sq = SPAN (self, q);
			if (hp < 0.002 || hq < 0.002 || hp > sp->room || hq > sq->room || 2.0 * fabs (sp->floor - s->floor) > MIN (h, hp) ||
			    2.0 * fabs (sq->floor - s->floor) > MIN (h, hq))
				continue;
			out[d * 3] = limit (s->floor + h - sp->floor - hp, sq->floor + hq - s->floor - h);
			/* a face keeps a third of the depth at least */
			out[d * 3] = CLAMP (out[d * 3], -1.3 * h, 1.3 * h);
			out[d * 3 + 1] = limit (self->mx[i] / h - self->mx[p] / hp, self->mx[q] / hq - self->mx[i] / h);
			out[d * 3 + 2] = limit (self->mz[i] / h - self->mz[p] / hp, self->mz[q] / hq - self->mz[i] / h);
		}
	}
}

/* Depth and velocity of a span at one of its sides, half a step ahead. */
static inline void
face_state (LrgLiquidFlow *self,
            guint32        i,
            guint          dir,
            gdouble        side,
            gdouble        half,      /* dt / (2 dx) */
            gdouble       *h,
            gdouble       *u,
            gdouble       *v)
{
	const gdouble *s = &self->slope[i * 6];
	gdouble        depth = self->h[i];
	gdouble        x;
	gdouble        z;
	gdouble        ux;
	gdouble        uz;

	if (depth <= DRY)
	{
		*h = depth;
		*u = *v = 0.0;
		return;
	}
	ux = self->mx[i] / depth;
	uz = self->mz[i] / depth;
	*h = depth + 0.5 * side * s[dir * 3] - half * (depth * (s[1] + s[5]) + ux * s[0] + uz * s[3]);
	x = ux + 0.5 * side * s[dir * 3 + 1] - half * (ux * s[1] + uz * s[4] + self->gravity * s[0]);
	z = uz + 0.5 * side * s[dir * 3 + 2] - half * (ux * s[2] + uz * s[5] + self->gravity * s[3]);
	if (*h < 0.0)
		*h = 0.0;
	*u = dir == 0 ? x : z;
	*v = dir == 0 ? z : x;
}

static void
link_flux (LrgLiquidFlow *self,
           Link          *l,
           gdouble        dt)
{
	const Span   *a = SPAN (self, l->a);
	const Span   *b = SPAN (self, l->b);
	const gdouble g = self->gravity;
	const gdouble ha = self->h[l->a];
	const gdouble hb = self->h[l->b];
	gdouble       film;
	gdouble       eta_a;
	gdouble       eta_b;
	gdouble       hi;
	gboolean      climb;
	gboolean      full;

	l->momentum[2] = 0.0;
	if (ha <= DRY && hb <= DRY)
	{
		l->q = 0.0;
		l->momentum[0] = l->momentum[1] = 0.0;
		return;
	}
	eta_a = head_of (a, ha);
	eta_b = head_of (b, hb);
	hi = MAX (eta_a, eta_b);
	/* Surface tension holds the edge of a puddle: 2 lc sin (angle / 2) for 40
	 * degrees */
	film = 0.684 * sqrt (self->liquid->surface_tension / (self->liquid->density * g));

	{
		/* a film: lubrication theory, q = g h3 / (3 nu) by the slope */
		const gdouble depth = hi - l->sill;

		if (depth > 0.0 && creeps (self, depth) && hi <= l->top && ha <= a->room && hb <= b->room)
		{
			const gdouble slope = CLAMP ((eta_a - eta_b) / self->dx, -1.0, 1.0);
			const gdouble brake = 3.0 * self->liquid->viscosity / (self->liquid->density * depth * depth);
			const gboolean held = (hb <= DRY && depth < film && b->floor > a->floor - 0.01f) ||
			                      (ha <= DRY && depth < film && a->floor > b->floor - 0.01f);

			l->q = held ? 0.0 : l->width * (l->q / l->width + dt * g * depth * slope) / (1.0 + dt * brake);
			l->momentum[0] = 0.5 * g * ha * ha * l->width;
			l->momentum[1] = 0.5 * g * hb * hb * l->width;
			return;
		}
	}
	/* up onto a step that is high for the liquid on it, as over a broad weir */
	climb = !l->narrow && l->sill - (eta_a > eta_b ? a->floor : b->floor) > MAX (0.1, 0.5 * (hi - l->sill));

	full = ha > 0.95 * a->room || hb > 0.95 * b->room;
	if (l->narrow || climb || hi > l->top || full)
	{
		/* pressure at rest on both sides, and flow by the difference of the
		 * heads, not faster than the opening lets it */
		gdouble depth = MIN (hi, (gdouble) l->top) - l->sill;
		gdouble diff = eta_a - eta_b;
		gdouble w = l->width;
		gdouble q = 0.0;

		if (depth > 0.0 && (ha > film || hb > film))
		{
			const Span   *up = diff > 0.0 ? a : b;
			/* liquid that comes from under a higher ceiling draws together */
			gboolean      narrow = l->narrow || climb || l->top < up->floor + up->room - 0.02f;
			/* the laws below have losses of their own; the hammer of a full
			 * pipe is taken out of rooms, whose walls and air bubbles do that */
			const gdouble loss = 0.05;
			gdouble       fall = CLAMP (diff, -hi + l->sill, hi - l->sill);
			gdouble       most;

			q = (l->q + dt * g * depth * fall / self->dx) /
			    (1.0 + dt * (loss * fabs (l->q) / (2.0 * depth * self->dx) + (full ? 2.0 : 0.0)));
			if (narrow)
			{
				gdouble u = diff > 0.0 ? (l->dir == 0 ? self->mx[l->a] : self->mz[l->a]) / MAX (ha, 0.01)
				                       : -(l->dir == 0 ? self->mx[l->b] : self->mz[l->b]) / MAX (hb, 0.01);

				u = CLAMP (u, 0.0, 3.0);
				most = diff > 0.0 ? hydraulic (g, eta_a, eta_b, u, l->sill, l->top, climb)
				                  : hydraulic (g, eta_b, eta_a, u, l->sill, l->top, climb);
				if (q * diff <= 0.0)
					most = 0.5 * fabs (q);
				q = CLAMP (q, -most, most);
			}
		}
		l->q = q * w;
		l->momentum[0] = 0.5 * g * ha * ha * w;
		l->momentum[1] = 0.5 * g * hb * hb * w;
		if (q > 0.0)
		{
			l->momentum[0] += l->q * (l->dir == 0 ? self->mx[l->a] : self->mz[l->a]) / MAX (ha, 0.005);
			l->momentum[1] += l->q * MIN (q / MAX (depth, 0.005), 6.0);
		}
		else if (q < 0.0)
		{
			l->momentum[1] += l->q * (l->dir == 0 ? self->mx[l->b] : self->mz[l->b]) / MAX (hb, 0.005);
			l->momentum[0] += l->q * MAX (q / MAX (depth, 0.005), -6.0);
		}
		return;
	}
	{
		const gdouble half = 0.5 * dt / self->dx;
		gdouble       hl;
		gdouble       ul;
		gdouble       vl;
		gdouble       hr;
		gdouble       ur;
		gdouble       vr;
		gdouble       dl;
		gdouble       dr;
		gdouble       f[3];

		face_state (self, l->a, l->dir, 1.0, half, &hl, &ul, &vl);
		face_state (self, l->b, l->dir, -1.0, half, &hr, &ur, &vr);
		dl = MAX (a->floor + hl - l->sill, 0.0);
		dr = MAX (b->floor + hr - l->sill, 0.0);
		if ((dr <= DRY && dl < (b->floor > a->floor - 0.01f ? film : 0.2 * film)) ||
		    (dl <= DRY && dr < (a->floor > b->floor - 0.01f ? film : 0.2 * film)))
			dl = dr = 0.0;
		if (dl <= DRY && dr <= DRY)
			f[0] = f[1] = f[2] = 0.0;
		else
			riemann (g, dl, ul, vl, dr, ur, vr, f);
		l->q = f[0] * l->width;
		l->momentum[0] = (f[1] + 0.5 * g * (hl * hl - dl * dl)) * l->width;
		l->momentum[1] = (f[1] + 0.5 * g * (hr * hr - dr * dr)) * l->width;
		l->momentum[2] = f[2] * l->width;
	}
}

/* Liquid that leaves through an open side of the place, or comes in. */
static void
outer_flux (LrgLiquidFlow *self,
            guint32        i,
            gdouble        dt)
{
	const Span *s = SPAN (self, i);
	gdouble    *sum = &self->sum[i * 4];
	const gdouble h = self->h[i];
	guint       side;

	for (side = 0; side < 4; side++)
	{
		const guint   dir = side / 2;
		const gdouble sign = side & 1 ? 1.0 : -1.0;
		gdouble       f[3];
		gdouble       u;
		gdouble       v;
		gdouble       other = 0.0;

		if (!(s->outside & (1u << side)))
			continue;
		if (self->outer)
			other = CLAMP (self->outer_level - s->floor, 0.0, (gdouble) s->room);
		if (h <= DRY && other <= DRY)
			continue;
		u = h > DRY ? sign * (dir == 0 ? self->mx[i] : self->mz[i]) / h : 0.0;
		v = h > DRY ? (dir == 0 ? self->mz[i] : self->mx[i]) / h : 0.0;
		riemann (self->gravity, MIN (h, (gdouble) s->room), u, v, other, 0.0, 0.0, f);
		if (f[0] > 0.0)
		{
			self->left += f[0] * dt * self->dx;
			sum[0] += f[0];
		}
		else
			self->added -= f[0] * dt * self->dx;
		sum[1] -= f[0];
		sum[2 + dir] -= sign * f[1];
		sum[3 - dir] -= f[2];
	}
}

/* Runs a pass over spans or links, on several threads when it is worth it. */
static void
run_pass (LrgLiquidFlow *self,
          guint          n,
          LrgWorkerFunc  func)
{
	if (n < 4 * GRAIN)
	{
		func (0, n, 0, self);
		return;
	}
	if (self->team == NULL)
		self->team = _lrg_worker_team_new (MIN (g_get_num_processors (), 8));
	_lrg_worker_team_run (self->team, n, GRAIN, func, self);
}

static void
flux_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          i;

	for (i = first; i < last; i++)
	{
		Link *l = LINK (self, g_array_index (self->busy, guint32, i));

		link_flux (self, l, self->dt);
		l->when = self->now;
		l->taken = 0;
	}
}

/* The share of what wants to leave each span that there is; and what its open
 * sides do, which outer_flux() left in the sums. */
static void
share_pass (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LrgLiquidFlow *self = data;
	const gdouble  k = self->dt / self->dx;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		gdouble       out = self->sum[s * 4];
		gdouble       have = self->h[s] * SPAN (self, s)->area;
		guint32       e;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link *l = LINK (self, LINK_OF (self, e));

			if (l->when == self->now)
				out += MAX (l->a == s ? l->q : -l->q, 0.0);
		}
		self->sum[s * 4] = out * k > have ? have / (out * k) : 1.0;
	}
}

static void
fall_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          i;

	for (i = first; i < last; i++)
	{
		Link         *l = LINK (self, g_array_index (self->busy, guint32, i));
		const guint32 to = l->q > 0.0 ? l->b : l->a;
		const gdouble share = self->sum[(l->q > 0.0 ? l->a : l->b) * 4];

		if (l->q == 0.0)
			continue;
		l->q *= share;
		l->momentum[2] *= share;
		if (l->sill - head_of (SPAN (self, to), self->h[to]) > 0.1)
		{
			if (l->fell != self->round)
			{
				l->fell = self->round;
				l->fallen = 0.0;
			}
			l->fallen += l->q * self->dt * self->dx;
		}
	}
}

/* Offers what falls to the one who asked for it. */
static void
offer_falls (LrgLiquidFlow *self)
{
	guint i;

	for (i = 0; i < self->busy->len; i++)
	{
		Link          *l = LINK (self, g_array_index (self->busy, guint32, i));
		const gdouble  q = l->q;
		const guint32  to = q > 0.0 ? l->b : l->a;
		const Span    *from = SPAN (self, q > 0.0 ? l->a : l->b);
		const gdouble  drop = l->sill - head_of (SPAN (self, to), self->h[to]);
		const gdouble  volume = fabs (q) * self->dx * self->dt;
		gdouble        crest;
		LrgLiquidFall  fall;
		guint          t;

		if (q == 0.0 || drop <= 0.05)
			continue;
		crest = cbrt (q * q / (self->gravity * l->width * l->width));
		memset (&fall, 0, sizeof fall);
		fall.position[0] = (gfloat) (self->origin[0] + (from->x + 0.5) * self->dx);
		fall.position[1] = (gfloat) (l->sill + 0.5 * crest);
		fall.position[2] = (gfloat) (self->origin[2] + (from->z + 0.5) * self->dx);
		fall.position[l->dir * 2] += (gfloat) (q > 0.0 ? 0.5 * self->dx : -0.5 * self->dx);
		/* the sheet at a free edge is 0.715 of the critical depth */
		fall.velocity[l->dir * 2] = (gfloat) (q / l->width / MAX (0.715 * crest, 1e-3));
		fall.width = (gfloat) (l->width * self->dx);
		fall.height = (gfloat) drop;
		fall.rate = (gfloat) (fabs (q) * self->dx);
		for (t = 0; t < self->takers->len && fall.rate > 0.0f && !l->taken; t++)
		{
			const Taker *taker = &g_array_index (self->takers, Taker, t);

			if (drop > taker->height && taker->func (&fall, (gfloat) volume, taker->data))
			{
				self->spilled += volume;
				l->taken = 1;
			}
		}
	}
}

/* New states: what came and went over all sides, walls, friction, wind. */
static void
state_pass (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LrgLiquidFlow *self = data;
	const gdouble  dt = self->dt;
	const gdouble  k = dt / self->dx;
	const gdouble  g = self->gravity;
	const gdouble  slow = 3.0 * self->liquid->viscosity / self->liquid->density;
	gdouble        fastest = self->fastest[worker];
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		const Span   *sp = SPAN (self, s);
		const gdouble before = self->h[s];
		gdouble      *sum = &self->sum[s * 4];
		gdouble       through[2] = { 0.0, 0.0 };
		gdouble       h;
		gdouble       speed;
		guint32       e;
		guint         side;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const gboolean mine = l->a == s;
			const gdouble  sign = mine ? -1.0 : 1.0;

			if (l->when != self->now)
				continue;
			through[l->dir] += 0.5 * l->q;
			sum[2 + l->dir] += sign * l->momentum[mine ? 0 : 1];
			/* what somebody else took does not arrive */
			if (l->taken && (l->q > 0.0) != mine)
				continue;
			sum[1] += sign * l->q;
			sum[3 - l->dir] += sign * l->momentum[2];
		}
		/* its walls send the liquid back */
		if (before > DRY)
		{
			const gdouble c = sqrt (g * before);

			for (side = 0; side < 4; side++)
			{
				const gdouble sign = side & 1 ? 1.0 : -1.0;
				gdouble       m = (side < 2 ? self->mx[s] : self->mz[s]) * sign;

				if (sp->wall[side] <= 0.0f || (sp->outside & (1u << side)))
					continue;
				sum[2 + side / 2] -= sign * sp->wall[side] *
				                     (0.5 * g * before * before + (m > 0.0 ? m * (2.0 * m / before + c) : 0.0));
			}
		}
		h = before + k * sum[1] / sp->area;
		self->next_h[s] = h;
		if (h < DRY * 10.0)
		{
			self->mx[s] = self->mz[s] = 0.0;
			continue;
		}
		self->mx[s] += k * sum[2] / sp->area;
		self->mz[s] += k * sum[3] / sp->area;
		if (h > 0.95 * sp->room || creeps (self, h))
		{
			/* a full pipe, a film: it moves as its links do */
			self->mx[s] = through[0];
			self->mz[s] = through[1];
		}
		speed = hypot (self->mx[s], self->mz[s]) / h;
		if (!creeps (self, h))
		{
			/* Manning's friction in turbulent flow, a film's in laminar */
			gdouble brake = slow / (h * h) + g * self->manning * self->manning * speed / (h * cbrt (h));
			gdouble keep = 1.0 / (1.0 + dt * brake);

			if (self->wind != NULL)
			{
				gfloat p[3];
				gfloat v[3] = { 0.0f, 0.0f, 0.0f };

				p[0] = (gfloat) (self->origin[0] + (sp->x + 0.5) * self->dx);
				p[1] = (gfloat) (sp->floor + h + 0.1);
				p[2] = (gfloat) (self->origin[2] + (sp->z + 0.5) * self->dx);
				self->wind (p, v, self->wind_data);
				{
					/* stress 1.2 kg/m3 x 0.0013 U2 (Large and Pond) */
					gdouble pull = dt * 1.2 * 0.0013 * hypot (v[0], v[2]) / self->liquid->density;

					self->mx[s] += pull * v[0];
					self->mz[s] += pull * v[2];
				}
			}
			if (speed > 25.0)
				keep *= 25.0 / speed;
			self->mx[s] *= keep;
			self->mz[s] *= keep;
		}
		fastest = MAX (fastest, speed);
	}
	self->fastest[worker] = fastest;
}

static gdouble
step (LrgLiquidFlow *self,
      gdouble        dt)
{
	const gdouble cell = self->dx * self->dx;
	gdouble       fastest = 0.0;
	guint         n = self->wet->len;
	guint         i;
	guint         j;

	self->dt = dt;
	self->now++;
	/* the links that can carry something, each once */
	g_array_set_size (self->busy, 0);
	for (j = 0; j < n; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		guint32       e;

		memset (&self->sum[s * 4], 0, 4 * sizeof (gdouble));
		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const guint32 number = LINK_OF (self, e);
			const Link   *l = LINK (self, number);

			if (l->a == s || !self->active[l->a])
				g_array_append_val (self->busy, number);
		}
		if (SPAN (self, s)->outside)
			outer_flux (self, s, dt);
	}
	run_pass (self, n, find_slopes);
	run_pass (self, self->busy->len, flux_pass);
	/* spans that become wet */
	for (i = 0; i < self->busy->len; i++)
	{
		const Link *l = LINK (self, g_array_index (self->busy, guint32, i));
		const guint32 to = l->q > 0.0 ? l->b : l->a;

		if (l->q != 0.0 && !self->active[to])
		{
			activate (self, to);
			memset (&self->sum[to * 4], 0, 4 * sizeof (gdouble));
			memset (&self->slope[to * 6], 0, 6 * sizeof (gdouble));
		}
	}
	n = self->wet->len;
	run_pass (self, n, share_pass);
	run_pass (self, self->busy->len, fall_pass);
	if (self->takers->len > 0)
		offer_falls (self);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		self->fastest[i] = 0.0;
	run_pass (self, self->wind != NULL ? MIN (n, 4 * GRAIN - 1) : n, state_pass);
	if (self->wind != NULL && n >= 4 * GRAIN)
		/* the wind is asked for on this thread only */
		state_pass (4 * GRAIN - 1, n, 0, self);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		fastest = MAX (fastest, self->fastest[i]);
	for (j = 0; j < n; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		gdouble       h = self->next_h[s];

		if (h < 0.0)
		{
			/* rounding, or an open side that asked for too much */
			self->left += h * SPAN (self, s)->area * cell;
			h = 0.0;
		}
		self->h[s] = h;
	}
	return fastest;
}

/* The longest step the waves allow. */
static gdouble
find_step (LrgLiquidFlow *self)
{
	gdouble most = 1e-6;
	guint   j;

	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		const Span   *sp = SPAN (self, s);
		const gdouble h = self->h[s];
		gdouble       c;

		if (h <= DRY)
			continue;
		if (h > sp->room)
			c = sqrt (self->gravity * sp->room / SLOT) / sqrt (MIN (sp->area, 1.0f));
		else
			c = (MAX (fabs (self->mx[s]), fabs (self->mz[s])) / h + sqrt (self->gravity * h)) /
			    CLAMP (sp->area, 0.8f, 1.0f);
		most = MAX (most, c);
	}
	return COURANT * self->dx / most;
}

/* Spans that dried and whose neighbours did are let go. */
static void
drop_dry (LrgLiquidFlow *self)
{
	guint n = 0;
	guint j;

	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);

		if (self->h[s] > 0.0)
			g_array_index (self->wet, guint32, n++) = s;
		else
		{
			self->active[s] = 0;
			self->mx[s] = self->mz[s] = 0.0;
		}
	}
	g_array_set_size (self->wet, n);
}

/* ==========================================================================
 * Pouring in and taking out
 * ========================================================================== */

/* The spans under a circle, with weights that add up to their area. */
static void
spans_under (LrgLiquidFlow *self,
             const gfloat  *point,
             gdouble        radius,
             GArray        *out)
{
	const gint x0 = (gint) floor ((point[0] - radius - self->origin[0]) / self->dx);
	const gint x1 = (gint) floor ((point[0] + radius - self->origin[0]) / self->dx);
	const gint z0 = (gint) floor ((point[2] - radius - self->origin[2]) / self->dx);
	const gint z1 = (gint) floor ((point[2] + radius - self->origin[2]) / self->dx);
	gint       middle = span_near (self, point);
	gint       x;
	gint       z;

	g_array_set_size (out, 0);
	if (middle < 0)
		return;
	for (z = MAX (z0, 0); z <= MIN (z1, self->n[2] - 1); z++)
	{
		for (x = MAX (x0, 0); x <= MIN (x1, self->n[0] - 1); x++)
		{
			gdouble dx = self->origin[0] + (x + 0.5) * self->dx - point[0];
			gdouble dz = self->origin[2] + (z + 0.5) * self->dx - point[2];
			gint    s;

			if (dx * dx + dz * dz > radius * radius)
				continue;
			s = span_at (self, x, z, point[1]);
			/* not behind a parapet or on the storey below */
			if (s >= 0 && s != middle && fabsf (SPAN (self, s)->floor - SPAN (self, middle)->floor) < 0.5f)
			{
				guint32 i = (guint32) s;

				g_array_append_val (out, i);
			}
		}
	}
	{
		guint32 i = (guint32) middle;

		g_array_append_val (out, i);
	}
}

/* Adds or takes a volume; returns what was done. */
static gdouble
change_volume (LrgLiquidFlow *self,
               const gfloat  *point,
               gdouble        radius,
               gdouble        volume,
               const gfloat  *velocity)
{
	g_autoptr(GArray) under = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gdouble     cell = self->dx * self->dx;
	gdouble           area = 0.0;
	gdouble           have = 0.0;
	guint             i;

	spans_under (self, point, radius, under);
	if (under->len == 0)
		return 0.0;
	for (i = 0; i < under->len; i++)
	{
		guint32 s = g_array_index (under, guint32, i);

		area += SPAN (self, s)->area * cell;
		have += self->h[s] * SPAN (self, s)->area * cell;
	}
	if (volume < 0.0)
		volume = MAX (volume, -have);
	for (i = 0; i < under->len; i++)
	{
		guint32 s = g_array_index (under, guint32, i);
		gdouble before = self->h[s];
		gdouble dh = volume > 0.0 ? volume / area : (have > 0.0 ? before * volume / have : 0.0);

		self->h[s] = MAX (before + dh, 0.0);
		if (volume > 0.0)
		{
			activate (self, s);
			if (velocity != NULL)
			{
				self->mx[s] += dh * velocity[0];
				self->mz[s] += dh * velocity[2];
			}
		}
		else if (before > 0.0)
		{
			self->mx[s] *= self->h[s] / before;
			self->mz[s] *= self->h[s] / before;
		}
	}
	return volume;
}

/* ==========================================================================
 * LrgLiquidField
 * ========================================================================== */

static gboolean
lrg_liquid_flow_sample (LrgLiquidField  *field,
                        const gfloat    *point,
                        LrgLiquidSample *out)
{
	LrgLiquidFlow *self = LRG_LIQUID_FLOW (field);
	gdouble        fx = (point[0] - self->origin[0]) / self->dx - 0.5;
	gdouble        fz = (point[2] - self->origin[2]) / self->dx - 0.5;
	gint           s = span_near (self, point);
	gint           x = (gint) floor (fx);
	gint           z = (gint) floor (fz);
	const Span    *own;
	gdouble        w = 0.0;
	gdouble        eta = 0.0;
	gdouble        ground = 0.0;
	gdouble        vx = 0.0;
	gdouble        vz = 0.0;
	guint          k;

	if (s < 0 || self->h[s] <= DRY || !(fx > -1e6 && fx < 1e6 && fz > -1e6 && fz < 1e6))
		return FALSE;
	own = SPAN (self, s);
	if (point[1] < own->floor - 0.5f * self->dx - 0.5f)
		return FALSE;
	fx -= x;
	fz -= z;
	for (k = 0; k < 4; k++)
	{
		gdouble part = (k & 1 ? fx : 1.0 - fx) * (k & 2 ? fz : 1.0 - fz);
		gint    t = span_at (self, x + (gint) (k & 1), z + (gint) (k >> 1), point[1]);
		gdouble e;

		if (t < 0 || self->h[t] <= DRY)
			continue;
		e = SPAN (self, t)->floor + self->h[t];
		/* what stands on another level is another liquid */
		if (t != s && SPAN (self, t)->floor > own->floor + self->h[s])
			continue;
		w += part;
		eta += part * e;
		ground += part * SPAN (self, t)->floor;
		vx += part * self->mx[t] / MAX (self->h[t], 0.002);
		vz += part * self->mz[t] / MAX (self->h[t], 0.002);
	}
	out->floor = (gfloat) (w > 1e-6 ? ground / w : own->floor);
	out->surface = (gfloat) (w > 1e-6 ? eta / w : own->floor + self->h[s]);
	out->surface = MIN (out->surface, own->floor + own->room);
	out->velocity[0] = (gfloat) (w > 1e-6 ? vx / w : 0.0);
	out->velocity[1] = 0.0f;
	out->velocity[2] = (gfloat) (w > 1e-6 ? vz / w : 0.0);
	out->density = self->liquid->density;
	out->viscosity = self->liquid->viscosity;
	return TRUE;
}

static void
lrg_liquid_flow_push (LrgLiquidField *field,
                      const gfloat   *point,
                      gfloat          radius,
                      const gfloat   *impulse,
                      gfloat          volume)
{
	LrgLiquidFlow    *self = LRG_LIQUID_FLOW (field);
	g_autoptr(GArray) under = NULL;
	gdouble           want = volume;

	/* nothing to tell a still pool about */
	if (fabsf (volume) < 1e-7f && fabsf (impulse[0]) + fabsf (impulse[2]) < 1e-4f * self->liquid->density * radius * radius)
	{
		if (volume != 0.0f)
		{
			self->owed += volume;
			memcpy (self->owed_at, point, sizeof self->owed_at);
		}
		return;
	}
	if (self->still)
		disturb (self);
	want += self->owed;
	self->owed = 0.0;
	if (want != 0.0)
	{
		gdouble r = MAX ((gdouble) radius, 0.75 * self->dx);
		guint   i;

		for (i = 0; i < 6 && fabs (want) > 1e-12; i++, r *= 2.0)
		{
			gdouble done = change_volume (self, point, r, want, NULL);

			self->displaced += done;
			want -= done;
		}
		/* what is still missing is asked for again */
		self->owed = want;
		memcpy (self->owed_at, point, sizeof self->owed_at);
	}
	if (impulse[0] != 0.0f || impulse[2] != 0.0f)
	{
		gdouble mass = 0.0;
		guint   i;

		under = g_array_new (FALSE, FALSE, sizeof (guint32));
		spans_under (self, point, MAX ((gdouble) radius, 0.75 * self->dx), under);
		for (i = 0; i < under->len; i++)
		{
			guint32 s = g_array_index (under, guint32, i);

			mass += self->h[s] * SPAN (self, s)->area * self->dx * self->dx * self->liquid->density;
		}
		for (i = 0; i < under->len && mass > 0.0; i++)
		{
			guint32 s = g_array_index (under, guint32, i);
			gdouble k = self->h[s] / mass;

			/* no faster than what pushes could mean */
			self->mx[s] += CLAMP (impulse[0] * k, -2.0 * self->h[s], 2.0 * self->h[s]);
			self->mz[s] += CLAMP (impulse[2] * k, -2.0 * self->h[s], 2.0 * self->h[s]);
		}
	}
}

static void
lrg_liquid_flow_field_init (LrgLiquidFieldInterface *iface)
{
	iface->sample = lrg_liquid_flow_sample;
	iface->push = lrg_liquid_flow_push;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

/* The one from lrg_liquid_flow_set_spill(), or the one with @data. */
static void
drop_taker (LrgLiquidFlow *self,
            gboolean       set,
            gpointer       data)
{
	guint i;

	for (i = 0; i < self->takers->len; i++)
	{
		const Taker t = g_array_index (self->takers, Taker, i);

		if (t.set != set || (!set && t.data != data))
			continue;
		g_array_remove_index (self->takers, i);
		if (t.destroy != NULL)
			t.destroy (t.data);
		return;
	}
}

static void
lrg_liquid_flow_finalize (GObject *object)
{
	LrgLiquidFlow *self = LRG_LIQUID_FLOW (object);

	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	drop_taker (self, TRUE, NULL);
	g_array_unref (self->takers);
	g_clear_weak_pointer (&self->shown);
	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	lrg_liquid_free (self->liquid);
	g_clear_pointer (&self->spans, g_array_unref);
	g_clear_pointer (&self->links, g_array_unref);
	g_array_unref (self->wet);
	g_array_unref (self->busy);
	g_clear_pointer (&self->team, _lrg_worker_team_free);
	g_array_unref (self->sources);
	g_array_unref (self->falls);
	g_free (self->column);
	g_free (self->column_n);
	g_free (self->column_room);
	g_free (self->first_link);
	g_free (self->n_links);
	g_free (self->link_room);
	g_array_unref (self->link_of);
	g_array_unref (self->free_links);
	g_free (self->h);
	g_free (self->mx);
	g_free (self->mz);
	g_free (self->old_h);
	g_free (self->next_h);
	g_free (self->slope);
	g_free (self->sum);
	g_free (self->active);
	G_OBJECT_CLASS (lrg_liquid_flow_parent_class)->finalize (object);
}

static void
lrg_liquid_flow_class_init (LrgLiquidFlowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_flow_finalize;
}

static void
lrg_liquid_flow_init (LrgLiquidFlow *self)
{
	self->wet = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->busy = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->sources = g_array_new (FALSE, FALSE, sizeof (Source));
	self->falls = g_array_new (FALSE, FALSE, sizeof (LrgLiquidFall));
	self->takers = g_array_new (FALSE, FALSE, sizeof (Taker));
	self->spans = g_array_new (FALSE, FALSE, sizeof (Span));
	self->links = g_array_new (FALSE, FALSE, sizeof (Link));
	self->link_of = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->free_links = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->gravity = 9.81;
	self->manning = 0.012;
}

LrgLiquidFlow *
lrg_liquid_flow_new (const LrgLiquid *liquid,
                     LrgAirSnapshot  *snapshot,
                     guint            level,
                     const gfloat    *min,
                     const gfloat    *max)
{
	LrgLiquidFlow *self;
	gfloat         origin[3];
	guint          n[3];
	guint          k;

	g_return_val_if_fail (snapshot != NULL && level < LRG_AIR_N_LEVELS, NULL);
	self = g_object_new (LRG_TYPE_LIQUID_FLOW, NULL);
	self->liquid = liquid != NULL ? lrg_liquid_copy (liquid) : lrg_liquid_new_preset (NULL);
	self->snapshot = lrg_air_snapshot_ref (snapshot);
	self->level = level;
	self->dx = lrg_air_snapshot_get_cell_size (snapshot, level);
	lrg_air_snapshot_get_origin (snapshot, origin);
	lrg_air_snapshot_get_n_cells (snapshot, level, n);
	for (k = 0; k < 3; k++)
	{
		gint lo = 0;
		gint hi = (gint) n[k];

		if (min != NULL)
			lo = CLAMP ((gint) floor ((min[k] - origin[k]) / self->dx + 1e-3), 0, (gint) n[k] - 1);
		if (max != NULL)
			hi = CLAMP ((gint) ceil ((max[k] - origin[k]) / self->dx - 1e-3), lo + 1, (gint) n[k]);
		self->lo[k] = lo;
		self->n[k] = hi - lo;
		self->origin[k] = origin[k] + lo * self->dx;
	}
	build (self);
	return self;
}

void
lrg_liquid_flow_set_snapshot (LrgLiquidFlow  *self,
                              LrgAirSnapshot *snapshot)
{
	gfloat   lo[3];
	gfloat   hi[3];
	gint     from[2];
	gint     to[2];
	guint64  known;
	guint    k;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	g_return_if_fail (snapshot != NULL);
	known = lrg_air_snapshot_get_serial (self->snapshot);
	if (snapshot == self->snapshot)
		return;
	lrg_air_snapshot_ref (snapshot);
	lrg_air_snapshot_unref (self->snapshot);
	self->snapshot = snapshot;
	if (!lrg_air_snapshot_get_changed_box (snapshot, known, lo, hi))
		return;
	for (k = 0; k < 2; k++)
	{
		from[k] = MAX ((gint) floor ((lo[k * 2] - self->origin[k * 2]) / self->dx), 0);
		to[k] = MIN ((gint) ceil ((hi[k * 2] - self->origin[k * 2]) / self->dx), self->n[k * 2] - 1);
		if (from[k] > to[k])
			return;
	}
	rebuild (self, from, to);
}

LrgAirSnapshot *
lrg_liquid_flow_get_snapshot (LrgLiquidFlow *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	return self->snapshot;
}

const LrgLiquid *
lrg_liquid_flow_get_liquid (LrgLiquidFlow *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	return self->liquid;
}

void
lrg_liquid_flow_set_gravity (LrgLiquidFlow *self,
                             gfloat         gravity)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	g_return_if_fail (gravity > 0.0f);
	self->gravity = gravity;
	disturb (self);
}

void
lrg_liquid_flow_set_roughness (LrgLiquidFlow *self,
                               gfloat         manning)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	self->manning = MAX (manning, 0.0f);
}

void
lrg_liquid_flow_set_outer_level (LrgLiquidFlow *self,
                                 gboolean       enabled,
                                 gfloat         level)
{
	guint i;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	self->outer = enabled;
	self->outer_level = level;
	for (i = 0; enabled && i < self->spans->len; i++)
	{
		const Span *s = SPAN (self, i);

		if (s->outside && s->floor < level)
			activate (self, i);
	}
	disturb (self);
}

void
lrg_liquid_flow_set_rain (LrgLiquidFlow *self,
                          gfloat         rate)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	self->rain = MAX (rate, 0.0f) / 3.6e6;
	disturb (self);
}

void
lrg_liquid_flow_set_wind (LrgLiquidFlow      *self,
                          LrgAirVelocityFunc  func,
                          gpointer            user_data,
                          GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	self->wind = func;
	self->wind_data = user_data;
	self->wind_destroy = destroy;
	disturb (self);
}

void
lrg_liquid_flow_set_spill (LrgLiquidFlow      *self,
                           LrgLiquidSpillFunc  func,
                           gfloat              min_height,
                           gpointer            user_data,
                           GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	drop_taker (self, TRUE, NULL);
	if (func != NULL)
	{
		const Taker t = { func, MAX (min_height, 0.05f), user_data, destroy, TRUE };

		g_array_append_val (self->takers, t);
	}
	else if (destroy != NULL)
		destroy (user_data);
}

void
_lrg_liquid_flow_add_taker (LrgLiquidFlow      *self,
                            LrgLiquidSpillFunc  func,
                            gfloat              min_height,
                            gpointer            user_data)
{
	const Taker t = { func, MAX (min_height, 0.05f), user_data, NULL, FALSE };

	drop_taker (self, FALSE, user_data);
	g_array_append_val (self->takers, t);
}

void
_lrg_liquid_flow_remove_taker (LrgLiquidFlow *self,
                               gpointer       user_data)
{
	drop_taker (self, FALSE, user_data);
}

gfloat
lrg_liquid_flow_add_volume (LrgLiquidFlow *self,
                            const gfloat  *point,
                            gfloat         radius,
                            gfloat         volume,
                            const gfloat  *velocity)
{
	gdouble done;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0f);
	g_return_val_if_fail (point != NULL, 0.0f);
	if (!isfinite (volume) || volume == 0.0f)
		return 0.0f;
	done = change_volume (self, point, radius, volume, velocity);
	if (done > 0.0)
		self->added += done;
	else
		self->left -= done;
	if (done != 0.0)
		disturb (self);
	return (gfloat) done;
}

gfloat
lrg_liquid_flow_fill (LrgLiquidFlow *self,
                      const gfloat  *point,
                      gfloat         surface)
{
	g_autoptr(GArray)  queue = NULL;
	g_autofree guint8 *seen = NULL;
	gdouble            volume = 0.0;
	gint               first;
	guint              head;
	guint32            i;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0f);
	g_return_val_if_fail (point != NULL, 0.0f);
	first = span_near (self, point);
	if (first < 0)
		return 0.0f;
	queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	seen = g_new0 (guint8, self->spans->len);
	i = (guint32) first;
	g_array_append_val (queue, i);
	seen[i] = 1;
	for (head = 0; head < queue->len; head++)
	{
		const Span *s;
		gdouble     want;
		guint32     e;

		i = g_array_index (queue, guint32, head);
		s = SPAN (self, i);
		want = MIN ((gdouble) surface - s->floor, (gdouble) s->room);
		if (want <= 0.0)
			continue;
		if (want > self->h[i])
		{
			volume += (want - self->h[i]) * s->area * self->dx * self->dx;
			self->h[i] = want;
			activate (self, i);
		}
		for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
		{
			const Link *l = LINK (self, LINK_OF (self, e));
			guint32     other = l->a == i ? l->b : l->a;

			if (l->sill < surface && !seen[other])
			{
				seen[other] = 1;
				g_array_append_val (queue, other);
			}
		}
	}
	self->added += volume;
	disturb (self);
	return (gfloat) volume;
}

guint
lrg_liquid_flow_add_source (LrgLiquidFlow *self,
                            const gfloat  *point,
                            gfloat         radius,
                            gfloat         rate,
                            const gfloat  *velocity)
{
	Source s;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0);
	g_return_val_if_fail (point != NULL, 0);
	memset (&s, 0, sizeof s);
	memcpy (s.point, point, sizeof s.point);
	if (velocity != NULL)
		memcpy (s.velocity, velocity, sizeof s.velocity);
	s.radius = MAX (radius, 0.0f);
	s.rate = rate;
	g_array_append_val (self->sources, s);
	disturb (self);
	return self->sources->len - 1;
}

void
lrg_liquid_flow_set_source_rate (LrgLiquidFlow *self,
                                 guint          source,
                                 gfloat         rate)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	g_return_if_fail (source < self->sources->len);
	g_array_index (self->sources, Source, source).rate = rate;
	disturb (self);
}

void
lrg_liquid_flow_set_source_point (LrgLiquidFlow *self,
                                  guint          source,
                                  const gfloat  *point)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	g_return_if_fail (source < self->sources->len);
	g_return_if_fail (point != NULL);
	memcpy (g_array_index (self->sources, Source, source).point, point, 3 * sizeof (gfloat));
}

static void
pour (LrgLiquidFlow *self,
      gdouble        dt)
{
	guint i;

	for (i = 0; i < self->sources->len; i++)
	{
		const Source *s = &g_array_index (self->sources, Source, i);
		gdouble       done;

		if (s->rate == 0.0)
			continue;
		done = change_volume (self, s->point, s->radius, s->rate * dt, s->velocity);
		if (done > 0.0)
			self->added += done;
		else
			self->left -= done;
	}
	if (self->rain > 0.0)
	{
		for (i = 0; i < self->spans->len; i++)
		{
			const Span *s = SPAN (self, i);

			if (!s->sky)
				continue;
			self->h[i] += self->rain * dt;
			self->added += self->rain * dt * s->area * self->dx * self->dx;
			activate (self, i);
		}
	}
	if (self->owed != 0.0)
	{
		gdouble done = change_volume (self, self->owed_at, self->dx * 4.0, self->owed, NULL);

		self->displaced += done;
		self->owed -= done;
	}
}

guint
lrg_liquid_flow_advance (LrgLiquidFlow *self,
                         gfloat         dt)
{
	gdouble  left = dt;
	gdouble  fastest = 0.0;
	gdouble  moved = 0.0;
	gdouble  ahead = 0.0;      /* seconds poured that have not yet flowed */
	gboolean pouring;
	guint    steps = 0;
	guint    i;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0);
	if (!(dt > 0.0f) || !isfinite (dt))
		return 0;
	pouring = self->rain > 0.0 || self->wind != NULL;
	for (i = 0; i < self->sources->len; i++)
		pouring |= g_array_index (self->sources, Source, i).rate != 0.0;
	if (self->still && !pouring)
	{
		g_array_set_size (self->falls, 0);
		return 0;
	}
	self->round++;
	for (i = 0; i < self->wet->len; i++)
	{
		guint32 s = g_array_index (self->wet, guint32, i);

		self->old_h[s] = self->h[s];
	}
	while (left > 1e-9 && steps < MAX_STEPS)
	{
		gdouble now = MIN (left, find_step (self));

		/* what comes in can shorten the step it was measured for: the rest
		 * counts for the next, so that a tap gives what it should */
		if (now > ahead)
		{
			pour (self, now - ahead);
			ahead = now;
			now = MIN (now, find_step (self));
		}
		fastest = step (self, now);
		left -= now;
		ahead -= now;
		steps++;
	}
	drop_dry (self);
	for (i = 0; i < self->wet->len; i++)
	{
		guint32 s = g_array_index (self->wet, guint32, i);

		moved = MAX (moved, fabs (self->h[s] - self->old_h[s]));
	}
	self->surface_dirty = TRUE;
	/* at rest: slower than 2 mm/s and no level moves 0.05 mm a second */
	if (!pouring && fastest < 0.002 && moved < 5e-5 * dt + 1e-9)
	{
		if (++self->calm >= 30)
		{
			self->still = TRUE;
			for (i = 0; i < self->wet->len; i++)
			{
				guint32 s = g_array_index (self->wet, guint32, i);

				self->mx[s] = self->mz[s] = 0.0;
			}
		}
	}
	else
		self->calm = 0;

	/* where it fell */
	g_array_set_size (self->falls, 0);
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		guint32       e;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const Span   *from;
			guint32       to;
			LrgLiquidFall fall;
			gdouble       q;
			gdouble       crest;

			if (l->fell != self->round || fabs (l->fallen) < 1e-7 * dt || (l->fallen > 0.0 ? l->a : l->b) != s)
				continue;
			from = SPAN (self, s);
			to = l->fallen > 0.0 ? l->b : l->a;
			memset (&fall, 0, sizeof fall);
			q = l->fallen / (dt * self->dx * l->width);
			crest = cbrt (q * q / self->gravity);
			fall.position[0] = (gfloat) (self->origin[0] + (from->x + 0.5) * self->dx);
			fall.position[1] = (gfloat) (l->sill + 0.5 * crest);
			fall.position[2] = (gfloat) (self->origin[2] + (from->z + 0.5) * self->dx);
			fall.position[l->dir * 2] += (gfloat) (q > 0.0 ? 0.5 * self->dx : -0.5 * self->dx);
			fall.velocity[l->dir * 2] = (gfloat) (q / MAX (0.715 * crest, 1e-3));
			fall.width = (gfloat) (l->width * self->dx);
			fall.height = (gfloat) (l->sill - SPAN (self, to)->floor - self->h[to]);
			fall.rate = (gfloat) (fabs (l->fallen) / dt);
			if (fall.height > 0.02f)
				g_array_append_val (self->falls, fall);
		}
	}
	return steps;
}

gboolean
lrg_liquid_flow_is_still (LrgLiquidFlow *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), TRUE);
	return self->still;
}

gdouble
lrg_liquid_flow_get_volume (LrgLiquidFlow *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0);
	for (i = 0; i < self->wet->len; i++)
	{
		guint32 s = g_array_index (self->wet, guint32, i);

		sum += self->h[s] * SPAN (self, s)->area;
	}
	return sum * self->dx * self->dx - self->displaced;
}

void
lrg_liquid_flow_get_passed_volume (LrgLiquidFlow *self,
                                   gdouble       *out_added,
                                   gdouble       *out_left,
                                   gdouble       *out_spilled)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	if (out_added != NULL)
		*out_added = self->added;
	if (out_left != NULL)
		*out_left = self->left;
	if (out_spilled != NULL)
		*out_spilled = self->spilled;
}

guint
lrg_liquid_flow_get_n_wet (LrgLiquidFlow *self,
                           guint         *out_cells)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0);
	for (i = 0; i < self->wet->len; i++)
		n += self->h[g_array_index (self->wet, guint32, i)] > 1e-4 ? 1u : 0u;
	if (out_cells != NULL)
		*out_cells = self->n_live;
	return n;
}

GArray *
lrg_liquid_flow_get_falls (LrgLiquidFlow *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	return self->falls;
}

/* ==========================================================================
 * What it looks like
 * ========================================================================== */

typedef struct
{
	GArray *positions;
	GArray *slopes;
	GArray *foam;
	GArray *indices;
} Skin;

static guint32
skin_vertex (Skin   *skin,
             gdouble x,
             gdouble y,
             gdouble z,
             gdouble sx,
             gdouble sz,
             gdouble foam)
{
	gfloat p[3];
	gfloat s[2];
	gfloat f = (gfloat) foam;

	p[0] = (gfloat) x;
	p[1] = (gfloat) y;
	p[2] = (gfloat) z;
	s[0] = (gfloat) sx;
	s[1] = (gfloat) sz;
	g_array_append_vals (skin->positions, p, 3);
	if (skin->slopes != NULL)
	{
		g_array_append_vals (skin->slopes, s, 2);
		g_array_append_val (skin->foam, f);
	}
	return skin->positions->len / 3 - 1;
}

static void
skin_quad (Skin   *skin,
           guint32 a,
           guint32 b,
           guint32 c,
           guint32 d)
{
	guint32 t[6];

	t[0] = a;
	t[1] = b;
	t[2] = c;
	t[3] = a;
	t[4] = c;
	t[5] = d;
	g_array_append_vals (skin->indices, t, 6);
}

/* The surface at a corner of a span: the middle of the spans that meet there
 * and reach each other. */
static void
corner (LrgLiquidFlow *self,
        guint32        i,
        gint           cx,
        gint           cz,
        gdouble       *y,
        gdouble       *sx,
        gdouble       *sz,
        gdouble       *foam)
{
	const Span *s = SPAN (self, i);
	gdouble     own = s->floor + MIN (self->h[i], (gdouble) s->room);
	gdouble     e[3];
	gint32      n[2];
	guint       k;

	*foam = 0.25 * self->old_h[i];
	n[0] = s->next[cx];
	n[1] = s->next[2 + cz];
	for (k = 0; k < 3; k++)
	{
		gint32 t = -1;

		if (k < 2)
			t = n[k];
		else
		{
			if (n[0] >= 0)
				t = SPAN (self, n[0])->next[2 + cz];
			if (t < 0 && n[1] >= 0)
				t = SPAN (self, n[1])->next[cx];
		}
		e[k] = own;
		if (t >= 0)
		{
			const Span *o = SPAN (self, t);
			gdouble     eta = o->floor + MIN (self->h[t], (gdouble) o->room);

			*foam += self->h[t] > DRY ? 0.25 * self->old_h[t] : 0.0;
			/* over an edge it falls, against a step it stops */
			if (eta > s->floor - 0.02 && o->floor < own + 0.001)
				e[k] = eta;
			else if (self->h[t] <= DRY && fabsf (o->floor - s->floor) < 0.05f)
				e[k] = o->floor;
		}
	}
	*y = 0.25 * (own + e[0] + e[1] + e[2]);
	*y = MAX (*y, s->floor + 0.0002);
	*sx = 0.5 * ((e[0] + e[2]) - (own + e[1])) / self->dx * (cx ? 1.0 : -1.0);
	*sz = 0.5 * ((e[1] + e[2]) - (own + e[0])) / self->dx * (cz ? 1.0 : -1.0);
}

static gdouble
foam_of (LrgLiquidFlow *self,
         guint32        i)
{
	gdouble h = self->h[i];
	gdouble u = hypot (self->mx[i], self->mz[i]) / MAX (h, 0.002);
	gdouble froude = u / sqrt (self->gravity * MAX (h, 0.002));

	/* white where it shoots and is deep enough to break */
	return CLAMP ((froude - 1.0) * 0.35, 0.0, 0.42) * CLAMP ((h - 0.02) / 0.10, 0.0, 1.0) * CLAMP (u / 2.5, 0.0, 1.0);
}

static void
build_skin (LrgLiquidFlow *self,
            Skin          *skin,
            gboolean       closed)
{
	guint j;

	/* the depths of the last step are not needed any more */
	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 i = g_array_index (self->wet, guint32, j);

		self->old_h[i] = foam_of (self, i);
	}
	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 i = g_array_index (self->wet, guint32, j);
		const Span   *s = SPAN (self, i);
		const gdouble x = self->origin[0] + s->x * self->dx;
		const gdouble z = self->origin[2] + s->z * self->dx;
		guint32       v[4];
		gdouble       y[4];
		gdouble       foam;
		guint         k;

		if (self->h[i] < 2e-4)
			continue;
		for (k = 0; k < 4; k++)
		{
			gdouble sx;
			gdouble sz;

			corner (self, i, (gint) (k & 1), (gint) (k >> 1), &y[k], &sx, &sz, &foam);
			v[k] = skin_vertex (skin, x + (k & 1) * self->dx, y[k], z + (k >> 1) * self->dx, sx, sz, foam);
		}
		skin_quad (skin, v[0], v[2], v[3], v[1]);
		if (closed)
		{
			static const guint8 edge[4][2] = { { 2, 0 }, { 1, 3 }, { 0, 1 }, { 3, 2 } };
			guint32             b[4];

			for (k = 0; k < 4; k++)
				b[k] = skin_vertex (skin, x + (k & 1) * self->dx, s->floor - 0.002, z + (k >> 1) * self->dx, 0.0, 0.0, 0.0);
			skin_quad (skin, b[0], b[1], b[3], b[2]);
			for (k = 0; k < 4; k++)
			{
				gint32 t = s->next[k];

				if (t >= 0 && self->h[t] >= 2e-4 && fabsf (SPAN (self, t)->floor - s->floor) < 0.001f)
					continue;
				skin_quad (skin, v[edge[k][0]], b[edge[k][0]], b[edge[k][1]], v[edge[k][1]]);
			}
		}
	}
	if (closed)
		return;
	/* sheets that fall over edges, as free fall shapes them */
	for (j = 0; j < self->falls->len; j++)
	{
		const LrgLiquidFall *f = &g_array_index (self->falls, LrgLiquidFall, j);
		gdouble              u = hypot (f->velocity[0], f->velocity[2]);
		gdouble              nx = u > 0.0 ? f->velocity[0] / u : 1.0;
		gdouble              nz = u > 0.0 ? f->velocity[2] / u : 0.0;
		gdouble              time = sqrt (2.0 * f->height / self->gravity);
		gdouble              half = 0.5 * f->width;
		guint32              last[2] = { 0, 0 };
		guint                k;

		if (f->rate < 1e-6f)
			continue;
		u = CLAMP (u, 0.15, 4.0);
		for (k = 0; k <= 6; k++)
		{
			gdouble t = time * sqrt (k / 6.0);
			gdouble x = f->position[0] + nx * u * t;
			gdouble y = f->position[1] - 0.5 * self->gravity * t * t;
			gdouble z = f->position[2] + nz * u * t;
			gdouble steep = MIN (self->gravity * t / u, 8.0);
			gdouble foam = 0.15 + 0.4 * k / 6.0;
			guint32 v[2];

			v[0] = skin_vertex (skin, x - nz * half, y, z + nx * half, -nx * steep, -nz * steep, foam);
			v[1] = skin_vertex (skin, x + nz * half, y, z - nx * half, -nx * steep, -nz * steep, foam);
			if (k > 0)
				skin_quad (skin, last[0], v[0], v[1], last[1]);
			last[0] = v[0];
			last[1] = v[1];
		}
	}
}

gboolean
lrg_liquid_flow_update_surface (LrgLiquidFlow   *self,
                                LrgWaterSurface *surface)
{
	Skin skin;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), FALSE);
	g_return_val_if_fail (LRG_IS_WATER_SURFACE (surface), FALSE);
	if (!self->surface_dirty && self->shown == surface)
		return FALSE;
	skin.positions = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), self->wet->len * 12);
	skin.slopes = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), self->wet->len * 8);
	skin.foam = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), self->wet->len * 4);
	skin.indices = g_array_sized_new (FALSE, FALSE, sizeof (guint32), self->wet->len * 6);
	build_skin (self, &skin, FALSE);
	lrg_water_surface_set_moving_mesh (surface, (const gfloat *) (gpointer) skin.positions->data, skin.positions->len,
	                                   (const gfloat *) (gpointer) skin.slopes->data,
	                                   (const gfloat *) (gpointer) skin.foam->data,
	                                   (const guint32 *) (gpointer) skin.indices->data, skin.indices->len);
	g_array_unref (skin.positions);
	g_array_unref (skin.slopes);
	g_array_unref (skin.foam);
	g_array_unref (skin.indices);
	g_set_weak_pointer (&self->shown, surface);
	self->surface_dirty = FALSE;
	return TRUE;
}

LrgMeshData *
lrg_liquid_flow_create_mesh (LrgLiquidFlow *self)
{
	LrgMeshData *mesh = NULL;
	Skin         skin = { NULL, NULL, NULL, NULL };

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	skin.positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	skin.indices = g_array_new (FALSE, FALSE, sizeof (guint32));
	build_skin (self, &skin, TRUE);
	if (skin.indices->len > 0)
		mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) skin.positions->data, skin.positions->len,
		                                         (const guint32 *) (gpointer) skin.indices->data, skin.indices->len, NULL);
	g_array_unref (skin.positions);
	g_array_unref (skin.indices);
	return mesh;
}

void
lrg_liquid_setup_surface (const LrgLiquid *self,
                          LrgWaterSurface *surface)
{
	GrlColor shallow;
	GrlColor deep;
	GrlColor foam = { 235, 240, 242, 255 };
	gfloat   dull;

	g_return_if_fail (self != NULL);
	g_return_if_fail (LRG_IS_WATER_SURFACE (surface));
	deep.r = (guint8) (CLAMP (self->color[0], 0.0f, 1.0f) * 255.0f);
	deep.g = (guint8) (CLAMP (self->color[1], 0.0f, 1.0f) * 255.0f);
	deep.b = (guint8) (CLAMP (self->color[2], 0.0f, 1.0f) * 255.0f);
	deep.a = 255;
	shallow = deep;
	/* foam of a coloured liquid has some of its colour */
	dull = MIN (self->absorption[1] / 50.0f, 0.6f);
	foam.r = (guint8) (foam.r + (deep.r - foam.r) * dull);
	foam.g = (guint8) (foam.g + (deep.g - foam.g) * dull);
	foam.b = (guint8) (foam.b + (deep.b - foam.b) * dull);
	lrg_water_surface_set_colors (surface, &shallow, &deep, &foam);
	lrg_water_surface_set_absorption (surface, self->absorption[0], self->absorption[1], self->absorption[2]);
	lrg_water_surface_set_wave_count (surface, 0);
}

gfloat
lrg_liquid_wind_waves (LrgWaterSurface *surface,
                       const gfloat    *wind,
                       gfloat           fetch,
                       guint32          seed)
{
	const gdouble g = 9.81;
	gdouble       u;
	gdouble       x;
	gdouble       height;
	gdouble       peak;
	gdouble       length;
	gdouble       sum = 0.0;
	LrgWaterWave  wave;
	guint         i;

	g_return_val_if_fail (LRG_IS_WATER_SURFACE (surface), 0.0f);
	g_return_val_if_fail (wind != NULL, 0.0f);
	u = hypot (wind[0], wind[2]);
	if (u < 0.3 || !(fetch > 0.0f))
	{
		lrg_water_surface_set_wave_count (surface, 0);
		lrg_water_surface_set_extra_waves (surface, NULL, 0);
		lrg_water_surface_set_ripples (surface, 0.0f, 4.0f, 0.25f);
		return 0.0f;
	}
	/* a sea is full grown at 22000 u2 / g (Pierson and Moskowitz) */
	x = MIN (g * fetch / (u * u), 2.2e4);
	height = 1.6e-3 * sqrt (x) * u * u / g;
	peak = u / g / 3.5 * cbrt (x);
	length = g * peak * peak / (2.0 * G_PI);
	/* the engine asks for the sum of the amplitudes; the significant height is
	 * four standard deviations, so make waves, measure, and make them again */
	lrg_water_surface_generate_waves (surface, seed, 32, wind[0], wind[2], 0.5f, (gfloat) MAX (length * 0.08, 0.05),
	                                  (gfloat) (length * 1.3), (gfloat) height, 0.25f);
	for (i = 0; lrg_water_surface_get_wave (surface, i, &wave) && i < lrg_water_surface_get_wave_count (surface); i++)
		sum += 0.5 * wave.amplitude * wave.amplitude;
	for (i = 0; lrg_water_surface_get_extra_wave (surface, i, &wave); i++)
		sum += 0.5 * wave.amplitude * wave.amplitude;
	if (sum > 0.0)
		lrg_water_surface_generate_waves (surface, seed, 32, wind[0], wind[2], 0.5f,
		                                  (gfloat) MAX (length * 0.08, 0.05), (gfloat) (length * 1.3),
		                                  (gfloat) (height * height / (4.0 * sqrt (sum))), 0.25f);
	lrg_water_surface_set_ripples (surface, (gfloat) sqrt (0.003 + 5.12e-3 * u), 2.0f, (gfloat) (0.03 * u));
	return (gfloat) height;
}

/* ==========================================================================
 * What the air takes for a floor
 * ========================================================================== */

static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	const guint64 x = *(const guint64 *) a;
	const guint64 y = *(const guint64 *) b;

	return x < y ? -1 : x > y;
}

static guint64
deep_key (gint   x,
          gint   z,
          gint32 floor)
{
	return ((guint64) (guint16) x << 48) | ((guint64) (guint16) z << 32) | (guint32) floor;
}

void
_lrg_liquid_flow_find_pools (LrgLiquidFlow *self,
                             gdouble        least,
                             gdouble        step,
                             GArray        *out)
{
	g_autofree guint8   *seen = NULL;
	g_autoptr(GArray)    queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint                w;

	g_array_set_size (out, 0);
	if (self->spans->len == 0)
		return;
	seen = g_malloc0 (self->spans->len);
	for (w = 0; w < self->wet->len; w++)
	{
		const guint32          first = g_array_index (self->wet, guint32, w);
		g_autoptr(GHashTable)  cells = NULL;
		g_autoptr(GArray)      deep = NULL;
		gdouble                sum = 0.0;
		gdouble                area = 0.0;
		gdouble                level;
		guint                  i;

		if (seen[first] || self->h[first] < least)
			continue;
		/* all that stands at one height, waves aside */
		g_array_set_size (queue, 0);
		g_array_append_val (queue, first);
		seen[first] = 1;
		for (i = 0; i < queue->len; i++)
		{
			const guint32 s = g_array_index (queue, guint32, i);
			const gdouble eta = SPAN (self, s)->floor + self->h[s];
			guint32       e;

			sum += eta * SPAN (self, s)->area;
			area += SPAN (self, s)->area;
			for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
			{
				const Link   *l = LINK (self, LINK_OF (self, e));
				const guint32 t = l->a == s ? l->b : l->a;

				if (seen[t] || self->h[t] < least || fabs (SPAN (self, t)->floor + self->h[t] - eta) > 0.1)
					continue;
				seen[t] = 1;
				g_array_append_val (queue, t);
			}
		}
		level = floor (sum / MAX (area, 1e-6) / step + 0.1) * step;
		/* its columns as few boxes, over floors of one height */
		cells = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		deep = g_array_sized_new (FALSE, FALSE, sizeof (guint64), queue->len);
		for (i = 0; i < queue->len; i++)
		{
			const Span *sp = SPAN (self, g_array_index (queue, guint32, i));
			guint64     key = deep_key (sp->x, sp->z, (gint32) floor (sp->floor * 100.0 + 0.5));

			g_hash_table_insert (cells, g_memdup2 (&key, sizeof key), GUINT_TO_POINTER (g_array_index (queue, guint32, i) + 1u));
			g_array_append_val (deep, key);
		}
		g_array_sort (deep, compare_keys);
		for (i = 0; i < deep->len; i++)
		{
			const guint64 key = g_array_index (deep, guint64, i);
			const guint   found = GPOINTER_TO_UINT (g_hash_table_lookup (cells, &key));
			const Span   *sp;
			AirPool       pool;
			gint32        ground;
			gint          nx;
			gint          nz;
			gint          x;
			gint          z;
			gboolean      whole = TRUE;

			if (found == 0)
				continue;
			sp = SPAN (self, found - 1u);
			ground = (gint32) floor (sp->floor * 100.0 + 0.5);
			for (nz = 1;; nz++)
			{
				const guint64 next = deep_key (sp->x, sp->z + nz, ground);

				if (!g_hash_table_contains (cells, &next))
					break;
			}
			for (nx = 1;; nx++)
			{
				for (z = 0; z < nz && whole; z++)
				{
					const guint64 next = deep_key (sp->x + nx, sp->z + z, ground);

					whole = g_hash_table_contains (cells, &next);
				}
				if (!whole)
					break;
			}
			for (x = 0; x < nx; x++)
				for (z = 0; z < nz; z++)
				{
					const guint64 taken = deep_key (sp->x + x, sp->z + z, ground);

					g_hash_table_remove (cells, &taken);
				}
			/* full to the ceiling */
			pool.max[1] = (gfloat) (level > sp->floor + 0.95 * sp->room ? sp->floor + sp->room : level);
			pool.min[1] = sp->floor;
			if (pool.max[1] - pool.min[1] < 0.5 * least)
				continue;
			pool.min[0] = (gfloat) (self->origin[0] + sp->x * self->dx);
			pool.max[0] = (gfloat) (self->origin[0] + (sp->x + nx) * self->dx);
			pool.min[2] = (gfloat) (self->origin[2] + sp->z * self->dx);
			pool.max[2] = (gfloat) (self->origin[2] + (sp->z + nz) * self->dx);
			g_array_append_val (out, pool);
		}
	}
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

typedef struct
{
	gint32 x;
	gint32 z;
	gfloat floor;
	gfloat h;
	gfloat mx;
	gfloat mz;
} Column;

gchar *
_lrg_liquid_flow_to_text (LrgLiquidFlow *self)
{
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (Column));
	guint             i;

	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		const Span   *sp = SPAN (self, s);
		Column        c;

		if (self->h[s] <= DRY)
			continue;
		c.x = sp->x;
		c.z = sp->z;
		c.floor = sp->floor;
		c.h = (gfloat) self->h[s];
		c.mx = (gfloat) self->mx[s];
		c.mz = (gfloat) self->mz[s];
		g_array_append_val (all, c);
	}
	return g_base64_encode ((const guchar *) all->data, all->len * sizeof (Column));
}

gboolean
_lrg_liquid_flow_from_text (LrgLiquidFlow *self,
                            const gchar   *text)
{
	gsize              size = 0;
	g_autofree guchar *data = g_base64_decode (text, &size);
	const Column      *all = (const Column *) (gconstpointer) data;
	const guint        n = (guint) (size / sizeof (Column));
	guint              i;

	if (size % sizeof (Column) != 0)
		return FALSE;
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);

		self->left += self->h[s] * SPAN (self, s)->area * self->dx * self->dx;
		self->h[s] = self->mx[s] = self->mz[s] = 0.0;
	}
	for (i = 0; i < n; i++)
	{
		gint s;

		if (!isfinite (all[i].floor) || !isfinite (all[i].h) || !isfinite (all[i].mx) || !isfinite (all[i].mz) || all[i].h <= 0.0f)
			continue;
		s = span_at (self, all[i].x, all[i].z, all[i].floor + 0.01f);
		if (s < 0 || fabsf (SPAN (self, s)->floor - all[i].floor) > 0.05f)
			continue;
		self->h[s] = MIN (all[i].h, SPAN (self, s)->room);
		self->mx[s] = all[i].mx;
		self->mz[s] = all[i].mz;
		self->added += self->h[s] * SPAN (self, s)->area * self->dx * self->dx;
		activate (self, (guint32) s);
	}
	disturb (self);
	return TRUE;
}
