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
#include "lrg-liquid-private.h"
#include "lrg-liquid-flow-private.h"
#include "../core/lrg-worker-team-private.h"

G_DEFINE_BOXED_TYPE (LrgLiquidLoad, lrg_liquid_load, lrg_liquid_load_copy, lrg_liquid_load_free)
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
#define FASTEST    (25.0)   /* m/s: nothing on a floor flows faster */
#define MOST       (1e9)    /* m3 at once: more is a mistake */
#define CELSIUS    (273.15)
#define THINNEST   (2e-5)   /* m: a film this thin spreads no more */
#define MATTERS    (LRG_LIQUID_FLOW_MAX_MATTERS)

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
	gfloat  sill;
	gfloat  top;
	gfloat  width;       /* in cells */
} Link;

/* What flows through a link.  Most never carry anything, and memory nobody has
 * written to costs nothing. */
typedef struct
{
	gdouble q;           /* m2/s from a to b */
	gdouble momentum[3]; /* of a and b across, and along the edge */
	gdouble fallen;      /* m3 */
	guint32 fell;        /* the advance @fallen is of */
	guint32 when;        /* the step the rest is of */
	guint8  taken;       /* somebody else took what falls */
} Flux;

/* What a metre squared of floor has with its liquid. */
enum
{
	CARGO_MATTER,                             /* kg/m2, floating, */
	CARGO_BED = MATTERS, /* and lying on the floor */
	CARGO_HEAT = 2 * MATTERS,    /* degrees Celsius with the heat of melting, times metres */
	CARGO_FILM,                               /* metres of the liquid on top */
	CARGO_AGE,                                /* times when it was poured, s */
	N_CARGO
};

typedef struct
{
	gfloat  point[3];
	gfloat  radius;
	gdouble rate;
	gfloat  velocity[3];
	gboolean gone;       /* its number is for the next */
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
	guint              flux_room;      /* and links */
	Flux              *flux;           /* of every link */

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
	gdouble           *pushed;         /* m3 of it that bodies displace */
	gfloat            *gust;           /* 2: what the wind pulls, m2/s2 */
	guint32           *gust_round;     /* the advance that is of */
	GArray            *wet;            /* guint32: spans to look at */
	GArray            *busy;           /* guint32: links with a wet end, */
	GArray            *front;          /* those that had one end dry when they came to it, */
	GArray            *rim;            /* and wet spans at an open side */
	gboolean           stale;          /* the three are to be made anew */
	guint32           *fell;           /* links that something fell over in this advance */
	gint               n_fell;
	guint32            gusts;          /* the advance the wind was asked in */
	guint32            now;            /* number of the step */
	guint32            round;          /* and of the advance */
	LrgWorkerTeam     *team;
	gdouble            dt;             /* of the step, for the workers */
	gdouble            fastest[64];
	gdouble            lost[64];       /* m3 */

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

	/* what it carries, once there is something */
	gdouble           *cargo;          /* N_CARGO a span */
	gdouble           *old_cargo;
	gdouble           *gone;           /* m2/s that left a span over open sides in this step */
	LrgLiquidMatter   *matters[MATTERS];
	guint              n_matters;
	LrgLiquid         *film;
	gdouble            film_pull;      /* how fast a film spreads: see spread_film() */
	gdouble            clock;          /* s, of films */
	gboolean           warm;           /* somebody asked for heat */
	gdouble            brought_heat;   /* K, of what is added from now on, 0: the liquid's own */
	gdouble            brought[MATTERS];     /* kg/m3 */
	gdouble            around[4];      /* air K, W/(m2 K), walls K, W/(m2 K) */
	gdouble            cargo_left[N_CARGO];    /* m3 times what it is: over open sides, and with falls */

	GArray            *falls;
	gboolean           still;
	guint              calm;           /* advances without movement */
	gboolean           surface_dirty;
	struct _Skin      *skin;           /* while it is made: for the workers */
	guint32           *seen;
	LrgWaterSurface   *shown;          /* weak: who got the mesh */
};

static void lrg_liquid_flow_field_init (LrgLiquidFieldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidFlow, lrg_liquid_flow, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, lrg_liquid_flow_field_init))

#define SPAN(self, i) (&g_array_index ((self)->spans, Span, (i)))
#define LINK(self, i) (&g_array_index ((self)->links, Link, (i)))
#define FLUX(self, i) (&(self)->flux[i])
#define LINK_OF(self, e) (g_array_index ((self)->link_of, guint32, (e)))
#define LAST_LINK(self, s) ((self)->first_link[s] + (self)->n_links[s])
#define LAST_SPAN(self, c) ((self)->column[c] + (self)->column_n[c])

LrgLiquidLoad *
lrg_liquid_load_copy (const LrgLiquidLoad *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_load_free (LrgLiquidLoad *self)
{
	g_free (self);
}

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
	guint32 e;

	if (self->active[i])
		return;
	self->active[i] = 1;
	g_array_append_val (self->wet, i);
	if (self->stale)
		return;
	/* its links, but for those another wet end has brought already */
	for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
	{
		const guint32 number = LINK_OF (self, e);
		const Link   *l = LINK (self, number);

		if (self->active[l->a == i ? l->b : l->a])
			continue;
		g_array_append_val (self->busy, number);
		g_array_append_val (self->front, number);
	}
	if (SPAN (self, i)->outside)
		g_array_append_val (self->rim, i);
}

/* All links with a wet end, each once. */
static void
find_busy_links (LrgLiquidFlow *self)
{
	guint j;

	g_array_set_size (self->busy, 0);
	g_array_set_size (self->front, 0);
	g_array_set_size (self->rim, 0);
	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		guint32       e;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const guint32 number = LINK_OF (self, e);
			const Link   *l = LINK (self, number);

			if (l->a != s && self->active[l->a])
				continue;
			g_array_append_val (self->busy, number);
			if (!self->active[l->a] || !self->active[l->b])
				g_array_append_val (self->front, number);
		}
		if (SPAN (self, s)->outside)
			g_array_append_val (self->rim, s);
	}
	self->stale = FALSE;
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
	const gdouble x = (p[0] - self->origin[0]) / self->dx;
	const gdouble z = (p[2] - self->origin[2]) / self->dx;

	if (!(x >= 0.0 && z >= 0.0 && x < self->n[0] && z < self->n[2]) || isnan (p[1]))
		return -1;
	return span_at (self, (gint) x, (gint) z, p[1]);
}

static gboolean
has_cargo (const gdouble *cargo)
{
	gint q;

	for (q = 0; q < N_CARGO; q++)
		if (cargo[q] != 0.0)
			return TRUE;
	return FALSE;
}

static gpointer
more_of (gpointer data,
         gsize    size,
         guint    old,
         guint    now)
{
	guint8 *more;

	/* large pieces come as pages that are nothing until they are written to */
	if (old == 0)
		return g_malloc0_n (now, size);
	more = g_realloc_n (data, now, size);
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
	self->pushed = more_of (self->pushed, sizeof (gdouble), old, n);
	self->gust = more_of (self->gust, sizeof (gfloat) * 2, old, n);
	self->gust_round = more_of (self->gust_round, sizeof (guint32), old, n);
	if (self->cargo != NULL)
	{
		self->cargo = more_of (self->cargo, sizeof (gdouble) * N_CARGO, old, n);
		self->old_cargo = more_of (self->old_cargo, sizeof (gdouble) * N_CARGO, old, n);
		self->gone = more_of (self->gone, sizeof (gdouble), old, n);
	}
}

/* Puts a volume as near to a span as there is room, for liquid a solid pushed
 * away. */
static gdouble
place_near (LrgLiquidFlow *self,
            gint           x,
            gint           z,
            gdouble        ground,
            gdouble        surface,
            gdouble        volume,
            gdouble        pushed,
            const gdouble *cargo)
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
			gint c;

			self->h[found[k]] += volume / (area * cell);
			for (c = 0; self->cargo != NULL && c < N_CARGO; c++)
				self->cargo[found[k] * N_CARGO + c] += cargo[c] / area;
			activate (self, (guint32) found[k]);
		}
		self->pushed[found[0]] += pushed;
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
	gdouble pushed;
	gdouble cargo[N_CARGO];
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
			memset (FLUX (self, number), 0, sizeof (Flux));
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
	if (kept > self->flux_room)
	{
		const guint room = kept + kept / 8 + 64;

		self->flux = more_of (self->flux, sizeof (Flux), self->flux_room, room);
		g_free (self->fell);
		self->fell = g_new (guint32, room);
		self->n_fell = 0;
		self->flux_room = room;
	}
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

	self->stale = TRUE;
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
				was.pushed = self->pushed[i];
				if (self->cargo != NULL)
					memcpy (was.cargo, &self->cargo[(gsize) i * N_CARGO], sizeof was.cargo);
				else
					memset (was.cargo, 0, sizeof was.cargo);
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
				self->h[i] = self->mx[i] = self->mz[i] = self->old_h[i] = self->pushed[i] = 0.0;
				if (self->cargo != NULL)
					memset (&self->cargo[(gsize) i * N_CARGO], 0, sizeof (gdouble) * N_CARGO);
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

		if (was->h == 0.0 && was->pushed == 0.0 && !has_cargo (was->cargo))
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
			gdouble lot[N_CARGO];
			gint    q;

			for (q = 0; q < N_CARGO; q++)
				lot[q] = was->cargo[q] * s->area;
			self->left += v * cell - place_near (self, s->x, s->z, s->floor, eta, v * cell, was->pushed, lot);
			continue;
		}
		self->h[to] += v / SPAN (self, to)->area;
		self->mx[to] += was->mx * s->area / SPAN (self, to)->area;
		self->mz[to] += was->mz * s->area / SPAN (self, to)->area;
		self->pushed[to] += was->pushed;
		{
			gint q;

			for (q = 0; self->cargo != NULL && q < N_CARGO; q++)
				self->cargo[(gsize) to * N_CARGO + q] += was->cargo[q] * s->area / SPAN (self, to)->area;
		}
		activate (self, (guint32) to);
	}
	self->stale = TRUE;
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
/* The kinematic viscosity of what stands on a floor, as warm as it is. */
static inline gdouble
nu_of (const LrgLiquidFlow *self,
       guint32              s)
{
	if (!self->warm || self->h[s] <= DRY)
		return self->liquid->viscosity / self->liquid->density;
	return exp (_lrg_liquid_log_viscosity (self->liquid, _lrg_liquid_temperature_of (self->liquid,
	                                                                                (gfloat) (self->cargo[(gsize) s * N_CARGO + CARGO_HEAT] / self->h[s] + CELSIUS)))) /
	       self->liquid->density;
}

static inline gboolean
creeps (LrgLiquidFlow *self,
        gdouble        nu,
        gdouble        depth)
{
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
		memset (&self->sum[i * 4], 0, 4 * sizeof (gdouble));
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
           const Link    *l,
           Flux          *flux,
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

	flux->momentum[2] = 0.0;
	/* what flowed when it was last wet is over */
	if (flux->when + 1u != self->now)
		flux->q = 0.0;
	if (ha <= DRY && hb <= DRY)
	{
		flux->q = 0.0;
		flux->momentum[0] = flux->momentum[1] = 0.0;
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

		const guint32 upper = eta_a > eta_b ? l->a : l->b;
		const gdouble nu = nu_of (self, upper);

		if (depth > 0.0 && creeps (self, nu, depth) && hi <= l->top && ha <= a->room && hb <= b->room)
		{
			const gdouble slope = CLAMP ((eta_a - eta_b) / self->dx, -1.0, 1.0);
			const gdouble brake = 3.0 * nu / (depth * depth);
			const gboolean held = (hb <= DRY && depth < film && b->floor > a->floor - 0.01f) ||
			                      (ha <= DRY && depth < film && a->floor > b->floor - 0.01f);

			flux->q = held ? 0.0 : l->width * (flux->q / l->width + dt * g * depth * slope) / (1.0 + dt * brake);
			flux->momentum[0] = 0.5 * g * ha * ha * l->width;
			flux->momentum[1] = 0.5 * g * hb * hb * l->width;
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
		gdouble shoot = 0.0;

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

			const gdouble was = flux->q / w;     /* per metre of the opening */

			q = (was + dt * g * depth * fall / self->dx) /
			    (1.0 + dt * (loss * fabs (was) / (2.0 * depth * self->dx) + (full ? 2.0 : 0.0)));
			if (narrow)
			{
				gdouble u = diff > 0.0 ? (l->dir == 0 ? self->mx[l->a] : self->mz[l->a]) / MAX (ha, 0.01)
				                       : -(l->dir == 0 ? self->mx[l->b] : self->mz[l->b]) / MAX (hb, 0.01);

				/* a gap down to the floor is a channel, not a thin crest */
				const gboolean crest = climb || l->sill <= MAX (a->floor, b->floor) + 0.03f;

				u = CLAMP (u, 0.0, 3.0);
				most = diff > 0.0 ? hydraulic (g, eta_a, eta_b, u, l->sill, l->top, crest)
				                  : hydraulic (g, eta_b, eta_a, u, l->sill, l->top, crest);
				/* what the surface has fallen by then is speed */
				shoot = sqrt (u * u + 2.0 * g * MIN (fabs (diff), depth));
				if (q * diff <= 0.0)
					most = 0.5 * fabs (q);
				q = CLAMP (q, -most, most);
			}
		}
		flux->q = q * w;
		flux->momentum[0] = 0.5 * g * ha * ha * w;
		flux->momentum[1] = 0.5 * g * hb * hb * w;
		if (q > 0.0)
		{
			flux->momentum[0] += flux->q * (l->dir == 0 ? self->mx[l->a] : self->mz[l->a]) / MAX (ha, 0.005);
			flux->momentum[1] += flux->q * MIN (MAX (q / MAX (depth, 0.005), shoot), 6.0);
		}
		else if (q < 0.0)
		{
			flux->momentum[1] += flux->q * (l->dir == 0 ? self->mx[l->b] : self->mz[l->b]) / MAX (hb, 0.005);
			flux->momentum[0] += flux->q * MAX (MIN (q / MAX (depth, 0.005), -shoot), -6.0);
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
		flux->q = f[0] * l->width;
		flux->momentum[0] = (f[1] + 0.5 * g * (hl * hl - dl * dl)) * l->width;
		flux->momentum[1] = (f[1] + 0.5 * g * (hr * hr - dr * dr)) * l->width;
		flux->momentum[2] = f[2] * l->width;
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
			if (self->cargo != NULL)
				self->gone[i] += f[0];
		}
		else
			self->added -= f[0] * dt * self->dx;
		sum[1] -= f[0];
		sum[2 + dir] -= sign * f[1];
		sum[3 - dir] -= f[2];
	}
}

static void remember_pass (guint first, guint last, guint worker, gpointer data);
static void moved_pass    (guint first, guint last, guint worker, gpointer data);
static void commit_pass   (guint first, guint last, guint worker, gpointer data);
static void wave_pass     (guint first, guint last, guint worker, gpointer data);

/* Runs a pass over spans or links, on several threads when it is worth it: that
 * is, when it takes a third of a millisecond at least.  Threads have to be
 * waited for, and on a busy machine one that has begun with a piece may be
 * stopped for some milliseconds before it is done with it. */
static void
run_pass (LrgLiquidFlow *self,
          guint          n,
          LrgWorkerFunc  func)
{
	const gboolean light = func == remember_pass || func == commit_pass || func == moved_pass || func == wave_pass;

	if (n < (light ? 65536u : 8192u))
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
		const guint32 number = g_array_index (self->busy, guint32, i);
		Flux         *flux = FLUX (self, number);

		link_flux (self, LINK (self, number), flux, self->dt);
		flux->when = self->now;
		flux->taken = 0;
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
			const Flux *flux = FLUX (self, LINK_OF (self, e));

			if (flux->when == self->now)
				out += MAX (l->a == s ? flux->q : -flux->q, 0.0);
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
		const Link   *l = LINK (self, g_array_index (self->busy, guint32, i));
		Flux         *flux = FLUX (self, g_array_index (self->busy, guint32, i));
		const guint32 to = flux->q > 0.0 ? l->b : l->a;
		const gdouble share = self->sum[(flux->q > 0.0 ? l->a : l->b) * 4];

		if (flux->q == 0.0)
			continue;
		flux->q *= share;
		flux->momentum[2] *= share;
		if (l->sill - head_of (SPAN (self, to), self->h[to]) > 0.1)
		{
			if (flux->fell != self->round)
			{
				flux->fell = self->round;
				flux->fallen = 0.0;
				self->fell[g_atomic_int_add (&self->n_fell, 1)] = g_array_index (self->busy, guint32, i);
			}
			flux->fallen += flux->q * self->dt * self->dx;
		}
	}
}

/* What a fall from a floor has with it. */
static void
load_fall (LrgLiquidFlow *self,
           guint32        from,
           LrgLiquidFall *fall)
{
	const gdouble *c;
	guint          k;

	fall->temperature = self->liquid->temperature;
	if (self->cargo == NULL || self->h[from] <= DRY)
		return;
	c = &self->cargo[(gsize) from * N_CARGO];
	fall->temperature = _lrg_liquid_temperature_of (self->liquid, (gfloat) (c[CARGO_HEAT] / self->h[from] + CELSIUS));
	for (k = 0; k < self->n_matters; k++)
		fall->matter[k] = (gfloat) (c[CARGO_MATTER + k] / self->h[from]);
}

/* Offers what falls to the one who asked for it. */
static void
offer_falls (LrgLiquidFlow *self)
{
	guint i;

	for (i = 0; i < self->busy->len; i++)
	{
		const Link    *l = LINK (self, g_array_index (self->busy, guint32, i));
		Flux          *flux = FLUX (self, g_array_index (self->busy, guint32, i));
		const gdouble  q = flux->q;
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
		load_fall (self, q > 0.0 ? l->a : l->b, &fall);
		for (t = 0; t < self->takers->len && fall.rate > 0.0f && !flux->taken; t++)
		{
			const Taker *taker = &g_array_index (self->takers, Taker, t);

			if (drop > taker->height && taker->func (&fall, (gfloat) volume, taker->data))
			{
				self->spilled += volume;
				flux->taken = 1;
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
	gdouble        fastest = self->fastest[worker];
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		const Span   *sp = SPAN (self, s);
		const gdouble before = self->h[s];
		const gdouble nu = nu_of (self, s);
		gdouble      *sum = &self->sum[s * 4];
		gdouble       through[2] = { 0.0, 0.0 };
		gdouble       h;
		gdouble       speed;
		guint32       e;
		guint         side;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const Flux   *flux = FLUX (self, LINK_OF (self, e));
			const gboolean mine = l->a == s;
			const gdouble  sign = mine ? -1.0 : 1.0;

			if (flux->when != self->now)
				continue;
			through[l->dir] += 0.5 * flux->q;
			sum[2 + l->dir] += sign * flux->momentum[mine ? 0 : 1];
			/* what somebody else took does not arrive */
			if (flux->taken && (flux->q > 0.0) != mine)
				continue;
			sum[1] += sign * flux->q;
			sum[3 - l->dir] += sign * flux->momentum[2];
		}
		/* its walls send the liquid back */
		if (before > DRY)
		{
			const gdouble c = sqrt (g * before);

			for (side = 0; side < 4; side++)
			{
				const gdouble sign = side & 1 ? 1.0 : -1.0;
				gdouble       m = (side < 2 ? self->mx[s] : self->mz[s]) * sign;
				/* All of the side presses back, but only what is before the
				 * liquid stops it: in a slit that is nothing. */
				const gdouble before_it = MAX (sp->wall[side] - 1.0 + MIN ((gdouble) sp->area, 1.0), 0.0);

				if (sp->wall[side] <= 0.0f || (sp->outside & (1u << side)))
					continue;
				sum[2 + side / 2] -= sign * (sp->wall[side] * 0.5 * g * before * before +
				                             (m > 0.0 ? before_it * m * (2.0 * m / before + c) : 0.0));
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
		if (h > 0.95 * sp->room || creeps (self, nu, h))
		{
			/* a full pipe, a film: it moves as its links do */
			self->mx[s] = through[0];
			self->mz[s] = through[1];
		}
		speed = sqrt (self->mx[s] * self->mx[s] + self->mz[s] * self->mz[s]) / h;
		if (!creeps (self, nu, h))
		{
			/* Manning's friction in turbulent flow, a film's in laminar */
			gdouble brake = 3.0 * nu / (h * h) + g * self->manning * self->manning * speed / (h * cbrtf ((gfloat) h));
			gdouble keep = 1.0 / (1.0 + dt * brake);

			if (self->wind != NULL)
			{
				self->mx[s] += dt * self->gust[s * 2];
				self->mz[s] += dt * self->gust[s * 2 + 1];
			}
			if (speed > FASTEST)
				keep *= FASTEST / speed;
			self->mx[s] *= keep;
			self->mz[s] *= keep;
		}
		fastest = MAX (fastest, speed);
	}
	self->fastest[worker] = fastest;
}

/* The wind over a span, asked for once an advance: air does not change within
 * a frame, and the question costs more than the answer is used for. */
static void
feel_wind (LrgLiquidFlow *self,
           guint32        s)
{
	const Span *sp = SPAN (self, s);
	gfloat      p[3];
	gfloat      v[3] = { 0.0f, 0.0f, 0.0f };
	gdouble     pull;

	self->gust_round[s] = self->round;
	p[0] = (gfloat) (self->origin[0] + (sp->x + 0.5) * self->dx);
	p[1] = (gfloat) (sp->floor + self->h[s] + 0.1);
	p[2] = (gfloat) (self->origin[2] + (sp->z + 0.5) * self->dx);
	/* under a ceiling it touches there is none */
	if (self->h[s] < 0.95 * sp->room)
		self->wind (p, v, self->wind_data);
	if (!isfinite (v[0]) || !isfinite (v[2]))
		v[0] = v[2] = 0.0f;
	v[0] = CLAMP (v[0], -100.0f, 100.0f);
	v[2] = CLAMP (v[2], -100.0f, 100.0f);
	/* stress 1.2 kg/m3 x 0.0013 U2 (Large and Pond) */
	pull = 1.2 * 0.0013 * hypot (v[0], v[2]) / self->liquid->density;
	self->gust[s * 2] = (gfloat) (pull * v[0]);
	self->gust[s * 2 + 1] = (gfloat) (pull * v[2]);
}

static void
commit_pass (guint    first,
             guint    last,
             guint    worker,
             gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);
		const gdouble h = self->next_h[s];

		/* below 0 by rounding, or an open side that asked for too much */
		if (h < 0.0)
			self->lost[worker] += h * SPAN (self, s)->area * self->dx * self->dx;
		self->h[s] = MAX (h, 0.0);
	}
}

/* What the liquid carries goes along with it: out of each floor as much of all
 * of it as of the liquid. */
static void
cargo_pass (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LrgLiquidFlow *self = data;
	const gdouble  k = self->dt / self->dx;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32  s = g_array_index (self->wet, guint32, j);
		const Span    *sp = SPAN (self, s);
		const gdouble *own = &self->old_cargo[(gsize) s * N_CARGO];
		gdouble       *now = &self->cargo[(gsize) s * N_CARGO];
		const gdouble  h = self->h[s];
		gdouble        out = self->gone[s];
		guint32        e;
		gint           q;

		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link *l = LINK (self, LINK_OF (self, e));
			const Flux *flux = FLUX (self, LINK_OF (self, e));
			const gdouble in = l->a == s ? -flux->q : flux->q;
			const guint32 from = l->a == s ? l->b : l->a;

			if (flux->when != self->now || flux->q == 0.0)
				continue;
			if (in < 0.0)
				out -= in;
			else if (!flux->taken && self->h[from] > 0.0)
				for (q = 0; q < N_CARGO; q++)
					if (q < CARGO_BED || q >= CARGO_HEAT)
						now[q] += k * in / sp->area * self->old_cargo[(gsize) from * N_CARGO + q] / self->h[from];
		}
		if (out > 0.0 && h > 0.0)
			for (q = 0; q < N_CARGO; q++)
				if (q < CARGO_BED || q >= CARGO_HEAT)
					now[q] -= own[q] * MIN (k * out / (sp->area * h), 1.0);
	}
}

/* The books of what left with open sides and with falls somebody took. */
static void
count_cargo_out (LrgLiquidFlow *self)
{
	const gdouble cell = self->dx * self->dt;
	guint         i;
	gint          q;

	for (i = 0; i < self->rim->len; i++)
	{
		const guint32 s = g_array_index (self->rim, guint32, i);

		for (q = 0; q < N_CARGO && self->gone[s] > 0.0 && self->h[s] > 0.0; q++)
			if (q < CARGO_BED || q >= CARGO_HEAT)
				self->cargo_left[q] += self->gone[s] * cell * self->old_cargo[(gsize) s * N_CARGO + q] / self->h[s];
		self->gone[s] = 0.0;
	}
	for (i = 0; i < self->busy->len && self->takers->len > 0; i++)
	{
		const Link   *l = LINK (self, g_array_index (self->busy, guint32, i));
		const Flux   *flux = FLUX (self, g_array_index (self->busy, guint32, i));
		const guint32 from = flux->q > 0.0 ? l->a : l->b;

		for (q = 0; q < N_CARGO && flux->taken && self->h[from] > 0.0; q++)
			if (q < CARGO_BED || q >= CARGO_HEAT)
				self->cargo_left[q] += fabs (flux->q) * cell * self->old_cargo[(gsize) from * N_CARGO + q] / self->h[from];
	}
}

/* A film of something lighter runs apart over the liquid by its weight, held
 * back by the skin of liquid that it drags along.  That skin grows with the
 * root of the time since it was poured, so the film moves by
 *
 *   u = - pull f sqrt (t) grad f,  pull = G g (1 - density / density) / sqrt (nu)
 *
 * whose round solution (Barenblatt's) is R6 = 0.912 pull V2 t^1.5.  Fay's law
 * for the same (1971), R = 1.45 (g d V2 t^1.5 / sqrt (nu))^(1/6), says that G
 * is 10.19.  Never faster than a wave in it, which is his law for the first
 * moments. */
static void
spread_film (LrgLiquidFlow *self,
             gdouble        dt)
{
	const gdouble light = self->gravity * (1.0 - self->film->density / self->liquid->density);
	const gdouble cell = self->dx * self->dx;
	gdouble       most = 0.0;
	guint         steps;
	guint         k;
	guint         i;

	if (light <= 0.0)
		return;
	for (i = 0; i < self->wet->len; i++)
	{
		const gdouble *c = &self->cargo[(gsize) g_array_index (self->wet, guint32, i) * N_CARGO];

		if (c[CARGO_FILM] > THINNEST)
			most = MAX (most, self->film_pull * c[CARGO_FILM] * c[CARGO_FILM] * sqrt (MAX (self->clock - c[CARGO_AGE] / c[CARGO_FILM], dt)));
	}
	if (most <= 0.0)
		return;
	steps = (guint) CLAMP (ceil (most * dt / cell / 0.2), 1.0, 16.0);
	dt /= steps;
	for (k = 0; k < steps; k++)
	{
		for (i = 0; i < self->wet->len; i++)
		{
			const guint32 s = g_array_index (self->wet, guint32, i);

			memcpy (&self->old_cargo[(gsize) s * N_CARGO + CARGO_FILM], &self->cargo[(gsize) s * N_CARGO + CARGO_FILM], 2 * sizeof (gdouble));
		}
		for (i = 0; i < self->busy->len; i++)
		{
			const Link    *l = LINK (self, g_array_index (self->busy, guint32, i));
			const gdouble *a = &self->old_cargo[(gsize) l->a * N_CARGO];
			const gdouble *b = &self->old_cargo[(gsize) l->b * N_CARGO];
			const gdouble *from = a[CARGO_FILM] > b[CARGO_FILM] ? a : b;
			const gdouble  thick = 0.5 * (a[CARGO_FILM] + b[CARGO_FILM]);
			const gdouble  ea = SPAN (self, l->a)->floor + self->h[l->a];
			const gdouble  eb = SPAN (self, l->b)->floor + self->h[l->b];
			gdouble        q;
			gdouble        born;

			if (from[CARGO_FILM] <= THINNEST || self->h[l->a] <= 1e-3 || self->h[l->b] <= 1e-3 || fabs (ea - eb) > 0.1 * self->dx ||
			    ea > l->top || eb > l->top)
				continue;
			born = from[CARGO_AGE] / from[CARGO_FILM];
			q = self->film_pull * thick * thick * sqrt (MAX (self->clock - born, dt)) * (a[CARGO_FILM] - b[CARGO_FILM]) / self->dx;
			q = CLAMP (q, -from[CARGO_FILM] * sqrt (light * from[CARGO_FILM]), from[CARGO_FILM] * sqrt (light * from[CARGO_FILM]));
			/* and no more than evens the two out */
			q *= l->width * dt / self->dx;
			q = CLAMP (q, -0.2 * from[CARGO_FILM], 0.2 * from[CARGO_FILM]);
			self->cargo[(gsize) l->a * N_CARGO + CARGO_FILM] -= q / SPAN (self, l->a)->area;
			self->cargo[(gsize) l->b * N_CARGO + CARGO_FILM] += q / SPAN (self, l->b)->area;
			self->cargo[(gsize) l->a * N_CARGO + CARGO_AGE] -= q * born / SPAN (self, l->a)->area;
			self->cargo[(gsize) l->b * N_CARGO + CARGO_AGE] += q * born / SPAN (self, l->b)->area;
		}
	}
}

/* Once an advance: what is carried cools, settles, is stirred up, spreads. */
static void
change_cargo (LrgLiquidFlow *self,
              gdouble        dt)
{
	const LrgLiquid *l = self->liquid;
	guint            i;
	guint            k;

	self->clock += dt;
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		gdouble      *c = &self->cargo[(gsize) s * N_CARGO];
		const gdouble h = self->h[s];

		if (h <= DRY)
		{
			/* what lay in it lies on the floor */
			for (k = 0; k < self->n_matters; k++)
			{
				c[CARGO_BED + k] += c[CARGO_MATTER + k];
				c[CARGO_MATTER + k] = 0.0;
			}
			continue;
		}
		if (self->warm && self->around[1] + self->around[3] > 0.0)
		{
			const gdouble t = _lrg_liquid_temperature_of (l, (gfloat) (c[CARGO_HEAT] / h + CELSIUS));
			gdouble       up = self->around[1];
			gdouble       to;
			gdouble       share;

			if (up > 0.0)
				up += l->emissivity * 5.670374e-8 * (t * t + self->around[0] * self->around[0]) * (t + self->around[0]);
			/* towards what is around, as Newton has it, whatever the step */
			to = (up * self->around[0] + self->around[3] * self->around[2]) / (up + self->around[3]);
			share = 1.0 - exp (-(up + self->around[3]) * dt / (l->density * l->heat_capacity * h));
			c[CARGO_HEAT] += h * share * (to - t);
		}
		for (k = 0; k < self->n_matters; k++)
		{
			const LrgLiquidMatter *m = self->matters[k];
			const gdouble          speed = hypot (self->mx[s], self->mz[s]) / h;
			gdouble                falls;
			gdouble                pull;
			gdouble                needs;

			if (m->diameter <= 0.0f || (c[CARGO_MATTER + k] <= 0.0 && c[CARGO_BED + k] <= 0.0))
				continue;
			falls = _lrg_liquid_grain_speed (m, l->density, l->viscosity, (gfloat) (c[CARGO_MATTER + k] / h), (gfloat) self->gravity);
			if (falls <= 0.0)
				continue;
			/* the drag of the flow on the floor against what stirs grains up
			 * (Shields 1936); what lies there goes with the excess
			 * (Partheniades 1965) */
			pull = l->density * self->gravity * self->manning * self->manning * speed * speed / cbrt (h);
			needs = 0.047 * (m->density - l->density) * self->gravity * m->diameter;
			{
				const gdouble down = c[CARGO_MATTER + k] * (1.0 - exp (-falls * dt / h));
				const gdouble up = pull > needs ? c[CARGO_BED + k] * (1.0 - exp (-MIN (pull / needs - 1.0, 10.0) * 0.1 * dt)) : 0.0;

				c[CARGO_MATTER + k] += up - down;
				c[CARGO_BED + k] += down - up;
			}
		}
	}
	if (self->film != NULL)
		spread_film (self, dt);
}

/* At the start of an advance, and how far the surface has moved at its end. */
static void
remember_pass (guint    first,
               guint    last,
               guint    worker,
               gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);

		self->old_h[s] = self->h[s];
	}
}

static void
moved_pass (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	LrgLiquidFlow *self = data;
	gdouble        most = self->fastest[worker];
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 s = g_array_index (self->wet, guint32, j);

		most = MAX (most, fabs (self->h[s] - self->old_h[s]));
	}
	self->fastest[worker] = most;
}

static gdouble
step (LrgLiquidFlow *self,
      gdouble        dt)
{
	gdouble fastest = 0.0;
	guint   n = self->wet->len;
	guint   fronts;
	guint   i;

	self->dt = dt;
	self->now++;
	if (self->stale)
		find_busy_links (self);
	if (self->wind != NULL && self->gusts != self->round)
	{
		self->gusts = self->round;
		for (i = 0; i < n; i++)
			feel_wind (self, g_array_index (self->wet, guint32, i));
	}
	run_pass (self, n, find_slopes);
	for (i = 0; i < self->rim->len; i++)
		outer_flux (self, g_array_index (self->rim, guint32, i), dt);
	/* what becomes wet in this step has links of its own from the next on */
	fronts = self->front->len;
	run_pass (self, self->busy->len, flux_pass);
	/* spans that become wet */
	for (i = 0; i < fronts; i++)
	{
		const Link *l = LINK (self, g_array_index (self->front, guint32, i));
		const Flux *flux = FLUX (self, g_array_index (self->front, guint32, i));
		const guint32 to = flux->q > 0.0 ? l->b : l->a;

		if (flux->q != 0.0 && !self->active[to])
		{
			activate (self, to);
			memset (&self->sum[to * 4], 0, 4 * sizeof (gdouble));
			memset (&self->slope[to * 6], 0, 6 * sizeof (gdouble));
			if (self->wind != NULL)
				feel_wind (self, to);
		}
	}
	n = self->wet->len;
	run_pass (self, n, share_pass);
	run_pass (self, self->busy->len, fall_pass);
	if (self->takers->len > 0)
		offer_falls (self);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		self->fastest[i] = 0.0;
	run_pass (self, n, state_pass);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		fastest = MAX (fastest, self->fastest[i]);
	if (self->cargo != NULL)
	{
		/* before commit_pass(), so that the depths are still those the liquid
		 * left from */
		for (i = 0; i < n; i++)
		{
			const guint32 s = g_array_index (self->wet, guint32, i);

			memcpy (&self->old_cargo[(gsize) s * N_CARGO], &self->cargo[(gsize) s * N_CARGO], sizeof (gdouble) * N_CARGO);
		}
		run_pass (self, n, cargo_pass);
		count_cargo_out (self);
	}
	run_pass (self, n, commit_pass);
	for (i = 0; i < G_N_ELEMENTS (self->lost); i++)
	{
		self->left += self->lost[i];
		self->lost[i] = 0.0;
	}
	return fastest;
}

/* The fastest wave. */
static void
wave_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	gdouble        most = self->fastest[worker];
	guint          j;

	for (j = first; j < last; j++)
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
	self->fastest[worker] = most;
}

/* The longest step the waves allow. */
static gdouble
find_step (LrgLiquidFlow *self)
{
	gdouble most = 1e-6;
	guint   i;

	memset (self->fastest, 0, sizeof self->fastest);
	run_pass (self, self->wet->len, wave_pass);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		most = MAX (most, self->fastest[i]);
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
	if (n < self->wet->len)
		self->stale = TRUE;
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
	const gint x0 = liquid_cell ((point[0] - radius - self->origin[0]) / self->dx, 0, self->n[0]);
	const gint x1 = liquid_cell ((point[0] + radius - self->origin[0]) / self->dx, -1, self->n[0] - 1);
	const gint z0 = liquid_cell ((point[2] - radius - self->origin[2]) / self->dx, 0, self->n[2]);
	const gint z1 = liquid_cell ((point[2] + radius - self->origin[2]) / self->dx, -1, self->n[2] - 1);
	gint       middle = span_near (self, point);
	gint       x;
	gint       z;

	g_array_set_size (out, 0);
	if (middle < 0)
		return;
	for (z = z0; z <= z1; z++)
	{
		for (x = x0; x <= x1; x++)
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

/* A floor's liquid was @before metres deep: what came has what is brought now,
 * what went took its share.  Bodies only make room, they are neither warm nor
 * muddy. */
static void start_cargo (LrgLiquidFlow *self);

static void
bring_cargo (LrgLiquidFlow *self,
             guint32        s,
             gdouble        before,
             gboolean       by_body)
{
	gdouble      *c = &self->cargo[(gsize) s * N_CARGO];
	const gdouble more = self->h[s] - before;
	const gdouble area = SPAN (self, s)->area * self->dx * self->dx;
	gint          q;

	if (by_body)
	{
		if (before > DRY)
			c[CARGO_HEAT] *= self->h[s] / before;
		return;
	}
	if (more > 0.0)
	{
		const gdouble t = self->brought_heat > 0.0 ? self->brought_heat : self->liquid->temperature;

		c[CARGO_HEAT] += more * (_lrg_liquid_heat_of (self->liquid, (gfloat) t) - CELSIUS);
		for (q = 0; q < MATTERS; q++)
			c[CARGO_MATTER + q] += more * self->brought[q];
		return;
	}
	for (q = 0; q < N_CARGO && before > 0.0; q++)
	{
		const gdouble goes = c[q] * -more / before;

		/* a drain is under the film, and leaves what lies */
		if ((q >= CARGO_BED && q < CARGO_HEAT) || (q >= CARGO_FILM && self->h[s] > DRY))
			continue;
		c[q] -= goes;
		self->cargo_left[q] += goes * area;
	}
}

/* Adds or takes a volume, or with @by_body the room a body takes; returns what
 * was done. */
static gdouble
change_volume (LrgLiquidFlow *self,
               const gfloat  *point,
               gdouble        radius,
               gdouble        volume,
               const gfloat  *velocity,
               gboolean       by_body)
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
		if (by_body)
			self->pushed[s] += dh * SPAN (self, s)->area * cell;
		if (self->cargo != NULL)
			bring_cargo (self, s, before, by_body);
		if (volume > 0.0)
		{
			activate (self, s);
			if (velocity != NULL)
			{
				self->mx[s] += dh * CLAMP (velocity[0], -FASTEST, FASTEST);
				self->mz[s] += dh * CLAMP (velocity[2], -FASTEST, FASTEST);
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
	gint           x;
	gint           z;
	const Span    *own;
	gdouble        w = 0.0;
	gdouble        eta = 0.0;
	gdouble        ground = 0.0;
	gdouble        vx = 0.0;
	gdouble        vz = 0.0;
	guint          k;

	/* with a span there the point is in the box, and floor() fits */
	if (s < 0 || self->h[s] <= DRY)
		return FALSE;
	x = (gint) floor (fx);
	z = (gint) floor (fz);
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

	/* a body that was thrown out of the numbers must not take the liquid along */
	if (!liquid_is_finite3 (point) || !liquid_is_finite3 (impulse) || !(fabsf (volume) <= MOST) || !(radius >= 0.0f))
		return;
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
			gdouble done = change_volume (self, point, r, want, NULL, TRUE);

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
	g_clear_pointer (&self->film, lrg_liquid_free);
	{
		guint k;

		for (k = 0; k < self->n_matters; k++)
			lrg_liquid_matter_free (self->matters[k]);
	}
	g_free (self->cargo);
	g_free (self->old_cargo);
	g_free (self->gone);
	g_clear_pointer (&self->spans, g_array_unref);
	g_clear_pointer (&self->links, g_array_unref);
	g_array_unref (self->wet);
	g_array_unref (self->busy);
	g_array_unref (self->front);
	g_array_unref (self->rim);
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
	g_free (self->gust);
	g_free (self->flux);
	g_free (self->fell);
	g_free (self->pushed);
	g_free (self->gust_round);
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
	self->front = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->rim = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->stale = TRUE;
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
	self->liquid = _lrg_liquid_copy_checked (liquid);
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
			lo = liquid_cell ((min[k] - origin[k]) / self->dx + 1e-3, 0, (gint) n[k] - 1);
		if (max != NULL)
			hi = liquid_cell (ceil ((max[k] - origin[k]) / self->dx - 1e-3), lo + 1, (gint) n[k]);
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
	{
		gfloat a[3];
		gfloat b[3];
		guint  m[3];
		guint  n[3];

		lrg_air_snapshot_get_origin (self->snapshot, a);
		lrg_air_snapshot_get_origin (snapshot, b);
		lrg_air_snapshot_get_n_cells (self->snapshot, self->level, m);
		lrg_air_snapshot_get_n_cells (snapshot, self->level, n);
		if (memcmp (a, b, sizeof a) != 0 || memcmp (m, n, sizeof m) != 0 ||
		    lrg_air_snapshot_get_cell_size (snapshot, self->level) != (gfloat) self->dx)
		{
			g_critical ("LrgLiquidFlow: the snapshot is not of the same grid");
			return;
		}
	}
	lrg_air_snapshot_ref (snapshot);
	lrg_air_snapshot_unref (self->snapshot);
	self->snapshot = snapshot;
	if (!lrg_air_snapshot_get_changed_box (snapshot, known, lo, hi))
		return;
	for (k = 0; k < 2; k++)
	{
		from[k] = liquid_cell ((lo[k * 2] - self->origin[k * 2]) / self->dx, 0, self->n[k * 2]);
		to[k] = liquid_cell (ceil ((hi[k * 2] - self->origin[k * 2]) / self->dx), -1, self->n[k * 2] - 1);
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
	self->gravity = CLAMP (gravity, 1e-3f, 1e4f);
	disturb (self);
}

void
lrg_liquid_flow_set_roughness (LrgLiquidFlow *self,
                               gfloat         manning)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	if (isfinite (manning))
		self->manning = CLAMP (manning, 0.0f, 10.0f);
}

void
lrg_liquid_flow_set_outer_level (LrgLiquidFlow *self,
                                 gboolean       enabled,
                                 gfloat         level)
{
	guint i;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	if (!isfinite (level))
		enabled = FALSE;
	self->outer = enabled;
	self->outer_level = enabled ? level : 0.0;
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
	/* 1 m a second is more than has ever rained */
	self->rain = isfinite (rate) ? CLAMP (rate, 0.0f, 3.6e6f) / 3.6e6 : 0.0;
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
	if (!(fabsf (volume) <= MOST) || volume == 0.0f || !liquid_is_finite3 (point) || isnan (radius) ||
	    (velocity != NULL && !liquid_is_finite3 (velocity)))
		return 0.0f;
	done = change_volume (self, point, radius, volume, velocity, FALSE);
	if (done > 0.0)
		self->added += done;
	else
		self->left -= done;
	if (done != 0.0)
		disturb (self);
	return (gfloat) done;
}

gfloat
_lrg_liquid_flow_add_loaded (LrgLiquidFlow *self,
                             const gfloat  *point,
                             gfloat         radius,
                             gfloat         volume,
                             const gfloat  *velocity,
                             gdouble        temperature,
                             const gdouble *matter)
{
	const gdouble heat = self->brought_heat;
	gdouble       brought[MATTERS];
	gfloat        done;

	memcpy (brought, self->brought, sizeof brought);
	self->brought_heat = temperature;
	memcpy (self->brought, matter, sizeof self->brought);
	done = lrg_liquid_flow_add_volume (self, point, radius, volume, velocity);
	self->brought_heat = heat;
	memcpy (self->brought, brought, sizeof brought);
	return done;
}

const LrgLiquidMatter *
_lrg_liquid_flow_get_matter (LrgLiquidFlow *self,
                             guint          number)
{
	return number < self->n_matters ? self->matters[number] : NULL;
}

gboolean
_lrg_liquid_flow_is_warm (LrgLiquidFlow *self)
{
	return self->warm;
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
	first = isfinite (surface) ? span_near (self, point) : -1;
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
			const gdouble before = self->h[i];

			volume += (want - before) * s->area * self->dx * self->dx;
			self->h[i] = want;
			if (self->cargo != NULL)
				bring_cargo (self, i, before, FALSE);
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

/* m3/s; what is none is a closed tap */
static gdouble
checked_rate (gfloat rate)
{
	return isfinite (rate) ? CLAMP (rate, -1e6, 1e6) : 0.0;
}

guint
lrg_liquid_flow_add_source (LrgLiquidFlow *self,
                            const gfloat  *point,
                            gfloat         radius,
                            gfloat         rate,
                            const gfloat  *velocity)
{
	Source s;
	guint  i;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0);
	g_return_val_if_fail (point != NULL, 0);
	memset (&s, 0, sizeof s);
	memcpy (s.point, point, sizeof s.point);
	if (velocity != NULL && liquid_is_finite3 (velocity))
		memcpy (s.velocity, velocity, sizeof s.velocity);
	s.radius = MAX (radius, 0.0f);
	s.rate = checked_rate (rate);
	disturb (self);
	for (i = 0; i < self->sources->len; i++)
	{
		if (!g_array_index (self->sources, Source, i).gone)
			continue;
		g_array_index (self->sources, Source, i) = s;
		return i;
	}
	g_array_append_val (self->sources, s);
	return self->sources->len - 1;
}

void
lrg_liquid_flow_set_source_rate (LrgLiquidFlow *self,
                                 guint          source,
                                 gfloat         rate)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	g_return_if_fail (source < self->sources->len);
	g_array_index (self->sources, Source, source).rate = checked_rate (rate);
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

guint32
_lrg_liquid_flow_get_round (LrgLiquidFlow *self)
{
	return self->round;
}

void
_lrg_liquid_flow_shape_source (LrgLiquidFlow *self,
                               guint          source,
                               gfloat         radius,
                               const gfloat  *velocity)
{
	Source *s = &g_array_index (self->sources, Source, source);

	s->radius = radius > 0.0f ? radius : 0.0f;
	if (liquid_is_finite3 (velocity))
		memcpy (s->velocity, velocity, sizeof s->velocity);
}

void
_lrg_liquid_flow_drop_source (LrgLiquidFlow *self,
                              guint          source)
{
	lrg_liquid_flow_set_source_rate (self, source, 0.0f);
	g_array_index (self->sources, Source, source).gone = TRUE;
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
		done = change_volume (self, s->point, s->radius, s->rate * dt, s->velocity, FALSE);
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
			if (self->cargo != NULL)
				self->cargo[(gsize) i * N_CARGO + CARGO_HEAT] += self->rain * dt * ((self->warm && self->around[1] > 0.0 ? self->around[0] : self->liquid->temperature) - CELSIUS);
			self->added += self->rain * dt * s->area * self->dx * self->dx;
			activate (self, i);
		}
	}
	if (self->owed != 0.0)
	{
		gdouble done = change_volume (self, self->owed_at, self->dx * 4.0, self->owed, NULL, TRUE);

		self->displaced += done;
		self->owed -= done;
	}
}

static int
compare_numbers (const void *a,
                 const void *b)
{
	const guint32 x = *(const guint32 *) a;
	const guint32 y = *(const guint32 *) b;

	return x < y ? -1 : x > y;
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
	if (self->still && !pouring && self->cargo == NULL)
	{
		g_array_set_size (self->falls, 0);
		return 0;
	}
	self->round++;
	self->n_fell = 0;
	run_pass (self, self->wet->len, remember_pass);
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
	if (self->cargo != NULL)
		change_cargo (self, dt);
	drop_dry (self);
	memset (self->fastest, 0, sizeof self->fastest);
	run_pass (self, self->wet->len, moved_pass);
	for (i = 0; i < G_N_ELEMENTS (self->fastest); i++)
		moved = MAX (moved, self->fastest[i]);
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
	/* threads found them in any order */
	qsort (self->fell, (gsize) self->n_fell, sizeof (guint32), compare_numbers);
	{
		gint k;

		for (k = 0; k < self->n_fell; k++)
		{
			const Link   *l = LINK (self, self->fell[k]);
			const Flux   *flux = FLUX (self, self->fell[k]);
			const Span   *from = SPAN (self, flux->fallen > 0.0 ? l->a : l->b);
			const guint32 to = flux->fallen > 0.0 ? l->b : l->a;
			LrgLiquidFall fall;
			gdouble       q;
			gdouble       crest;

			if (fabs (flux->fallen) < 1e-7 * dt)
				continue;
			memset (&fall, 0, sizeof fall);
			q = flux->fallen / (dt * self->dx * l->width);
			crest = cbrt (q * q / self->gravity);
			fall.position[0] = (gfloat) (self->origin[0] + (from->x + 0.5) * self->dx);
			fall.position[1] = (gfloat) (l->sill + 0.5 * crest);
			fall.position[2] = (gfloat) (self->origin[2] + (from->z + 0.5) * self->dx);
			fall.position[l->dir * 2] += (gfloat) (q > 0.0 ? 0.5 * self->dx : -0.5 * self->dx);
			fall.velocity[l->dir * 2] = (gfloat) (q / MAX (0.715 * crest, 1e-3));
			fall.width = (gfloat) (l->width * self->dx);
			fall.height = (gfloat) (l->sill - SPAN (self, to)->floor - self->h[to]);
			fall.rate = (gfloat) (fabs (flux->fallen) / dt);
			load_fall (self, flux->fallen > 0.0 ? l->a : l->b, &fall);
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

typedef struct _Skin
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

	/* white where it shoots and is deep enough to break; what a jet drives over a
	 * floor is as white as the jet */
	return CLAMP ((froude - 2.0) * 0.3, 0.0, 0.45) * CLAMP ((h - 0.01) / 0.04, 0.0, 1.0) * CLAMP ((u - 1.5) / 1.5, 0.0, 1.0) +
	       CLAMP ((froude - 1.0) * 0.35, 0.0, 0.42) * CLAMP ((h - 0.02) / 0.10, 0.0, 1.0) * CLAMP (u / 2.5, 0.0, 1.0);
}

static void
foam_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 i = g_array_index (self->wet, guint32, j);

		self->old_h[i] = foam_of (self, i);
	}
}

/* The open surface of the spans in self->seen: four corners and two triangles
 * each, at a place of their own in the arrays. */
static void
skin_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	Skin          *skin = self->skin;
	guint          j;

	for (j = first; j < last; j++)
	{
		static const guint8 order[6] = { 0, 2, 3, 0, 3, 1 };
		const guint32 i = self->seen[j];
		const Span   *s = SPAN (self, i);
		gfloat       *p = &g_array_index (skin->positions, gfloat, j * 12);
		gfloat       *t = &g_array_index (skin->slopes, gfloat, j * 8);
		gfloat       *f = &g_array_index (skin->foam, gfloat, j * 4);
		guint32      *n = &g_array_index (skin->indices, guint32, j * 6);
		guint         k;

		for (k = 0; k < 4; k++)
		{
			gdouble y;
			gdouble sx;
			gdouble sz;
			gdouble foam;

			corner (self, i, (gint) (k & 1), (gint) (k >> 1), &y, &sx, &sz, &foam);
			p[k * 3] = (gfloat) (self->origin[0] + (s->x + (gint) (k & 1)) * self->dx);
			p[k * 3 + 1] = (gfloat) y;
			p[k * 3 + 2] = (gfloat) (self->origin[2] + (s->z + (gint) (k >> 1)) * self->dx);
			t[k * 2] = (gfloat) sx;
			t[k * 2 + 1] = (gfloat) sz;
			f[k] = (gfloat) foam;
		}
		for (k = 0; k < 6; k++)
			n[k] = j * 4u + order[k];
	}
}

static void
build_skin (LrgLiquidFlow *self,
            Skin          *skin,
            gboolean       closed)
{
	guint j;

	/* the depths of the last step are not needed any more */
	run_pass (self, self->wet->len, foam_pass);
	if (!closed)
	{
		guint n = 0;

		self->skin = skin;
		self->seen = g_new (guint32, MAX (self->wet->len, 1u));
		for (j = 0; j < self->wet->len; j++)
		{
			const guint32 i = g_array_index (self->wet, guint32, j);

			if (self->h[i] >= 2e-4)
				self->seen[n++] = i;
		}
		g_array_set_size (skin->positions, n * 12);
		g_array_set_size (skin->slopes, n * 8);
		g_array_set_size (skin->foam, n * 4);
		g_array_set_size (skin->indices, n * 6);
		run_pass (self, n, skin_pass);
		g_clear_pointer (&self->seen, g_free);
		self->skin = NULL;
	}
	for (j = 0; closed && j < self->wet->len; j++)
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

gdouble
_lrg_liquid_flow_get_unrest (LrgLiquidFlow *self)
{
	gdouble volume = 0.0;
	gdouble going = 0.0;
	guint   j;

	for (j = 0; j < self->wet->len; j++)
	{
		const guint32 i = g_array_index (self->wet, guint32, j);

		volume += self->h[i];
		going += hypot (self->mx[i], self->mz[i]);
	}
	return volume > 1e-6 ? going / volume : 0.0;
}

/* The surface has one colour: that of all the liquid stirred together, with its
 * mud and the film on it, as warm as it is on average. */
static void
tint_surface (LrgLiquidFlow   *self,
              LrgWaterSurface *surface)
{
	LrgLiquid look = *self->liquid;
	gdouble   sum[N_CARGO] = { 0.0 };
	gdouble   volume = 0.0;
	gdouble   color[3];
	gdouble   all;
	guint     i;
	guint     k;
	gint      q;

	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);

		volume += self->h[s] * SPAN (self, s)->area;
		for (q = 0; q < N_CARGO; q++)
			sum[q] += self->cargo[(gsize) s * N_CARGO + q] * SPAN (self, s)->area;
	}
	if (volume <= 0.0)
		return;
	all = look.absorption[0] + look.absorption[1] + look.absorption[2] + 1e-3;
	for (k = 0; k < 3; k++)
		color[k] = look.color[k] * all;
	for (i = 0; i <= self->n_matters; i++)
	{
		const gboolean film = i == self->n_matters;
		const gfloat  *a = film ? (self->film != NULL ? self->film->absorption : NULL) : self->matters[i]->absorption;
		const gfloat  *c = film ? (self->film != NULL ? self->film->color : NULL) : self->matters[i]->color;
		const gdouble  much = (film ? sum[CARGO_FILM] : sum[CARGO_MATTER + i]) / volume;
		gdouble        w;

		if (a == NULL)
			continue;
		w = much * (a[0] + a[1] + a[2]);
		for (k = 0; k < 3; k++)
		{
			look.absorption[k] += (gfloat) (much * a[k]);
			color[k] += w * c[k];
		}
		all += w;
	}
	for (k = 0; k < 3; k++)
		look.color[k] = (gfloat) (color[k] / all);
	look.temperature = _lrg_liquid_temperature_of (self->liquid, (gfloat) (sum[CARGO_HEAT] / volume + CELSIUS));
	lrg_liquid_setup_surface (&look, surface);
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
	if (self->cargo != NULL)
		tint_surface (self, surface);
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

/* ==========================================================================
 * What it carries
 * ========================================================================== */

/* From now on every floor knows what is in its liquid. */
static void
start_cargo (LrgLiquidFlow *self)
{
	const gdouble t = _lrg_liquid_heat_of (self->liquid, self->liquid->temperature) - CELSIUS;
	guint         i;

	if (self->cargo != NULL)
		return;
	self->cargo = g_new0 (gdouble, (gsize) MAX (self->room, 1u) * N_CARGO);
	self->old_cargo = g_new0 (gdouble, (gsize) MAX (self->room, 1u) * N_CARGO);
	self->gone = g_new0 (gdouble, MAX (self->room, 1u));
	for (i = 0; i < self->spans->len; i++)
		self->cargo[(gsize) i * N_CARGO + CARGO_HEAT] = self->h[i] * t;
}

guint
lrg_liquid_flow_add_matter (LrgLiquidFlow         *self,
                            const LrgLiquidMatter *matter)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), G_MAXUINT);
	g_return_val_if_fail (matter != NULL, G_MAXUINT);
	if (self->n_matters >= MATTERS)
		return G_MAXUINT;
	start_cargo (self);
	self->matters[self->n_matters] = _lrg_liquid_matter_copy_checked (matter);
	return self->n_matters++;
}

void
lrg_liquid_flow_set_added (LrgLiquidFlow *self,
                           gfloat         temperature,
                           const gfloat  *matter)
{
	guint k;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	for (k = 0; k < MATTERS; k++)
		self->brought[k] = matter != NULL && k < self->n_matters && matter[k] > 0.0f
		                       ? MIN (matter[k], self->matters[k]->density * self->matters[k]->packing)
		                       : 0.0;
	self->brought_heat = temperature >= 0.1f && temperature <= 1e5f ? temperature : 0.0;
	if (self->brought_heat > 0.0)
	{
		start_cargo (self);
		self->warm = TRUE;
	}
}

void
lrg_liquid_flow_set_surroundings (LrgLiquidFlow *self,
                                  gfloat         air_temperature,
                                  gfloat         air_transfer,
                                  gfloat         wall_temperature,
                                  gfloat         wall_transfer)
{
	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	self->around[0] = air_temperature >= 0.1f && air_temperature <= 1e5f ? air_temperature : 293.15;
	self->around[1] = air_transfer > 0.0f ? MIN (air_transfer, 1e6f) : 0.0;
	self->around[2] = wall_temperature >= 0.1f && wall_temperature <= 1e5f ? wall_temperature : 293.15;
	self->around[3] = wall_transfer > 0.0f ? MIN (wall_transfer, 1e6f) : 0.0;
	start_cargo (self);
	self->warm = TRUE;
}

/* Adds @amount of one thing, or as much as there is of it, to the liquid under
 * a circle; how much came to be there. */
static gdouble
give_cargo (LrgLiquidFlow *self,
            const gfloat  *point,
            gdouble        radius,
            gint           what,
            gdouble        amount)
{
	g_autoptr(GArray) under = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gdouble     cell = self->dx * self->dx;
	gdouble           area = 0.0;
	guint             i;

	if (!liquid_is_finite3 (point) || isnan (radius) || !isfinite (amount) || fabs (amount) > 1e12)
		return 0.0;
	spans_under (self, point, radius, under);
	for (i = 0; i < under->len; i++)
		if (self->h[g_array_index (under, guint32, i)] > DRY)
			area += SPAN (self, g_array_index (under, guint32, i))->area * cell;
	if (area <= 0.0)
		return 0.0;
	start_cargo (self);
	for (i = 0; i < under->len; i++)
	{
		const guint32 s = g_array_index (under, guint32, i);

		if (self->h[s] > DRY)
		{
			self->cargo[(gsize) s * N_CARGO + (guint) what] += amount / area;
			if (what == CARGO_FILM)
				self->cargo[(gsize) s * N_CARGO + CARGO_AGE] += amount / area * self->clock;
		}
	}
	disturb (self);
	return amount;
}

gdouble
lrg_liquid_flow_give_matter (LrgLiquidFlow *self,
                             const gfloat  *point,
                             gfloat         radius,
                             guint          matter,
                             gdouble        kilograms)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0);
	g_return_val_if_fail (point != NULL, 0.0);
	return matter < self->n_matters && kilograms > 0.0 ? give_cargo (self, point, radius, CARGO_MATTER + (gint) matter, kilograms) : 0.0;
}

gdouble
lrg_liquid_flow_give_heat (LrgLiquidFlow *self,
                           const gfloat  *point,
                           gfloat         radius,
                           gdouble        joules)
{
	const gdouble room = (gdouble) self->liquid->density * self->liquid->heat_capacity;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0);
	g_return_val_if_fail (point != NULL, 0.0);
	self->warm = TRUE;
	start_cargo (self);
	return give_cargo (self, point, radius, CARGO_HEAT, joules / room) * room;
}

gdouble
lrg_liquid_flow_add_film (LrgLiquidFlow   *self,
                          const LrgLiquid *film,
                          const gfloat    *point,
                          gfloat           radius,
                          gdouble          volume)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0);
	g_return_val_if_fail (point != NULL, 0.0);
	if (!(volume > 0.0))
		return 0.0;
	if (self->film == NULL)
	{
		if (film == NULL || lrg_liquid_mixes_with (film, self->liquid) || !(film->density < self->liquid->density))
			return 0.0;
		self->film = _lrg_liquid_copy_checked (film);
		self->film_pull = 10.19 * self->gravity * (1.0 - self->film->density / self->liquid->density) /
		                  sqrt (MAX (self->liquid->viscosity, 1e-7f) / self->liquid->density);
	}
	return give_cargo (self, point, radius, CARGO_FILM, volume);
}

const LrgLiquid *
lrg_liquid_flow_get_film (LrgLiquidFlow *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	return self->film;
}

gboolean
lrg_liquid_flow_get_load (LrgLiquidFlow *self,
                          const gfloat  *point,
                          LrgLiquidLoad *out)
{
	const gdouble *c;
	gint           s;
	guint          k;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), FALSE);
	g_return_val_if_fail (point != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	out->temperature = self->liquid->temperature;
	s = span_near (self, point);
	if (s < 0)
		return FALSE;
	if (self->cargo == NULL)
		return self->h[s] > DRY;
	c = &self->cargo[(gsize) s * N_CARGO];
	for (k = 0; k < MATTERS; k++)
	{
		out->matter[k] = self->h[s] > DRY ? (gfloat) (c[CARGO_MATTER + k] / self->h[s]) : 0.0f;
		out->settled[k] = (gfloat) c[CARGO_BED + k];
	}
	if (self->h[s] > DRY)
		out->temperature = _lrg_liquid_temperature_of (self->liquid, (gfloat) (c[CARGO_HEAT] / self->h[s] + CELSIUS));
	out->film = (gfloat) c[CARGO_FILM];
	return self->h[s] > DRY;
}

void
lrg_liquid_flow_get_totals (LrgLiquidFlow   *self,
                            LrgLiquidTotals *out,
                            LrgLiquidTotals *out_left)
{
	const gdouble cell = self->dx * self->dx;
	const gdouble room = (gdouble) self->liquid->density * self->liquid->heat_capacity;
	gdouble       sum[N_CARGO] = { 0.0 };
	guint         i;
	gint          q;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	for (i = 0; i < self->spans->len && self->cargo != NULL; i++)
		for (q = 0; q < N_CARGO; q++)
			sum[q] += self->cargo[(gsize) i * N_CARGO + q] * SPAN (self, i)->area * cell;
	if (out != NULL)
	{
		memset (out, 0, sizeof *out);
		out->volume[0] = lrg_liquid_flow_get_volume (self);
		out->volume[1] = sum[CARGO_FILM];
		for (q = 0; q < MATTERS; q++)
			out->matter[q] = sum[CARGO_MATTER + q] + sum[CARGO_BED + q];
		out->heat = sum[CARGO_HEAT] * room;
		out->temperature = out->volume[0] > 0.0 && self->cargo != NULL ? sum[CARGO_HEAT] / out->volume[0] + CELSIUS : self->liquid->temperature;
	}
	if (out_left == NULL)
		return;
	memset (out_left, 0, sizeof *out_left);
	lrg_liquid_flow_get_passed_volume (self, NULL, &out_left->volume[0], NULL);
	out_left->volume[1] = self->cargo_left[CARGO_FILM];
	for (q = 0; q < MATTERS; q++)
		out_left->matter[q] = self->cargo_left[CARGO_MATTER + q];
	out_left->heat = self->cargo_left[CARGO_HEAT] * room;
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
	if (self->temperature > 800.0f)
	{
		/* what is hot shines, whatever colour it has */
		guint8 *to[3] = { &deep.r, &deep.g, &deep.b };
		gfloat  glow[3];
		guint   k;

		lrg_liquid_get_glow (self->temperature, glow);
		for (k = 0; k < 3; k++)
			*to[k] = (guint8) (255.0f * powf (CLAMP (powf (*to[k] / 255.0f, 2.2f) + self->emissivity * glow[k], 0.0f, 1.0f), 1.0f / 2.2f));
	}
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

/* A span of a pool in a column, with its floor at the same height to the
 * centimetre, that is in no box yet; -1 for none. */
static gint
find_deep (LrgLiquidFlow *self,
           const guint32 *pool_of,
           gint           x,
           gint           z,
           guint32        pool,
           gint           ground)
{
	guint32 c;
	guint32 i;

	if (x < 0 || z < 0 || x >= self->n[0] || z >= self->n[2])
		return -1;
	c = (guint32) (x + self->n[0] * z);
	for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
		if (pool_of[i] == pool && (gint) floorf (SPAN (self, i)->floor * 100.0f + 0.5f) == ground)
			return (gint) i;
	return -1;
}

void
_lrg_liquid_flow_find_pools (LrgLiquidFlow *self,
                             gdouble        least,
                             gdouble        step,
                             GArray        *out)
{
	g_autofree guint32 *pool_of = NULL;     /* 0: in none, or taken */
	g_autoptr(GArray)   levels = NULL;
	g_autoptr(GArray)   queue = NULL;
	gint                box[4] = { G_MAXINT, G_MAXINT, G_MININT, G_MININT };
	guint               w;
	gint                x0;
	gint                z0;

	g_array_set_size (out, 0);
	for (w = 0; w < self->wet->len; w++)
		if (self->h[g_array_index (self->wet, guint32, w)] >= least)
			break;
	if (w == self->wet->len)
		return;
	pool_of = g_new0 (guint32, self->spans->len);
	levels = g_array_new (FALSE, FALSE, sizeof (gdouble));
	queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (; w < self->wet->len; w++)
	{
		const guint32 first = g_array_index (self->wet, guint32, w);
		const guint32 number = levels->len + 1u;
		gdouble       sum = 0.0;
		gdouble       area = 0.0;
		gdouble       level;
		guint         i;

		if (pool_of[first] != 0 || self->h[first] < least)
			continue;
		/* all that stands at one height, waves aside */
		g_array_set_size (queue, 0);
		g_array_append_val (queue, first);
		pool_of[first] = number;
		for (i = 0; i < queue->len; i++)
		{
			const guint32 s = g_array_index (queue, guint32, i);
			const Span   *sp = SPAN (self, s);
			const gdouble eta = sp->floor + self->h[s];
			guint32       e;

			sum += eta * sp->area;
			area += sp->area;
			box[0] = MIN (box[0], sp->x);
			box[1] = MIN (box[1], sp->z);
			box[2] = MAX (box[2], sp->x);
			box[3] = MAX (box[3], sp->z);
			for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
			{
				const Link   *l = LINK (self, LINK_OF (self, e));
				const guint32 t = l->a == s ? l->b : l->a;

				if (pool_of[t] != 0 || self->h[t] < least || fabs (SPAN (self, t)->floor + self->h[t] - eta) > 0.1)
					continue;
				pool_of[t] = number;
				g_array_append_val (queue, t);
			}
		}
		level = floor (sum / MAX (area, 1e-6) / step + 0.1) * step;
		g_array_append_val (levels, level);
	}
	/* their columns as few boxes, over floors of one height */
	for (x0 = box[0]; x0 <= box[2]; x0++)
		for (z0 = box[1]; z0 <= box[3]; z0++)
		{
			const guint32 c = (guint32) (x0 + self->n[0] * z0);
			guint32       i;

			for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
			{
				const guint32 number = pool_of[i];
				const Span   *sp = SPAN (self, i);
				const gint    ground = (gint) floorf (sp->floor * 100.0f + 0.5f);
				gdouble       level;
				gboolean      whole = TRUE;
				AirPool       pool;
				gint          nx;
				gint          nz;
				gint          x;
				gint          z;

				if (number == 0)
					continue;
				level = g_array_index (levels, gdouble, number - 1u);
				for (nz = 1; find_deep (self, pool_of, x0, z0 + nz, number, ground) >= 0; nz++)
					;
				for (nx = 1;; nx++)
				{
					for (z = 0; z < nz && whole; z++)
						whole = find_deep (self, pool_of, x0 + nx, z0 + z, number, ground) >= 0;
					if (!whole)
						break;
				}
				for (z = 0; z < nz; z++)
					for (x = 0; x < nx; x++)
						pool_of[find_deep (self, pool_of, x0 + x, z0 + z, number, ground)] = 0;
				/* full to the ceiling */
				pool.max[1] = (gfloat) (level > sp->floor + 0.95 * sp->room ? sp->floor + sp->room : level);
				pool.min[1] = sp->floor;
				if (pool.max[1] - pool.min[1] < 0.5 * least)
					continue;
				pool.min[0] = (gfloat) (self->origin[0] + x0 * self->dx);
				pool.max[0] = (gfloat) (self->origin[0] + (x0 + nx) * self->dx);
				pool.min[2] = (gfloat) (self->origin[2] + z0 * self->dx);
				pool.max[2] = (gfloat) (self->origin[2] + (z0 + nz) * self->dx);
				g_array_append_val (out, pool);
			}
		}
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

#define SAVE_MAGIC (0x4646514cu)     /* "LQFF" */

typedef struct
{
	guint32 magic;
	guint32 version;
	guint32 n;           /* columns that follow */
	gfloat  cell;
	gdouble origin[3];
} SaveHead;

typedef struct
{
	gint32 x;
	gint32 z;
	gfloat floor;
	gfloat h;            /* as it would be without the bodies in it */
	gfloat mx;
	gfloat mz;
} Column;

/* Changes the volume of a pool by the same height everywhere; what is
 * shallower than that gives all it has, and the rest is for the others.
 * Returns what could not be done. */
static gdouble
change_pool (LrgLiquidFlow *self,
             gdouble       *h,
             const GArray  *pool,
             gdouble        change)
{
	const gdouble cell = self->dx * self->dx;
	guint         round;

	for (round = 0; round < 32 && fabs (change) > 1e-12; round++)
	{
		gdouble area = 0.0;
		gdouble rise;
		guint   i;

		for (i = 0; i < pool->len; i++)
		{
			const guint32 s = g_array_index (pool, guint32, i);

			if (change > 0.0 || h[s] > 0.0)
				area += SPAN (self, s)->area * cell;
		}
		if (area <= 0.0)
			break;
		rise = change / area;
		for (i = 0; i < pool->len; i++)
		{
			const guint32 s = g_array_index (pool, guint32, i);
			const gdouble before = h[s];

			if (rise < 0.0 && before <= 0.0)
				continue;
			h[s] = MAX (before + rise, 0.0);
			change -= (h[s] - before) * SPAN (self, s)->area * cell;
		}
	}
	return change;
}

/* Raises (@sign 1) or lowers (-1) every pool in @h by what bodies displace in
 * it, evenly, so that it makes no wave.  Returns what no pool could take. */
static gdouble
count_bodies (LrgLiquidFlow *self,
              gdouble       *h,
              gdouble        sign)
{
	g_autofree guint8 *seen = NULL;
	g_autoptr(GArray)  pool = NULL;
	g_autoptr(GArray)  largest = NULL;
	gdouble            rest = self->displaced;
	guint              w;

	if (self->displaced == 0.0)
		return 0.0;
	seen = g_malloc0 (MAX (self->spans->len, 1u));
	pool = g_array_new (FALSE, FALSE, sizeof (guint32));
	largest = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (w = 0; w < self->wet->len; w++)
	{
		const guint32 first = g_array_index (self->wet, guint32, w);
		gdouble       taken = 0.0;
		guint         i;

		if (seen[first] || !(h[first] > DRY))
			continue;
		g_array_set_size (pool, 0);
		g_array_append_val (pool, first);
		seen[first] = 1;
		for (i = 0; i < pool->len; i++)
		{
			const guint32 s = g_array_index (pool, guint32, i);
			const gdouble eta = SPAN (self, s)->floor + h[s];
			guint32       e;

			taken += self->pushed[s];
			for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
			{
				const Link   *l = LINK (self, LINK_OF (self, e));
				const guint32 t = l->a == s ? l->b : l->a;

				if (seen[t] || !(h[t] > DRY) || fabs (SPAN (self, t)->floor + h[t] - eta) > 0.1)
					continue;
				seen[t] = 1;
				g_array_append_val (pool, t);
			}
		}
		rest -= taken - sign * change_pool (self, h, pool, sign * taken);
		if (pool->len > largest->len)
		{
			GArray *swap = largest;

			largest = pool;
			pool = swap;
		}
	}
	/* where a body took it from has run dry since */
	return sign * change_pool (self, h, largest, sign * rest);
}

gchar *
_lrg_liquid_flow_to_text (LrgLiquidFlow *self)
{
	g_autoptr(GByteArray) all = g_byte_array_new ();
	g_autofree gdouble   *h = g_memdup2 (self->h, sizeof (gdouble) * MAX (self->room, 1u));
	SaveHead              head;
	guint                 i;

	memset (&head, 0, sizeof head);
	head.magic = SAVE_MAGIC;
	/* the second has with each column what it carries */
	head.version = self->cargo != NULL ? 2 : 1;
	head.cell = (gfloat) self->dx;
	memcpy (head.origin, self->origin, sizeof head.origin);
	g_byte_array_append (all, (const guint8 *) &head, sizeof head);
	/* bodies displace it again when the game goes on */
	if (h != NULL)
		(void) count_bodies (self, h, -1.0);
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		const Span   *sp = SPAN (self, s);
		Column        c;

		if (h[s] <= DRY)
			continue;
		c.x = sp->x;
		c.z = sp->z;
		c.floor = sp->floor;
		c.h = (gfloat) h[s];
		c.mx = (gfloat) (self->mx[s] * h[s] / self->h[s]);
		c.mz = (gfloat) (self->mz[s] * h[s] / self->h[s]);
		g_byte_array_append (all, (const guint8 *) &c, sizeof c);
		if (self->cargo != NULL)
		{
			gfloat lot[N_CARGO];
			gint   q;

			for (q = 0; q < N_CARGO; q++)
				lot[q] = (gfloat) self->cargo[(gsize) s * N_CARGO + q];
			/* times count from when it was saved */
			lot[CARGO_AGE] -= lot[CARGO_FILM] * (gfloat) self->clock;
			lot[CARGO_HEAT] *= c.h / (gfloat) self->h[s];
			g_byte_array_append (all, (const guint8 *) lot, sizeof lot);
		}
		head.n++;
	}
	memcpy (all->data, &head, sizeof head);
	return g_base64_encode (all->data, all->len);
}

gboolean
_lrg_liquid_flow_from_text (LrgLiquidFlow *self,
                            const gchar   *text)
{
	const gdouble      cell = self->dx * self->dx;
	gsize              size = 0;
	g_autofree guchar *data = text != NULL && *text != '\0' ? g_base64_decode (text, &size) : NULL;
	SaveHead           head;
	gdouble            shift[2];
	gboolean           same;
	gsize              row;
	guint              i;

	if (data == NULL || size < sizeof head)
		return FALSE;
	memcpy (&head, data, sizeof head);
	row = sizeof (Column) + (head.version == 2 ? sizeof (gfloat) * N_CARGO : 0);
	if (head.magic != SAVE_MAGIC || (head.version != 1 && head.version != 2) || (size - sizeof head) / row != head.n ||
	    (size - sizeof head) % row != 0 || !(head.cell > 1e-4f && head.cell < 1e4f) || !isfinite (head.origin[0]) ||
	    !isfinite (head.origin[1]) || !isfinite (head.origin[2]))
		return FALSE;
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);

		self->left += self->h[s] * SPAN (self, s)->area * cell;
		self->h[s] = self->mx[s] = self->mz[s] = 0.0;
		if (self->cargo != NULL)
			memset (&self->cargo[(gsize) s * N_CARGO], 0, sizeof (gdouble) * N_CARGO);
	}
	if (head.version == 2)
		start_cargo (self);
	/* the box may have been moved or cut differently since */
	shift[0] = (head.origin[0] - self->origin[0]) / self->dx;
	shift[1] = (head.origin[2] - self->origin[2]) / self->dx;
	same = fabs (head.cell - self->dx) < 1e-5 * self->dx && fabs (shift[0] - floor (shift[0] + 0.5)) < 0.01 &&
	       fabs (shift[1] - floor (shift[1] + 0.5)) < 0.01;
	for (i = 0; i < head.n; i++)
	{
		const gdouble scale = head.cell / self->dx;
		Column        c;
		gdouble       x;
		gdouble       z;
		gdouble       volume;
		gint          s = -1;

		memcpy (&c, data + sizeof head + i * row, sizeof c);
		if (!isfinite (c.floor) || !isfinite (c.h) || !isfinite (c.mx) || !isfinite (c.mz) || !(c.h > 0.0f && c.h < 1e5f))
			continue;
		/* the middle of the column, in cells of now */
		x = shift[0] + (c.x + 0.5) * scale;
		z = shift[1] + (c.z + 0.5) * scale;
		if (same && x >= 0.0 && z >= 0.0 && x < self->n[0] && z < self->n[2])
			s = span_at (self, (gint) x, (gint) z, c.floor + 0.01);
		if (s >= 0 && fabsf (SPAN (self, s)->floor - c.floor) < 0.05f && c.h <= SPAN (self, s)->room + 50.0 * SLOT)
		{
			volume = c.h * SPAN (self, s)->area * cell;
			self->h[s] += c.h;
			self->mx[s] = CLAMP (c.mx, -FASTEST * c.h, FASTEST * c.h);
			self->mz[s] = CLAMP (c.mz, -FASTEST * c.h, FASTEST * c.h);
			activate (self, (guint32) s);
			if (head.version == 2)
			{
				gdouble *to = &self->cargo[(gsize) s * N_CARGO];
				gfloat   lot[N_CARGO];
				gint     q;

				memcpy (lot, data + sizeof head + i * row + sizeof c, sizeof lot);
				for (q = 0; q < N_CARGO; q++)
					if (isfinite (lot[q]) && fabsf (lot[q]) < 1e9f && (lot[q] >= 0.0f || q >= CARGO_HEAT))
						to[q] += lot[q];
				to[CARGO_AGE] += to[CARGO_FILM] * self->clock;
			}
			else if (self->cargo != NULL)
				bring_cargo (self, (guint32) s, self->h[s] - c.h, FALSE);
		}
		else
		{
			/* the floor is another: as near to it as there is one */
			gfloat p[3];

			p[0] = (gfloat) (self->origin[0] + x * self->dx);
			p[1] = c.floor + 0.05f;
			p[2] = (gfloat) (self->origin[2] + z * self->dx);
			volume = change_volume (self, p, 0.5 * head.cell, (gdouble) c.h * head.cell * head.cell, NULL, FALSE);
		}
		self->added += volume;
	}
	/* and the bodies that are in it now; they will ask for that room back */
	(void) change_volume (self, self->owed_at, self->dx * 4.0, count_bodies (self, self->h, 1.0), NULL, FALSE);
	disturb (self);
	return TRUE;
}
