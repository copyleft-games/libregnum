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
#include "../graphics/lrg-water-surface-private.h"
#include "../core/lrg-worker-team-private.h"

G_DEFINE_BOXED_TYPE (LrgLiquidLoad, lrg_liquid_load, lrg_liquid_load_copy, lrg_liquid_load_free)
G_DEFINE_BOXED_TYPE (LrgLiquidFall, lrg_liquid_fall, lrg_liquid_fall_copy, lrg_liquid_fall_free)

#define DRY        (1e-5)   /* m: thinner than this is no liquid */
#define SLOT       (1e-4)   /* how much room a full span has above its ceiling for a metre of head: rounding */
#define BRIM       (0.95)   /* from here on a span may be full at the end of a step */
#define ORIFICE    (0.61)   /* discharge coefficient of a sharp opening */
#define WEIR       (0.544)  /* critical flow, (2/3)^1.5 */
#define OPEN_MIN   (0.02f)
#define FLOOR_OPEN (0.3f)   /* a hole in a floor smaller than this is none */
#define COURANT    (0.48)
#define MAX_STEPS  (400)
#define GRAIN      (512)    /* spans or links a worker takes at once */
#define FASTEST    (25.0)   /* m/s: nothing on a floor flows faster */
#define THIN       (0.003)  /* m under a ceiling: less is no surface but a film of air */
#define HATCH      (256u)   /* spans: what is larger is no hatch */
#define MOST       (1e9)    /* m3 at once: more is a mistake */
#define CELSIUS    (273.15)
#define THINNEST   (2e-5)   /* m: a film this thin spreads no more */
#define MATTERS    (LRG_LIQUID_FLOW_MAX_MATTERS)
#define SOUND      (1480.0) /* m/s in the liquid, for a room that is full of it */
#define TORN       (2300.0) /* Pa: at less it boils (water of 20 degrees) */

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
	gfloat wall[4];      /* closed share of each side; below 0 where openings lie over each other */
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
	gfloat  throat;      /* m2 through the hole that liquid rises in behind it, for each it has in the
	                      * link; 1 where it need not rise through one, */
	gfloat  rise;        /* and how long that is, m */
	guint32 known;       /* the change of the place the two are of */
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
	guint32 solved;      /* the step in which @found is what flows, found with the pressures */
	gdouble found;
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

/* An opening whose flow is found together with the pressures on its two sides. */
typedef struct
{
	guint32 link;
	gint32  end[2];      /* the unknown heads of a and b, -1 for one that is known */
	gdouble head;        /* what is known of that of a less that of b, m */
	gdouble was;         /* m2/s in the last step */
	gdouble push[2];     /* m2/s that a metre more makes, when it comes from a and from b */
	gdouble held[2];     /* m that are lost to an opening that is not covered behind */
	gdouble loss[2];
	gdouble keep[2];
	gdouble most[2];
	gdouble weight;      /* m3 for a metre, now */
} Gate;

/* A span that is full to its ceiling, or may be soon. */
typedef struct
{
	guint32 span;
	gint32  pocket;      /* the unknown of the air over it, or -1 */
	gdouble comes;       /* m3 from outside in this step */
	gdouble weight;
} Brim;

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
	guint32            changes;        /* of the place, from 1 on */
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

	/* closed air over the liquid, see _lrg_liquid_flow_set_pockets() */
	LiquidPocketFunc   pocket_func;
	LiquidPressedFunc  pocket_pressed;
	gpointer           pocket_data;
	GArray            *pockets;        /* LiquidPocket */
	guint16           *pocket;         /* per span: its number, 0 for none */
	guint32           *pocket_round;   /* the advance that is of */
	gdouble           *pocket_had;     /* m3 of liquid under each when the advance began */
	GArray            *gates;          /* Gate, of this step */
	GArray            *brims;          /* Brim, likewise; their heads are the first unknowns, */
	gdouble           *unknown;        /* and those of the pockets the rest: 7 arrays, */
	guint              n_unknown;
	guint              unknown_room;   /* of that many */
	gdouble           *over;           /* per span: metres of head above a ceiling that holds it */
	guint32           *brim_of;        /* and its number + 1 in brims, while that is of it */
	guint32           *mark;           /* per span, for _lrg_liquid_flow_visit() */
	guint32           *looked;         /* and for spans_around(): the look that found it */
	guint32            look;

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
	gfloat            *crown;          /* 4 per span: the heights of its corners */
	gint32            *near;           /* 4 per span: who has the same surface at its sides, */
	guint              near_room;      /* and for how many spans that is */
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

/* The height to which liquid would rise in a pipe on top.  A full span has no surface:
 * it is pressed against its ceiling. */
static inline gdouble
head_of (LrgLiquidFlow *self,
         guint32        i)
{
	const Span   *s = SPAN (self, i);
	const gdouble h = self->h[i];

	return h < s->room * (1.0 - 1e-6) ? s->floor + h : s->floor + s->room + self->over[i];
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
			/* a ceiling off the lattice, or something that comes down: thin air under it
			 * counts for the cell below */
			if (y < self->n[1] && n_area > 0)
				s.room += (gfloat) (CLAMP (last / s.area - 1.0f, -0.95f, 0.5f) * self->dx);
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
				l.top = (gfloat) (self->origin[1] + (full > 1 ? y - 1 + MIN (face_last / width, 1.5f) : y) * self->dx);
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
		s->wall[k] -= l->width;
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
	self->pocket = more_of (self->pocket, sizeof (guint16), old, n);
	self->pocket_round = more_of (self->pocket_round, sizeof (guint32), old, n);
	self->mark = more_of (self->mark, sizeof (guint32), old, n);
	self->looked = more_of (self->looked, sizeof (guint32), old, n);
	self->over = more_of (self->over, sizeof (gdouble), old, n);
	self->brim_of = more_of (self->brim_of, sizeof (guint32), old, n);
}

/* Puts a volume as near to a span as there is room, for liquid a solid pushed
 * away. */
static gboolean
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
		return TRUE;
	}
	return FALSE;
}

/* What @area m2 of floor carried has left with its liquid. */
static void
lose_cargo (LrgLiquidFlow *self,
            const gdouble *cargo,
            gdouble        area)
{
	gint q;

	for (q = 0; q < N_CARGO; q++)
		/* what is gone lies nowhere */
		self->cargo_left[q >= CARGO_BED && q < CARGO_HEAT ? q - CARGO_BED + CARGO_MATTER : q] += cargo[q] * area;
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

/* @share of what the liquid of a floor that was carried, to one that is. */
static void
pass_cargo (LrgLiquidFlow *self,
            guint32        to,
            const Past    *was,
            gdouble        share)
{
	gint q;

	for (q = 0; self->cargo != NULL && q < N_CARGO; q++)
		self->cargo[(gsize) to * N_CARGO + q] += was->cargo[q] * was->span.area / SPAN (self, to)->area * share;
}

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

/* A floor below the liquid outside is looked at though it is dry: some may come in. */
static void
wait_for_sea (LrgLiquidFlow *self,
              guint32        i)
{
	if (self->outer && SPAN (self, i)->outside && SPAN (self, i)->floor < self->outer_level)
		activate (self, i);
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
	self->changes++;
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
				self->h[i] = self->mx[i] = self->mz[i] = self->old_h[i] = self->pushed[i] = self->over[i] = 0.0;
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
				self->mark[number] = 0;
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
	/* the sea may stand before what is open now */
	for (z = lo[1]; z <= hi[1]; z++)
		for (x = lo[0]; x <= hi[0]; x++)
		{
			const guint c = (guint) (x + self->n[0] * z);

			for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
				wait_for_sea (self, i);
		}

	/* the liquid */
	for (k = 0; k < past->len; k++)
	{
		const Past   *was = &g_array_index (past, Past, k);
		const Span   *s = &was->span;
		const guint   col = (guint) (s->x + self->n[0] * s->z);
		const gdouble v = was->h * s->area;
		const gdouble eta = s->floor + MIN (was->h, (gdouble) s->room);
		gdouble       left = v;
		gint          to = -1;

		if (was->h == 0.0 && was->pushed == 0.0 && !has_cargo (was->cargo))
			continue;
		/* What is now in the same air has it, or below where the floor has gone.
		 * Where something hangs in the liquid there is some under it and some over
		 * it: from the ground up to where it stood. */
		for (i = self->column[col]; i < LAST_SPAN (self, col); i++)
		{
			const Span   *t = SPAN (self, i);
			const gdouble top = t->floor + t->room;
			gdouble       part;

			if (t->floor >= eta + 0.01 || top <= s->floor)
				continue;
			part = CLAMP ((MIN (eta, top) - t->floor) * t->area - self->h[i] * t->area, 0.0, left);
			if (part <= 0.0 && top <= eta)
				continue;
			self->h[i] += part / t->area;
			if (v > 0.0)
			{
				self->mx[i] += was->mx * s->area / t->area * part / v;
				self->mz[i] += was->mz * s->area / t->area * part / v;
			}
			if (v > 0.0)
				pass_cargo (self, i, was, part / v);
			left -= part;
			to = (gint) i;
			activate (self, i);
		}
		if (to >= 0)
			self->pushed[to] += was->pushed;
		/* what lies on a dry floor */
		if (to >= 0 && !(v > 0.0))
			pass_cargo (self, (guint32) to, was, 1.0);
		if (left <= 0.0 && (to >= 0 || !has_cargo (was->cargo)))
			continue;
		if (to >= 0 && SPAN (self, to)->floor + SPAN (self, to)->room > eta)
		{
			/* its place is less, and it stands higher */
			self->h[to] += left / SPAN (self, to)->area;
			self->mx[to] += was->mx * s->area / SPAN (self, to)->area * left / v;
			self->mz[to] += was->mz * s->area / SPAN (self, to)->area * left / v;
			pass_cargo (self, (guint32) to, was, left / v);
			continue;
		}
		{
			const gdouble share = v > 0.0 ? left / v : 1.0;
			gdouble       lot[N_CARGO];
			gint          q;

			for (q = 0; q < N_CARGO; q++)
				lot[q] = was->cargo[q] * s->area * share;
			if (!place_near (self, s->x, s->z, s->floor, eta, left * cell, to >= 0 ? 0.0 : was->pushed, lot))
			{
				self->left += left * cell;
				lose_cargo (self, lot, cell);
			}
		}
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

/* The closed air over a span, 0 for none.  A column that touches the ceiling of a
 * room with air in it is under it all the same: else it would draw liquid up from
 * those beside it. */
static inline guint
pocket_over (LrgLiquidFlow *self,
             guint32        i)
{
	return self->pocket_round[i] == self->round ? self->pocket[i] : 0;
}

/* Whether the airs over the two ends of a link are not one and it is under water.
 * Over an opening that is not they meet, and LrgAirGas evens them out. */
static inline gboolean
is_gate (LrgLiquidFlow *self,
         const Link    *l)
{
	if (self->pockets->len == 0 || pocket_over (self, l->a) == pocket_over (self, l->b))
		return FALSE;
	return MAX (head_of (self, l->a), head_of (self, l->b)) >= l->top - 1e-6;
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
	if (flux->solved == self->now)
	{
		const gdouble deep = MAX (l->top - l->sill, 0.005);
		const gdouble q = flux->found / l->width;

		flux->q = flux->found;
		flux->momentum[0] = 0.5 * g * ha * ha * l->width;
		flux->momentum[1] = 0.5 * g * hb * hb * l->width;
		if (q > 0.0)
		{
			flux->momentum[0] += flux->q * (l->dir == 0 ? self->mx[l->a] : self->mz[l->a]) / MAX (ha, 0.005);
			flux->momentum[1] += flux->q * MIN (q / deep, 6.0);
		}
		else if (q < 0.0)
		{
			flux->momentum[1] += flux->q * (l->dir == 0 ? self->mx[l->b] : self->mz[l->b]) / MAX (hb, 0.005);
			flux->momentum[0] += flux->q * MAX (q / deep, -6.0);
		}
		return;
	}
	eta_a = head_of (self, l->a);
	eta_b = head_of (self, l->b);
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

	if (l->narrow || climb || hi > l->top)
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
			/* the laws below have losses of their own */
			const gdouble loss = 0.05;
			gdouble       fall = CLAMP (diff, -hi + l->sill, hi - l->sill);
			gdouble       most;

			const gdouble was = flux->q / w;     /* per metre of the opening */

			q = (was + dt * g * depth * fall / self->dx) /
			    (1.0 + dt * loss * fabs (was) / (2.0 * depth * self->dx));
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
		/* what has run dry gives nothing, however fast it was */
		if (flux->q != 0.0 && !self->active[flux->q > 0.0 ? LINK (self, number)->a : LINK (self, number)->b])
			flux->q = flux->momentum[2] = 0.0;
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
		if (l->sill - head_of (self, to) > 0.1)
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
		const gdouble  drop = l->sill - head_of (self, to);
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

				if (sp->outside & (1u << side))
					continue;
				if (sp->wall[side] < 0.0f)
				{
					/* over and under something that hangs in the liquid: each of the two
					 * openings has brought the pressure of the whole side */
					sum[2 + side / 2] -= sign * sp->wall[side] * 0.5 * g * before * before;
					continue;
				}
				if (sp->wall[side] <= 0.0f)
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
		if (h > BRIM * sp->room || creeps (self, nu, h))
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

/* Which closed air a span is under: asked for once an advance. */
static void
find_pocket (LrgLiquidFlow *self,
             guint32        s)
{
	const Span *sp = SPAN (self, s);
	gfloat      p[3];
	guint       number;

	p[0] = (gfloat) (self->origin[0] + (sp->x + 0.5) * self->dx);
	p[1] = (gfloat) (sp->floor + MIN (self->h[s] + 0.25 * self->dx, 0.9 * sp->room));
	p[2] = (gfloat) (self->origin[2] + (sp->z + 0.5) * self->dx);
	number = self->pocket_func (p, self->mark[s], self->pocket_data);
	self->pocket[s] = (guint16) (number <= self->pockets->len ? number : 0);
	self->pocket_round[s] = self->round;
}

/* m3 of liquid under each pocket. */
static void
count_pockets (LrgLiquidFlow *self,
               gdouble       *out)
{
	const gdouble cell = self->dx * self->dx;
	guint         i;

	memset (out, 0, self->pockets->len * sizeof *out);
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		const guint   number = pocket_over (self, s);

		if (number != 0)
			out[number - 1u] += self->h[s] * SPAN (self, s)->area * cell;
	}
}

/* m3 that air of a pocket takes at an absolute pressure, and how many less for a Pa
 * more: it is pressed together so fast that no warmth leaves it.  Where the liquid is
 * torn apart steam takes what room there is. */
static inline gdouble
air_at (const LiquidPocket *p,
        gdouble             pressure,
        gdouble            *out_slope)
{
	const gdouble at = MAX (pressure, TORN);
	const gdouble v = p->volume * pow (p->pressure / at, 1.0 / p->gamma);
	const gdouble slope = v / (p->gamma * at);

	*out_slope = pressure < TORN ? slope + 1e-3 : slope;
	return v + (at - pressure) * *out_slope;
}

/* What flows through a gate with @drop metres more head on a, m2/s, and how much more
 * for a metre more.  Liquid has inertia, and what it loses is the speed in a sharp
 * opening.  The more head there is the more flows, always: so there is one solution. */
static inline gdouble
gate_flow (const Gate *gate,
           gdouble     drop,
           gdouble    *out_slope)
{
	guint turn;

	for (turn = 0; turn < 2; turn++)
	{
		/* first the way it went */
		const guint   up = (gate->was >= 0.0) == (turn == 0) ? 0 : 1;
		const gdouble sign = up == 0 ? 1.0 : -1.0;
		const gdouble push = sign * gate->was + gate->push[up] * (sign * drop - gate->held[up]);
		gdouble       root;
		gdouble       q;

		if (push <= 0.0 || gate->push[up] <= 0.0)
			continue;
		root = sqrt (gate->keep[up] * gate->keep[up] + 4.0 * gate->loss[up] * push);
		q = 2.0 * push / (gate->keep[up] + root);
		*out_slope = gate->push[up] / root;
		if (q > gate->most[up])
		{
			q = gate->most[up];
			*out_slope *= 1e-3;
		}
		return sign * q;
	}
	*out_slope = 0.0;
	return 0.0;
}

/* Liquid that comes from under a low ceiling into a place that is higher rises there: in
 * a hatch or a shaft through all of its opening, which may be much less than its
 * sides below have.  Finds how large that is, for all links around it. */
static void
find_throat (LrgLiquidFlow *self,
             guint32        number)
{
	Link         *l = LINK (self, number);
	const gfloat  top = l->top;
	guint32       spans[HATCH];
	guint         n = 0;
	gdouble       plan = 0.0;
	gdouble       sides = 0.0;
	gdouble       above = 0.0;
	guint         i;
	guint32       e;
	guint         turn;
	gfloat        throat = 1.0f;
	gfloat        rise = 0.0f;
	const guint32 first = SPAN (self, l->a)->floor + SPAN (self, l->a)->room > SPAN (self, l->b)->floor + SPAN (self, l->b)->room ? l->a : l->b;

	const guint32 other = first == l->a ? l->b : l->a;

	l->throat = 1.0f;
	l->rise = 0.0f;
	l->known = self->changes;
	/* a lintel between two places that are higher is an opening in a wall */
	if (SPAN (self, first)->floor + SPAN (self, first)->room < top + 0.02f || SPAN (self, first)->outside
	    || SPAN (self, other)->floor + SPAN (self, other)->room > top + 0.02f)
		return;
	if (++self->look == 0)
	{
		memset (self->looked, 0, self->room * sizeof *self->looked);
		self->look = 1;
	}
	spans[n++] = first;
	self->looked[first] = self->look;
	for (i = 0; i < n; i++)
	{
		plan += SPAN (self, spans[i])->area;
		if (SPAN (self, spans[i])->outside)
			return;
		for (e = self->first_link[spans[i]]; e < LAST_LINK (self, spans[i]); e++)
		{
			const Link   *k = LINK (self, LINK_OF (self, e));
			const guint32 t = k->a == spans[i] ? k->b : k->a;

			if (k->sill >= top - 0.02f)
			{
				/* over the edge of the hole */
				above = above > 0.0 ? MIN (above, (gdouble) k->sill) : k->sill;
				continue;
			}
			if (k->top <= top + 0.02f)
			{
				sides += (k->top - k->sill) * k->width / self->dx;
				continue;
			}
			if (self->looked[t] == self->look)
				continue;
			if (n == HATCH)
				return;
			self->looked[t] = self->look;
			spans[n++] = t;
		}
	}
	if (sides > plan)
	{
		throat = (gfloat) MAX (plan / sides, 0.01);
		/* what moves before and behind a hole is as long as 0.8 of its width */
		rise = (gfloat) (MAX (above - top, 0.0) + 0.8 * sqrt (plan) * self->dx);
	}
	for (turn = 0; turn < n; turn++)
		for (e = self->first_link[spans[turn]]; e < LAST_LINK (self, spans[turn]); e++)
		{
			Link         *k = LINK (self, LINK_OF (self, e));
			const guint32 t = k->a == spans[turn] ? k->b : k->a;

			/* another ceiling makes another hole of it */
			if (k->sill >= top - 0.02f || k->top != top || SPAN (self, t)->floor + SPAN (self, t)->room > top + 0.02f)
				continue;
			k->throat = throat;
			k->rise = rise;
			k->known = self->changes;
		}
}

/* The two unknowns a gate hangs on, and what is known. */
static void
make_gate (LrgLiquidFlow *self,
           guint32        number)
{
	const Link   *l = LINK (self, number);
	const Flux   *flux = FLUX (self, number);
	const guint32 at[2] = { l->a, l->b };
	const gdouble g = self->gravity;
	const gdouble nu = self->liquid->viscosity / self->liquid->density;
	const gdouble middle = 0.5 * (l->sill + l->top);
	gdouble       eta[2];
	gdouble       speed[2];          /* squared */
	gdouble       length;
	Gate          gate;
	guint         k;

	memset (&gate, 0, sizeof gate);
	if (l->known != self->changes)
		find_throat (self, number);
	length = self->dx + l->rise / l->throat;
	gate.link = number;
	gate.was = flux->when + 1u == self->now ? flux->q / l->width : 0.0;
	for (k = 0; k < 2; k++)
	{
		const guint pocket = pocket_over (self, at[k]);

		eta[k] = head_of (self, at[k]);
		speed[k] = self->h[at[k]] > 0.01 ? (self->mx[at[k]] * self->mx[at[k]] + self->mz[at[k]] * self->mz[at[k]]) / (self->h[at[k]] * self->h[at[k]])
		                                 : 0.0;
		gate.end[k] = self->brim_of[at[k]] != 0 ? (gint32) self->brim_of[at[k]] - 1
		              : pocket != 0 ? (gint32) (self->brims->len + pocket - 1u) : -1;
		if (self->brim_of[at[k]] == 0)
			gate.head += k == 0 ? eta[k] : -eta[k];
	}
	for (k = 0; k < 2; k++)
	{
		const Span   *s = SPAN (self, at[k]);
		const gdouble depth = MIN (s->floor + MIN (self->h[at[k]], (gdouble) s->room), (gdouble) l->top) - l->sill;

		gate.most[k] = G_MAXDOUBLE;
		if (depth <= 0.0 || self->h[at[k]] <= DRY)
			continue;
		gate.push[k] = self->dt * g * depth / length;
		/* liquid that comes from under a higher ceiling draws together */
		gate.loss[k] = (l->narrow || l->throat < 1.0f || l->top < s->floor + s->room - 0.02f ? 1.0 / (ORIFICE * ORIFICE) : 0.05)
		               * self->dt / (2.0 * depth * length * l->throat * l->throat);
		/* between a floor and a ceiling it sticks to both */
		gate.keep[k] = 1.0 + self->dt * 12.0 * nu / (depth * depth);
		/* it shoots out against the air when the liquid behind is low */
		if (self->brim_of[at[1u - k]] == 0)
			gate.held[k] = MAX (middle - eta[1u - k], 0.0);
		/* What is faster behind has got that from its pressure, and what is slower does not give
		 * it all back: else a passage under water would pump, round and round.  The loss of a
		 * sharp opening has it in it. */
		if (self->brim_of[at[1u - k]] != 0 && gate.loss[k] < 0.5 * self->dt / (2.0 * depth * length))
			gate.held[k] += MAX (speed[1u - k] - speed[k], 0.0) / (2.0 * g);
		/* what flows through a full span is not taken from what is in it */
		if (self->brim_of[at[k]] == 0)
			gate.most[k] = 0.9 * self->h[at[k]] * s->area * self->dx / (self->dt * l->width);
	}
	g_array_append_val (self->gates, gate);
}

/* The m3 that are wrong for each unknown with the heads @x, in @rest: what a brim has
 * more than came to it, and what a pocket has too little.  This is the slope of
 * something that has one lowest place.  With @diagonal also its second slopes, there and
 * in the weights of gates and brims. */
static void
find_rest (LrgLiquidFlow *self,
           const gdouble *x,
           gdouble       *rest,
           gdouble       *diagonal)
{
	const guint   brims = self->brims->len;
	const gdouble area = self->dx * self->dt;
	const gdouble weight = self->liquid->density * self->gravity;
	guint         i;

	memset (rest, 0, self->n_unknown * sizeof *rest);
	if (diagonal != NULL)
		memset (diagonal, 0, self->n_unknown * sizeof *diagonal);
	for (i = 0; i < self->gates->len; i++)
	{
		Gate         *gate = &g_array_index (self->gates, Gate, i);
		const gint32  a = gate->end[0];
		const gint32  b = gate->end[1];
		const gdouble wide = LINK (self, gate->link)->width * area;
		gdouble       slope;
		const gdouble v = wide * gate_flow (gate, gate->head + (a >= 0 ? x[a] : 0.0) - (b >= 0 ? x[b] : 0.0), &slope);

		if (a >= 0)
			rest[a] += v;
		if (b >= 0)
			rest[b] -= v;
		if (diagonal == NULL)
			continue;
		gate->weight = slope * wide;
		if (a >= 0)
			diagonal[a] += gate->weight;
		if (b >= 0)
			diagonal[b] += gate->weight;
	}
	for (i = 0; i < brims; i++)
	{
		Brim         *brim = &g_array_index (self->brims, Brim, i);
		const Span   *s = SPAN (self, brim->span);
		const gdouble has = s->area * self->dx * self->dx;
		const gdouble y = x[i] - (brim->pocket >= 0 ? x[brim->pocket] : 0.0) - s->floor;
		const gdouble h = y > s->room ? s->room + SLOT * (y - s->room) : MAX (y, SLOT * y);
		const gdouble more = has * (h - self->h[brim->span]);

		rest[i] += more - brim->comes;
		if (brim->pocket >= 0)
			rest[brim->pocket] -= more;
		if (diagonal == NULL)
			continue;
		brim->weight = has * (y > s->room || y < 0.0 ? SLOT : 1.0);
		diagonal[i] += brim->weight;
		if (brim->pocket >= 0)
			diagonal[brim->pocket] += brim->weight;
	}
	for (i = 0; i < self->pockets->len; i++)
	{
		const LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, i);
		const gdouble       pressure = p->pressure + weight * x[brims + i] - p->excess;
		/* the liquid in it gives a little too: without air that is all */
		const gdouble       soft = MAX (self->pocket_had[i] + p->gained, 0.0) / (self->liquid->density * SOUND * SOUND);
		gdouble             slope;
		const gdouble       air = air_at (p, pressure, &slope);

		rest[brims + i] += p->vacancy - p->gained - air + soft * (pressure - 101325.0);
		if (diagonal != NULL)
			diagonal[brims + i] += (slope + soft) * weight;
	}
}

/* Solves the linear system of the weights by conjugate gradients. */
static void
solve_heads (LrgLiquidFlow *self,
             const gdouble *rest,
             const gdouble *diagonal,
             gdouble       *x,
             gdouble       *r,
             gdouble       *q,
             gdouble       *w,
             gdouble        within)
{
	const guint n = self->n_unknown;
	gdouble     rho = 0.0;
	gdouble     first;
	guint       turn;
	guint       i;

	for (i = 0; i < n; i++)
	{
		x[i] = 0.0;
		r[i] = rest[i];
		q[i] = r[i] / diagonal[i];
		rho += r[i] * q[i];
	}
	first = rho;
	for (turn = 0; turn < 4u * n + 20u && rho > within * within * first && rho > 0.0; turn++)
	{
		gdouble alpha = 0.0;
		gdouble next = 0.0;

		for (i = 0; i < n; i++)
			w[i] = diagonal[i] * q[i];
		for (i = 0; i < self->gates->len; i++)
		{
			const Gate *gate = &g_array_index (self->gates, Gate, i);

			if (gate->end[0] < 0 || gate->end[1] < 0)
				continue;
			w[gate->end[0]] -= gate->weight * q[gate->end[1]];
			w[gate->end[1]] -= gate->weight * q[gate->end[0]];
		}
		for (i = 0; i < self->brims->len; i++)
		{
			const Brim *brim = &g_array_index (self->brims, Brim, i);

			if (brim->pocket < 0)
				continue;
			w[i] -= brim->weight * q[brim->pocket];
			w[brim->pocket] -= brim->weight * q[i];
		}
		for (i = 0; i < n; i++)
			alpha += q[i] * w[i];
		if (!(alpha > 0.0))
			break;
		alpha = rho / alpha;
		for (i = 0; i < n; i++)
		{
			x[i] += alpha * q[i];
			r[i] -= alpha * w[i];
			next += r[i] * r[i] / diagonal[i];
		}
		for (i = 0; i < n; i++)
			q[i] = r[i] / diagonal[i] + next / rho * q[i];
		rho = next;
	}
}

/* What is pressed: spans that are full, and closed air.  Their heads at the end of the
 * step are found together with what flows through all openings that touch them, by
 * Newton's method, so no step is too long and no pocket too small; a span has never more
 * in it than there is room (Casulli and Stelling 2013), and needs no slot. */
static void
press (LrgLiquidFlow *self)
{
	g_autofree gdouble *has = NULL;
	const gdouble       weight = self->liquid->density * self->gravity;
	gdouble            *x;
	gdouble            *rest;
	gdouble            *diagonal;
	gdouble            *step;
	guint               turn;
	guint               i;

	g_array_set_size (self->gates, 0);
	for (i = 0; i < self->brims->len; i++)
		self->brim_of[g_array_index (self->brims, Brim, i).span] = 0;
	g_array_set_size (self->brims, 0);
	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		const Span   *sp = SPAN (self, s);
		Brim          brim;

		if (self->h[s] <= BRIM * sp->room)
			continue;
		brim.span = s;
		brim.pocket = -1;
		brim.comes = self->sum[s * 4 + 1] * self->dt * self->dx;
		brim.weight = 0.0;
		g_array_append_val (self->brims, brim);
		self->brim_of[s] = self->brims->len;
	}
	self->n_unknown = self->brims->len + self->pockets->len;
	if (self->n_unknown == 0)
		return;
	for (i = 0; i < self->busy->len; i++)
	{
		const guint32 number = g_array_index (self->busy, guint32, i);
		const Link   *l = LINK (self, number);

		if (self->brim_of[l->a] != 0 || self->brim_of[l->b] != 0 || is_gate (self, l))
			make_gate (self, number);
	}
	if (self->n_unknown > self->unknown_room)
	{
		self->unknown_room = self->n_unknown + self->n_unknown / 4 + 16;
		self->unknown = g_renew (gdouble, self->unknown, (gsize) self->unknown_room * 7);
	}
	x = self->unknown;
	rest = x + self->unknown_room;
	diagonal = rest + self->unknown_room;
	step = diagonal + self->unknown_room;
	if (self->pockets->len > 0)
	{
		has = g_new (gdouble, self->pockets->len);
		count_pockets (self, has);
	}
	for (i = 0; i < self->pockets->len; i++)
	{
		LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, i);

		p->gained = has[i] - self->pocket_had[i];
		x[self->brims->len + i] = (p->excess + p->now - p->pressure) / weight;
	}
	for (i = 0; i < self->brims->len; i++)
	{
		Brim       *brim = &g_array_index (self->brims, Brim, i);
		const guint pocket = pocket_over (self, brim->span);

		if (pocket != 0)
			brim->pocket = (gint32) (self->brims->len + pocket - 1u);
		x[i] = head_of (self, brim->span) + (brim->pocket >= 0 ? x[brim->pocket] : 0.0);
	}
	for (turn = 0; turn < 40; turn++)
	{
		gdouble *now = step + self->unknown_room;
		gdouble  most = 0.0;
		gdouble  before = 0.0;
		gdouble  far = 1.0;
		guint    cut;

		find_rest (self, x, rest, diagonal);
		solve_heads (self, rest, diagonal, step, now, now + self->unknown_room, now + 2 * self->unknown_room, 1e-6);
		for (i = 0; i < self->n_unknown; i++)
		{
			most = MAX (most, fabs (step[i]));
			before += step[i] * rest[i];
		}
		if (!isfinite (most))
			break;
		/* not further than to the lowest place that way */
		for (cut = 0; cut < 12; cut++)
		{
			gdouble after = 0.0;

			for (i = 0; i < self->n_unknown; i++)
				now[i] = x[i] - far * step[i];
			if (most * far < 1e-8)
				break;
			find_rest (self, now, now + self->unknown_room, NULL);
			for (i = 0; i < self->n_unknown; i++)
				after += step[i] * now[self->unknown_room + i];
			if (after > -0.3 * before)
				break;
			far *= CLAMP (before / (before - after), 0.05, 0.7);
		}
		memcpy (x, now, self->n_unknown * sizeof *x);
		if (most * far < 1e-7)
			break;
	}
	for (i = 0; i < self->gates->len; i++)
	{
		const Gate   *gate = &g_array_index (self->gates, Gate, i);
		Flux         *flux = FLUX (self, gate->link);
		gdouble       slope;

		flux->solved = self->now;
		flux->found = LINK (self, gate->link)->width
		              * gate_flow (gate, gate->head + (gate->end[0] >= 0 ? x[gate->end[0]] : 0.0)
		                                 - (gate->end[1] >= 0 ? x[gate->end[1]] : 0.0), &slope);
	}
	for (i = 0; i < self->brims->len; i++)
	{
		const Brim *brim = &g_array_index (self->brims, Brim, i);
		const Span *s = SPAN (self, brim->span);

		self->over[brim->span] = MAX (x[i] - (brim->pocket >= 0 ? x[brim->pocket] : 0.0) - s->floor - s->room, 0.0);
	}
	for (i = 0; i < self->pockets->len; i++)
	{
		LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, i);

		p->now = MAX (p->pressure + weight * x[self->brims->len + i] - p->excess, TORN);
	}
}

/* m3/s of liquid that come to a pocket for each Pa less, all others giving way too. */
static gdouble
gives (LrgLiquidFlow *self,
       guint          pocket)
{
	const gdouble weight = self->liquid->density * self->gravity;
	const guint   at = self->brims->len + pocket;
	gdouble      *x = self->unknown;
	gdouble      *rest = x + self->unknown_room;
	gdouble      *diagonal = rest + self->unknown_room;
	gdouble      *step = diagonal + self->unknown_room;
	gdouble       own;

	if (at >= self->n_unknown)
		return 0.0;
	find_rest (self, x, rest, diagonal);
	(void) air_at (&g_array_index (self->pockets, LiquidPocket, pocket), g_array_index (self->pockets, LiquidPocket, pocket).now, &own);
	memset (rest, 0, self->n_unknown * sizeof *rest);
	rest[at] = 1.0;
	solve_heads (self, rest, diagonal, step, step + self->unknown_room, step + 2 * self->unknown_room, step + 3 * self->unknown_room, 1e-3);
	/* what a m3 raises the pressure, without what the air itself gives */
	return step[at] > 0.0 ? MAX (1.0 / step[at] / weight - own, 0.0) / self->dt : 0.0;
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
	if (self->pockets->len > 0)
	{
		/* what became wet under closed air is under it too */
		for (i = n; i > 0 && self->pocket_round[g_array_index (self->wet, guint32, i - 1u)] != self->round; i--)
			find_pocket (self, g_array_index (self->wet, guint32, i - 1u));
	}
	run_pass (self, n, find_slopes);
	for (i = 0; i < self->rim->len; i++)
		outer_flux (self, g_array_index (self->rim, guint32, i), dt);
	press (self);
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
			if (self->pockets->len > 0)
				find_pocket (self, to);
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
		if (h > BRIM * sp->room)
			/* it has no surface for waves */
			c = MAX (fabs (self->mx[s]), fabs (self->mz[s])) / h / CLAMP (sp->area, 0.8f, 1.0f);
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

static void start_cargo (LrgLiquidFlow *self);

/* A floor's liquid was @before metres deep: what came has what is brought now,
 * what went took its share.  Bodies only make room, they are neither warm nor
 * muddy. */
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

/* The liquid that a body at a point pushes away or lets back, and that is joined to
 * it: spans in @out, with weights that become nothing at @radius, so that a body
 * that moves does it smoothly. */
static void
spans_around (LrgLiquidFlow *self,
              const gfloat  *point,
              gdouble        radius,
              GArray        *out,
              GArray        *weights)
{
	const gdouble cx = (point[0] - self->origin[0]) / self->dx - 0.5;
	const gdouble cz = (point[2] - self->origin[2]) / self->dx - 0.5;
	const gdouble reach = MAX (radius / self->dx, 1.5);
	const gint    middle = span_near (self, point);
	guint32       first = (guint32) middle;
	gboolean      free;
	guint         k;

	g_array_set_size (out, 0);
	g_array_set_size (weights, 0);
	if (middle < 0)
		return;
	if (++self->look == 0)
	{
		memset (self->looked, 0, self->room * sizeof *self->looked);
		self->look = 1;
	}
	self->looked[first] = self->look;
	free = self->h[first] < SPAN (self, first)->room - THIN;
	g_array_append_val (out, first);
	for (k = 0; k < out->len; k++)
	{
		const guint32 s = g_array_index (out, guint32, k);
		const Span   *sp = SPAN (self, s);
		const gdouble d = ((sp->x - cx) * (sp->x - cx) + (sp->z - cz) * (sp->z - cz)) / (reach * reach);
		const gdouble w = d < 1.0 && self->h[s] > DRY ? (1.0 - d) * (1.0 - d) : 0.0;
		guint32       e;

		g_array_append_val (weights, w);
		if (d >= 1.0)
			continue;
		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const guint32 t = l->a == s ? l->b : l->a;

			/* Not behind a wall; and where there is a surface it takes what comes, not a
			 * place beside it that is full: that would be a blow. */
			if (self->looked[t] == self->look || !(l->sill < head_of (self, s))
			    || (free && self->h[t] >= SPAN (self, t)->room - THIN))
				continue;
			self->looked[t] = self->look;
			g_array_append_val (out, t);
		}
	}
}

/* The room a body takes (m3), or gives back; returns what was done.
 *
 * A body feels the surface around it, which what it pushes away raises: that has to be
 * a small part of its own depth, or it would lift itself, ever higher.  So it is spread
 * over more than its shadow, in a corner too. */
static gdouble
change_body (LrgLiquidFlow *self,
             const gfloat  *point,
             gdouble        radius,
             gdouble        volume)
{
	g_autoptr(GArray) under = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray) weights = g_array_new (FALSE, FALSE, sizeof (gdouble));
	const gdouble     cell = self->dx * self->dx;
	gdouble           wide = 1.75 * radius;
	gdouble           sum = 0.0;
	gdouble           done = 0.0;
	guint             turn;
	guint             i;

	for (turn = 0; turn < 6; turn++, wide *= 1.5)
	{
		const gdouble before = sum;

		spans_around (self, point, wide, under, weights);
		sum = 0.0;
		for (i = 0; i < under->len; i++)
			sum += g_array_index (weights, gdouble, i) * SPAN (self, g_array_index (under, guint32, i))->area * cell;
		if (sum >= 2.5 * G_PI * radius * radius || (turn > 0 && sum < 1.02 * before))
			break;
	}
	if (sum <= 0.0)
		return 0.0;
	for (i = 0; i < under->len; i++)
	{
		const guint32 s = g_array_index (under, guint32, i);
		const gdouble before = self->h[s];
		const gdouble has = SPAN (self, s)->area * cell;
		gdouble       dh = volume * g_array_index (weights, gdouble, i) / sum;

		if (dh == 0.0)
			continue;
		/* a film is left, and is asked for elsewhere */
		dh = MAX (dh, -0.9 * before);
		self->h[s] = before + dh;
		self->pushed[s] += dh * has;
		done += dh * has;
		if (self->cargo != NULL)
			bring_cargo (self, s, before, TRUE);
		/* It is as fast as it was.  A body that is carried along takes its room with
		 * it, away here and back there many times a second, and would stop the flood if
		 * what comes back stood still. */
		self->mx[s] *= self->h[s] / before;
		self->mz[s] *= self->h[s] / before;
	}
	return done;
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
	gdouble           sunk = 0.0;
	guint             i;

	spans_under (self, point, radius, under);
	if (under->len == 0)
		return 0.0;
	for (i = 0; i < under->len; i++)
	{
		guint32 s = g_array_index (under, guint32, i);

		area += SPAN (self, s)->area * cell;
		have += self->h[s] * SPAN (self, s)->area * cell;
		sunk += self->pushed[s];
	}
	/* the room that bodies take in it is no liquid that could be had */
	if (volume < 0.0)
		volume = MIN (MAX (volume, -MIN (have - MAX (sunk, 0.0), lrg_liquid_flow_get_volume (self))), 0.0);
	if (volume == 0.0)
		return 0.0;
	for (i = 0; i < under->len; i++)
	{
		guint32 s = g_array_index (under, guint32, i);
		gdouble before = self->h[s];
		gdouble dh = volume > 0.0 ? volume / area : (have > 0.0 ? before * volume / have : 0.0);

		self->h[s] = MAX (before + dh, 0.0);
		if (self->cargo != NULL)
			bring_cargo (self, s, before, FALSE);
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
		gdouble r = MAX ((gdouble) radius, 0.5 * self->dx);
		guint   i;

		for (i = 0; i < 6 && fabs (want) > 1e-12; i++, r *= 2.0)
		{
			gdouble done = change_body (self, point, r, want);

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
	g_free (self->pocket);
	g_free (self->pocket_round);
	g_free (self->mark);
	g_free (self->looked);
	g_free (self->over);
	g_free (self->brim_of);
	g_free (self->near);
	g_free (self->crown);
	g_free (self->unknown);
	g_free (self->pocket_had);
	g_array_unref (self->gates);
	g_array_unref (self->brims);
	g_array_unref (self->pockets);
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
	self->pockets = g_array_new (FALSE, TRUE, sizeof (LiquidPocket));
	self->gates = g_array_new (FALSE, FALSE, sizeof (Gate));
	self->brims = g_array_new (FALSE, FALSE, sizeof (Brim));
	self->spans = g_array_new (FALSE, FALSE, sizeof (Span));
	self->links = g_array_new (FALSE, FALSE, sizeof (Link));
	self->link_of = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->free_links = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->gravity = 9.81;
	self->manning = 0.012;
	self->changes = 1;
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
	for (i = 0; i < self->spans->len; i++)
		wait_for_sea (self, i);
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

void
_lrg_liquid_flow_set_pockets (LrgLiquidFlow      *self,
                              LiquidPocketFunc    func,
                              LiquidPressedFunc   pressed,
                              gpointer            data,
                              const LiquidPocket *pockets,
                              guint               n)
{
	gboolean same = n == self->pockets->len;
	guint    i;

	for (i = 0; i < n && same; i++)
		/* half a millimetre of water */
		same = fabs (g_array_index (self->pockets, LiquidPocket, i).excess - pockets[i].excess) < 5.0;
	/* a pressure that changed moves liquid that was still */
	if (!same)
		disturb (self);
	else if (self->still)
		return;
	self->pocket_func = func;
	self->pocket_pressed = pressed;
	self->pocket_data = data;
	g_array_set_size (self->pockets, 0);
	g_array_append_vals (self->pockets, pockets, n);
}

static void
column_of (LrgLiquidFlow *self,
           guint32        s,
           gdouble        h,
           LiquidColumn  *out)
{
	const Span *sp = SPAN (self, s);

	out->point[0] = (gfloat) (self->origin[0] + (sp->x + 0.5) * self->dx);
	out->point[1] = (gfloat) (sp->floor + MIN (h, (gdouble) sp->room));
	out->point[2] = (gfloat) (self->origin[2] + (sp->z + 0.5) * self->dx);
	out->floor = sp->floor;
	out->area = sp->area * self->dx * self->dx;
	out->volume = h * out->area;
	out->sunk = self->pushed[s];
	out->full = h >= sp->room;
	out->room = sp->room;
	out->mark = &self->mark[s];
}

void
_lrg_liquid_flow_visit_floors (LrgLiquidFlow   *self,
                               LiquidVisitFunc  func,
                               gpointer         data)
{
	const guint columns = (guint) (self->n[0] * self->n[2]);
	guint       c;
	guint32     i;

	for (c = 0; c < columns; c++)
		for (i = self->column[c]; i < LAST_SPAN (self, c); i++)
		{
			LiquidColumn column;

			column_of (self, i, SPAN (self, i)->room, &column);
			(void) func (&column, data);
		}
}

void
_lrg_liquid_flow_visit (LrgLiquidFlow   *self,
                        LiquidVisitFunc  func,
                        gpointer         data)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < self->wet->len; i++)
	{
		const guint32 s = g_array_index (self->wet, guint32, i);
		LiquidColumn  c;
		gdouble       change;

		if (self->h[s] <= 0.0)
			continue;
		column_of (self, s, self->h[s], &c);
		change = func (&c, data);
		if (change == 0.0)
			continue;
		change = MAX (change, -c.volume);
		if (self->cargo != NULL)
		{
			/* what dries leaves mud and salt behind, and dew brings none: only
			 * the warmth of the water itself comes and goes */
			gdouble      *heat = &self->cargo[(gsize) s * N_CARGO + CARGO_HEAT];
			const gdouble with = change > 0.0 ? change / c.area * (_lrg_liquid_heat_of (self->liquid, self->liquid->temperature) - CELSIUS)
			                                  : *heat * change / c.volume;

			*heat += with;
			if (change < 0.0)
				self->cargo_left[CARGO_HEAT] -= with * c.area;
		}
		self->h[s] = MAX (self->h[s] + change / c.area, 0.0);
		if (self->h[s] <= 0.0)
			self->mx[s] = self->mz[s] = 0.0;
		if (change > 0.0)
			self->added += change;
		else
			self->left -= change;
		most = MAX (most, fabs (change / c.area));
	}
	/* what dries in the sun has not begun to flow */
	self->surface_dirty |= most > 0.0;
	if (most > 1e-4)
		disturb (self);
}

void
_lrg_liquid_flow_clear_marks (LrgLiquidFlow *self)
{
	if (self->mark != NULL)
		memset (self->mark, 0, self->room * sizeof *self->mark);
}

gdouble
_lrg_liquid_flow_exchange (LrgLiquidFlow *self,
                           const gfloat  *point,
                           gdouble        radius,
                           gdouble        volume,
                           const gfloat  *velocity)
{
	gdouble done;

	if (!(fabs (volume) <= MOST) || volume == 0.0 || !liquid_is_finite3 (point))
		return 0.0;
	done = change_volume (self, point, radius, volume, velocity);
	if (done > 0.0)
		self->added += done;
	else
		self->left -= done;
	if (done != 0.0)
		disturb (self);
	return done;
}

gboolean
_lrg_liquid_flow_get_head (LrgLiquidFlow *self,
                           const gfloat  *point,
                           gdouble       *out_surface,
                           gdouble       *out_head,
                           gdouble       *out_area)
{
	const gint  s = liquid_is_finite3 (point) ? span_near (self, point) : -1;
	const Span *sp;

	if (s < 0 || self->h[s] <= DRY)
		return FALSE;
	sp = SPAN (self, s);
	if (point[1] < sp->floor - 0.75 * self->dx)
		return FALSE;
	*out_surface = sp->floor + MIN (self->h[s], (gdouble) sp->room);
	*out_head = head_of (self, (guint32) s);
	*out_area = sp->area * self->dx * self->dx;
	return TRUE;
}

gboolean
_lrg_liquid_flow_is_full (LrgLiquidFlow *self,
                          const gfloat  *point,
                          gfloat        *out_head)
{
	const gint s = liquid_is_finite3 (point) ? span_near (self, point) : -1;
	guint      pocket;
	gdouble    head;

	if (s < 0 || self->h[s] < SPAN (self, s)->room - THIN)
		return FALSE;
	head = head_of (self, (guint32) s);
	pocket = self->pockets->len > 0 && self->pocket_round[s] == self->round ? self->pocket[s] : 0;
	if (pocket != 0 && pocket <= self->pockets->len)
	{
		const LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, pocket - 1u);

		head += (p->excess + (p->now > 0.0 ? p->now - p->pressure : 0.0)) / (self->liquid->density * self->gravity);
	}
	*out_head = (gfloat) MAX (head, (gdouble) SPAN (self, s)->floor + SPAN (self, s)->room);
	return TRUE;
}

gboolean
_lrg_liquid_flow_is_solid (LrgLiquidFlow *self,
                           const gfloat  *point)
{
	gint       cell[3];
	guint      n[3];
	guint      k;
	LrgAirCell c;

	if (!liquid_is_finite3 (point))
		return FALSE;
	lrg_air_snapshot_get_n_cells (self->snapshot, self->level, n);
	for (k = 0; k < 3; k++)
	{
		cell[k] = liquid_cell (floor ((point[k] - self->origin[k]) / self->dx) + self->lo[k], -1, (gint) n[k]);
		if (cell[k] < 0 || cell[k] >= (gint) n[k])
			return FALSE;
	}
	lrg_air_snapshot_get_cell (self->snapshot, self->level, cell[0], cell[1], cell[2], &c);
	return c.volume < 0.5f;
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
			if (self->cargo != NULL)
				self->cargo[(gsize) i * N_CARGO + CARGO_HEAT] += self->rain * dt * ((self->warm && self->around[1] > 0.0 ? self->around[0] : self->liquid->temperature) - CELSIUS);
			self->added += self->rain * dt * s->area * self->dx * self->dx;
			activate (self, i);
		}
	}
	if (self->owed != 0.0)
	{
		gdouble done = change_body (self, self->owed_at, self->dx * 4.0, self->owed);

		self->displaced += done;
		self->owed -= done;
	}
}

/* Before an advance: who is under which. */
static void
meet_pockets (LrgLiquidFlow *self)
{
	guint i;

	for (i = 0; i < self->wet->len; i++)
		find_pocket (self, g_array_index (self->wet, guint32, i));
	self->pocket_had = g_renew (gdouble, self->pocket_had, self->pockets->len);
	count_pockets (self, self->pocket_had);
	for (i = 0; i < self->pockets->len; i++)
	{
		LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, i);

		p->now = p->pressure;
		p->gained = p->give = 0.0;
		p->left = p->volume;
	}
}

/* After it: what became of them. */
static void
leave_pockets (LrgLiquidFlow *self)
{
	g_autofree gdouble *has = g_new (gdouble, self->pockets->len);
	gdouble             slope;
	guint               i;

	count_pockets (self, has);
	for (i = 0; i < self->pockets->len; i++)
	{
		LiquidPocket *p = &g_array_index (self->pockets, LiquidPocket, i);

		p->gained = has[i] - self->pocket_had[i];
		p->left = air_at (p, p->now, &slope);
		if (p->now <= TORN)
			p->left = MAX (p->vacancy - p->gained, p->left);
		/* who takes from much air does not feel the water */
		p->give = p->left < 0.05 * has[i] ? gives (self, i) : 0.0;
	}
	if (self->pocket_pressed != NULL)
		self->pocket_pressed ((const LiquidPocket *) (gpointer) self->pockets->data, self->pockets->len, self->pocket_data);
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
	if (self->pockets->len > 0)
		meet_pockets (self);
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
	if (self->pockets->len > 0)
		leave_pockets (self);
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
	GArray *body;          /* gfloat: triangles that close it */
	guint   loose;         /* the indices from here on are sheets that fall */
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

/* Whether a span has a surface that can be seen. */
static inline gboolean
has_surface (LrgLiquidFlow *self,
             guint32        i)
{
	return self->h[i] >= 2e-4 && self->h[i] < SPAN (self, i)->room - THIN;
}

/* Who goes on with the surface of a span at each of its sides, or -1: the same for
 * both.  Not what is behind a wall or a lintel, nor under a ceiling, nor below an
 * edge that the liquid falls over. */
static void
near_pass (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	LrgLiquidFlow *self = data;
	guint          j;

	for (j = first; j < last; j++)
	{
		const guint32 i = g_array_index (self->wet, guint32, j);
		const Span   *s = SPAN (self, i);
		const gdouble eta = s->floor + self->h[i];
		gint32       *near = &self->near[i * 4];
		guint32       e;

		near[0] = near[1] = near[2] = near[3] = -1;
		if (!has_surface (self, i))
			continue;
		for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const guint32 t = l->a == i ? l->b : l->a;
			const guint   side = l->dir * 2u + (l->a == i ? 1u : 0u);
			const gdouble other = SPAN (self, t)->floor + self->h[t];

			if (self->h[t] < 2e-4)
			{
				/* the edge of a puddle */
				if (near[side] < 0 && !l->narrow && fabsf (SPAN (self, t)->floor - s->floor) < 0.05f)
					near[side] = (gint32) t;
				continue;
			}
			if (!has_surface (self, t) || MIN (eta, other) < l->sill - 0.02 || MAX (eta, other) > l->top + 0.02)
				continue;
			near[side] = (gint32) t;
		}
	}
}

/* The surface at a corner of a span: the middle of the spans that meet there and reach
 * each other round it.  All of them find the same, so it has no cracks. */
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
	/* the four around it, by whether they are on its +x and +z side */
	gint32  around[4] = { -1, -1, -1, -1 };
	gdouble e[4];
	gdouble mean = 0.0;
	gdouble white = 0.0;
	gdouble floor = -G_MAXDOUBLE;
	guint   n = 0;
	guint   n_wet = 0;
	guint   turn;
	guint   k;

	around[(cx ? 0 : 1) + (cz ? 0 : 2)] = (gint32) i;
	for (turn = 0; turn < 3; turn++)
		for (k = 0; k < 4; k++)
		{
			const gint32 *near;

			if (around[k] < 0 || !has_surface (self, (guint32) around[k]))
				continue;
			near = &self->near[around[k] * 4];
			if (around[k ^ 1u] < 0)
				around[k ^ 1u] = near[k & 1u ? 0 : 1];
			if (around[k ^ 2u] < 0)
				around[k ^ 2u] = near[k & 2u ? 2 : 3];
		}
	for (k = 0; k < 4; k++)
	{
		if (around[k] < 0)
			continue;
		e[k] = SPAN (self, around[k])->floor + self->h[around[k]];
		mean += e[k];
		n++;
		if (self->h[around[k]] < 2e-4)
			continue;
		white += self->old_h[around[k]];
		n_wet++;
		floor = MAX (floor, (gdouble) SPAN (self, around[k])->floor);
	}
	mean /= n;
	for (k = 0; k < 4; k++)
		if (around[k] < 0)
			e[k] = around[k ^ 1u] >= 0 ? e[k ^ 1u] : around[k ^ 2u] >= 0 ? e[k ^ 2u] : mean;
	*foam = white / MAX (n_wet, 1u);
	*y = MAX (mean, floor + 0.0002);
	*sx = 0.5 * ((e[1] + e[3]) - (e[0] + e[2])) / self->dx;
	*sz = 0.5 * ((e[2] + e[3]) - (e[0] + e[1])) / self->dx;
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
			p[k * 3 + 1] = self->crown[i * 4 + k] = (gfloat) y;
			p[k * 3 + 2] = (gfloat) (self->origin[2] + (s->z + (gint) (k >> 1)) * self->dx);
			t[k * 2] = (gfloat) sx;
			t[k * 2 + 1] = (gfloat) sz;
			f[k] = (gfloat) foam;
		}
		for (k = 0; k < 6; k++)
			n[k] = j * 4u + order[k];
	}
}

/* Two triangles, counter-clockwise from outside. */
static void
body_quad (GArray       *out,
           const gfloat *a,
           const gfloat *b,
           const gfloat *c,
           const gfloat *d)
{
	g_array_append_vals (out, a, 3);
	g_array_append_vals (out, b, 3);
	g_array_append_vals (out, c, 3);
	g_array_append_vals (out, a, 3);
	g_array_append_vals (out, c, 3);
	g_array_append_vals (out, d, 3);
}

/* The heights of the liquid in a span at its four corners. */
static inline void
crown (LrgLiquidFlow *self,
       guint32        i,
       gfloat        *out)
{
	if (has_surface (self, i))
		memcpy (out, &self->crown[i * 4], 4 * sizeof *out);
	else
		out[0] = out[1] = out[2] = out[3] = SPAN (self, i)->floor + MIN ((gfloat) self->h[i], SPAN (self, i)->room);
}

/* What closes the surface round all that is wet: sides where no liquid is beside it, and
 * ceilings.  With @closed the surface and the ground too. */
static void
build_body (LrgLiquidFlow *self,
            gboolean       closed,
            GArray        *out)
{
	/* corners of the sides at -x, +x, -z, +z, so that they face outward */
	static const guint8 edge[4][2] = { { 0, 2 }, { 3, 1 }, { 1, 0 }, { 2, 3 } };
	guint               j;

	for (j = 0; j < self->wet->len; j++)
	{
		const guint32  i = g_array_index (self->wet, guint32, j);
		const Span    *s = SPAN (self, i);
		const gint32  *near = &self->near[i * 4];
		const gboolean open = has_surface (self, i);
		gfloat         top[4];
		gfloat         p[4][3];
		gfloat         q[4][3];
		guint8         sides = 0;
		guint          side;
		guint          k;

		if (self->h[i] < 2e-4)
			continue;
		for (side = 0; side < 4; side++)
			if (!open || near[side] < 0 || self->h[near[side]] < 2e-4 || fabsf (SPAN (self, near[side])->floor - s->floor) > 1e-4f)
				sides |= (guint8) (1u << side);
		if (sides == 0 && !closed)
			continue;
		crown (self, i, top);
		for (k = 0; k < 4; k++)
		{
			p[k][0] = q[k][0] = (gfloat) (self->origin[0] + (s->x + (gint) (k & 1u)) * self->dx);
			p[k][2] = q[k][2] = (gfloat) (self->origin[2] + (s->z + (gint) (k >> 1)) * self->dx);
			p[k][1] = top[k];
			q[k][1] = s->floor;
		}
		if (closed || !open)
			body_quad (out, p[0], p[2], p[3], p[1]);
		if (closed)
			body_quad (out, q[0], q[1], q[3], q[2]);
		for (side = 0; side < 4; side++)
		{
			const guint a = edge[side][0];
			const guint b = edge[side][1];
			/* of the neighbour, the corners at the same two places */
			const guint other_a = a ^ (side < 2 ? 1u : 2u);
			const guint other_b = b ^ (side < 2 ? 1u : 2u);
			gfloat      from[2] = { s->floor, s->floor };
			guint       turn;

			/* what is beside it, from below */
			for (turn = 0; turn < 8 && (sides & 1u << side) != 0; turn++)
			{
				gfloat  low[2] = { top[a], top[b] };
				gfloat  high[2] = { top[a], top[b] };
				gfloat  lowest = G_MAXFLOAT;
				gint32  next = -1;
				guint32 e;

				for (e = self->first_link[i]; e < LAST_LINK (self, i); e++)
				{
					const Link   *l = LINK (self, LINK_OF (self, e));
					const guint32 t = l->a == i ? l->b : l->a;
					const Span   *o = SPAN (self, t);

					if (l->dir * 2u + (l->a == i ? 1u : 0u) != side || self->h[t] < 2e-4 || o->floor >= lowest
					    || o->floor + MIN ((gfloat) self->h[t], o->room) <= MIN (from[0], from[1]) + 1e-4f)
						continue;
					lowest = o->floor;
					next = (gint32) t;
				}
				if (next >= 0)
				{
					gfloat beside[4];

					crown (self, (guint32) next, beside);
					low[0] = CLAMP (lowest, from[0], MAX (top[a], from[0]));
					low[1] = CLAMP (lowest, from[1], MAX (top[b], from[1]));
					high[0] = beside[other_a];
					high[1] = beside[other_b];
				}
				if (low[0] > from[0] + 1e-5f || low[1] > from[1] + 1e-5f)
				{
					gfloat v[4][3];

					memcpy (v[0], p[a], sizeof v[0]);
					memcpy (v[1], p[b], sizeof v[1]);
					memcpy (v[2], p[b], sizeof v[2]);
					memcpy (v[3], p[a], sizeof v[3]);
					v[0][1] = from[0];
					v[1][1] = from[1];
					v[2][1] = low[1];
					v[3][1] = low[0];
					body_quad (out, v[0], v[1], v[2], v[3]);
				}
				from[0] = MAX (from[0], high[0]);
				from[1] = MAX (from[1], high[1]);
				if (next < 0 || (from[0] >= top[a] - 1e-5f && from[1] >= top[b] - 1e-5f))
					break;
			}
		}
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
	if (self->near_room < self->room)
	{
		g_free (self->near);
		self->near = g_new (gint32, (gsize) self->room * 4);
		g_free (self->crown);
		self->crown = g_new (gfloat, (gsize) self->room * 4);
		self->near_room = self->room;
	}
	run_pass (self, self->wet->len, near_pass);
	{
		guint n = 0;

		self->skin = skin;
		self->seen = g_new (guint32, MAX (self->wet->len, 1u));
		for (j = 0; j < self->wet->len; j++)
		{
			const guint32 i = g_array_index (self->wet, guint32, j);

			if (has_surface (self, i))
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
	if (skin->body != NULL)
		build_body (self, closed, skin->body);
	skin->loose = skin->indices->len;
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

		/* what is less breaks into drops that nobody sees as a sheet */
		if (f->rate < 3e-4f * f->width)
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
	skin.body = g_array_new (FALSE, FALSE, sizeof (gfloat));
	build_skin (self, &skin, FALSE);
	lrg_water_surface_set_body (surface, (const gfloat *) (gpointer) skin.body->data, skin.body->len);
	g_array_unref (skin.body);
	_lrg_water_surface_set_loose (surface, skin.loose);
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
	Skin         skin;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), NULL);
	skin.positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	skin.slopes = g_array_new (FALSE, FALSE, sizeof (gfloat));
	skin.foam = g_array_new (FALSE, FALSE, sizeof (gfloat));
	skin.indices = g_array_new (FALSE, FALSE, sizeof (guint32));
	skin.body = g_array_new (FALSE, FALSE, sizeof (gfloat));
	build_skin (self, &skin, TRUE);
	if (skin.body->len > 0)
	{
		g_autofree guint32 *indices = g_new (guint32, skin.body->len / 3);
		guint               i;

		for (i = 0; i < skin.body->len / 3; i++)
			indices[i] = i;
		mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) skin.body->data, skin.body->len, indices, skin.body->len / 3, NULL);
	}
	g_array_unref (skin.positions);
	g_array_unref (skin.slopes);
	g_array_unref (skin.foam);
	g_array_unref (skin.indices);
	g_array_unref (skin.body);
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
	g_autoptr(LrgLiquidMatter) checked = NULL;
	guint                      k;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), G_MAXUINT);
	g_return_val_if_fail (matter != NULL, G_MAXUINT);
	checked = _lrg_liquid_matter_copy_checked (matter);
	for (k = 0; k < self->n_matters; k++)
		if (memcmp (self->matters[k], checked, sizeof *checked) == 0)
			return k;
	if (self->n_matters >= MATTERS)
		return G_MAXUINT;
	start_cargo (self);
	self->matters[self->n_matters] = g_steal_pointer (&checked);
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
	gdouble room;

	g_return_val_if_fail (LRG_IS_LIQUID_FLOW (self), 0.0);
	g_return_val_if_fail (point != NULL, 0.0);
	room = (gdouble) self->liquid->density * self->liquid->heat_capacity;
	self->warm = TRUE;
	start_cargo (self);
	return give_cargo (self, point, radius, CARGO_HEAT, joules / room) * room;
}

/* FALSE for what would not float on it. */
static gboolean
set_film (LrgLiquidFlow   *self,
          const LrgLiquid *film)
{
	if (film == NULL || lrg_liquid_mixes_with (film, self->liquid) || !(film->density < self->liquid->density))
		return FALSE;
	g_clear_pointer (&self->film, lrg_liquid_free);
	self->film = _lrg_liquid_copy_checked (film);
	self->film_pull = 10.19 * self->gravity * (1.0 - self->film->density / self->liquid->density) /
	                  sqrt (MAX (self->liquid->viscosity, 1e-7f) / self->liquid->density);
	return TRUE;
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
	if (self->film == NULL && !set_film (self, film))
		return 0.0;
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
	gdouble cell;
	gdouble room;
	gdouble sum[N_CARGO] = { 0.0 };
	guint   i;
	gint    q;

	g_return_if_fail (LRG_IS_LIQUID_FLOW (self));
	cell = self->dx * self->dx;
	room = (gdouble) self->liquid->density * self->liquid->heat_capacity;
	for (i = 0; i < self->spans->len && self->cargo != NULL; i++)
		for (q = 0; q < N_CARGO; q++)
			sum[q] += self->cargo[(gsize) i * N_CARGO + q] * SPAN (self, i)->area * cell;
	if (out != NULL)
	{
		memset (out, 0, sizeof *out);
		out->volume[0] = lrg_liquid_flow_get_volume (self);
		/* a depth in which a body takes room is as warm all over, but the body's
		 * part of it is no liquid */
		if (out->volume[0] + self->displaced > 0.0)
			sum[CARGO_HEAT] *= MAX (out->volume[0], 0.0) / (out->volume[0] + self->displaced);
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

gboolean
_lrg_liquid_flow_get_pool (LrgLiquidFlow *self,
                           const gfloat  *point,
                           gdouble        least,
                           guint32       *mark,
                           gdouble       *area,
                           gdouble       *volume)
{
	const gint          first = span_near (self, point);
	g_autofree guint8  *seen = NULL;
	g_autoptr(GArray)   queue = NULL;
	guint               i;

	*area = *volume = 0.0;
	if (first < 0 || self->h[first] < least)
		return FALSE;
	seen = g_new0 (guint8, self->spans->len);
	queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	*mark = (guint32) first;
	g_array_append_val (queue, *mark);
	seen[first] = 1;
	for (i = 0; i < queue->len; i++)
	{
		const guint32 s = g_array_index (queue, guint32, i);
		guint32       e;

		*mark = MIN (*mark, s);
		*area += SPAN (self, s)->area;
		*volume += SPAN (self, s)->area * self->h[s];
		for (e = self->first_link[s]; e < LAST_LINK (self, s); e++)
		{
			const Link   *l = LINK (self, LINK_OF (self, e));
			const guint32 t = l->a == s ? l->b : l->a;

			/* a step down with water over it is wet too, a waterfall is drops */
			if (seen[t] || self->h[t] < least || fabs (SPAN (self, t)->floor + self->h[t] - SPAN (self, s)->floor - self->h[s]) > 0.5)
				continue;
			seen[t] = 1;
			g_array_append_val (queue, t);
		}
	}
	return *area > 0.0 && *volume > 0.0;
}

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

#define SAVE_MAGIC   (0x4646514cu)     /* "LQFF" */
#define SAVE_VERSION (1u)

/* After it come what it carries: @n_matters SaveMatter and, with @film, a
 * SaveFilm.  Then the floors: a Column and, with @carries, floats: what floats
 * of each matter, what lies of each, the heat, and with @film how thick it is
 * and its age. */
typedef struct
{
	guint32 magic;
	guint32 version;
	guint32 n;           /* floors that follow */
	gfloat  cell;
	gdouble origin[3];
	guint8  n_matters;
	guint8  film;
	guint8  carries;
	guint8  warm;
	guint32 none;
} SaveHead;

/* A preset by its name, as a later version may know it better; what is none has
 * no name and is what its numbers say. */
typedef struct
{
	gchar           name[16];
	LrgLiquidMatter matter;
} SaveMatter;

typedef struct
{
	gchar     name[16];
	LrgLiquid liquid;
} SaveFilm;

typedef struct
{
	guint16 x;
	guint16 z;
	gfloat  floor;
	gfloat  area;        /* of it, in cells */
	gfloat  h;           /* as it would be without the bodies in it; 0 where something lies on
	                      * a dry floor */
	gfloat  mx;
	gfloat  mz;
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

/* The kinds of @self for a file: matters into @matters, the film into @film. */
static void
name_kinds (LrgLiquidFlow *self,
            SaveMatter    *matters,
            SaveFilm      *film)
{
	const gchar * const *name;
	guint                k;

	for (k = 0; k < self->n_matters; k++)
	{
		memset (&matters[k], 0, sizeof matters[k]);
		matters[k].matter = *self->matters[k];
		for (name = lrg_liquid_matter_list_presets (); *name != NULL; name++)
		{
			g_autoptr(LrgLiquidMatter) known = lrg_liquid_matter_new_preset (*name);

			if (memcmp (known, self->matters[k], sizeof *known) == 0)
				g_strlcpy (matters[k].name, *name, sizeof matters[k].name);
		}
	}
	memset (film, 0, sizeof *film);
	if (self->film == NULL)
		return;
	film->liquid = *self->film;
	for (name = lrg_liquid_list_presets (); *name != NULL; name++)
	{
		g_autoptr(LrgLiquid) known = lrg_liquid_new_preset (*name);

		if (memcmp (known, self->film, sizeof *known) == 0)
			g_strlcpy (film->name, *name, sizeof film->name);
	}
}

#define SPECK (1e-6)     /* kg/m2, and mm of a film: less on a dry floor is not worth a row */

/* Writes a floor, unless there is nothing on it.  @h: without bodies */
static gboolean
save_floor (LrgLiquidFlow *self,
            guint32        s,
            gdouble        h,
            GByteArray    *all)
{
	const gdouble *c = self->cargo != NULL ? &self->cargo[(gsize) s * N_CARGO] : NULL;
	const Span    *sp = SPAN (self, s);
	Column         row;
	gfloat         lot[N_CARGO];
	guint          n = 0;
	guint          k;
	gboolean       any;

	if (!(h > DRY))
		h = 0.0;
	any = h > 0.0;
	for (k = 0; c != NULL && k < self->n_matters; k++)
		any |= c[CARGO_MATTER + k] > SPECK || c[CARGO_BED + k] > SPECK;
	any |= c != NULL && self->film != NULL && c[CARGO_FILM] > 0.001 * SPECK;
	if (!any)
		return FALSE;
	row.x = (guint16) sp->x;
	row.z = (guint16) sp->z;
	row.floor = sp->floor;
	row.area = sp->area;
	row.h = (gfloat) h;
	row.mx = h > 0.0 ? (gfloat) (self->mx[s] * h / self->h[s]) : 0.0f;
	row.mz = h > 0.0 ? (gfloat) (self->mz[s] * h / self->h[s]) : 0.0f;
	g_byte_array_append (all, (const guint8 *) &row, sizeof row);
	if (c == NULL)
		return TRUE;
	for (k = 0; k < self->n_matters; k++)
		lot[n++] = (gfloat) c[CARGO_MATTER + k];
	for (k = 0; k < self->n_matters; k++)
		lot[n++] = (gfloat) c[CARGO_BED + k];
	lot[n++] = h > 0.0 ? (gfloat) (c[CARGO_HEAT] * h / self->h[s]) : 0.0f;
	if (self->film != NULL)
	{
		lot[n++] = (gfloat) c[CARGO_FILM];
		/* times count from when it was saved */
		lot[n++] = (gfloat) (c[CARGO_AGE] - c[CARGO_FILM] * self->clock);
	}
	g_byte_array_append (all, (const guint8 *) lot, n * sizeof *lot);
	return TRUE;
}

gchar *
_lrg_liquid_flow_to_text (LrgLiquidFlow *self)
{
	g_autoptr(GByteArray) all = g_byte_array_new ();
	g_autofree gdouble   *h = g_memdup2 (self->h, sizeof (gdouble) * MAX (self->room, 1u));
	SaveHead              head;
	SaveMatter            matters[MATTERS];
	SaveFilm              film;
	guint32               s;
	guint                 i;

	memset (&head, 0, sizeof head);
	head.magic = SAVE_MAGIC;
	head.version = SAVE_VERSION;
	head.cell = (gfloat) self->dx;
	memcpy (head.origin, self->origin, sizeof head.origin);
	head.n_matters = (guint8) self->n_matters;
	head.film = self->film != NULL;
	head.carries = self->cargo != NULL;
	head.warm = self->warm != FALSE;
	g_byte_array_append (all, (const guint8 *) &head, sizeof head);
	name_kinds (self, matters, &film);
	g_byte_array_append (all, (const guint8 *) matters, self->n_matters * sizeof *matters);
	if (head.film)
		g_byte_array_append (all, (const guint8 *) &film, sizeof film);
	/* bodies displace it again when the game goes on */
	if (h != NULL)
		(void) count_bodies (self, h, -1.0);
	for (i = 0; i < self->wet->len; i++)
	{
		s = g_array_index (self->wet, guint32, i);
		head.n += save_floor (self, s, h[s], all) ? 1 : 0;
	}
	/* mud stays where the liquid has gone */
	for (s = 0; self->cargo != NULL && s < self->spans->len; s++)
		if (!self->active[s])
			head.n += save_floor (self, s, 0.0, all) ? 1 : 0;
	memcpy (all->data, &head, sizeof head);
	return g_base64_encode (all->data, all->len);
}

/* A floor as it was saved, with what is on a square metre of it. */
typedef struct
{
	Column  floor;
	gdouble lot[N_CARGO];
} SavedFloor;

/* Reads a row; FALSE for one that cannot be.  @map: the numbers of the matters
 * here, or NULL */
static gboolean
read_floor (const SaveHead *head,
            const guint8   *data,
            const guint    *map,
            SavedFloor     *out)
{
	gfloat   lot[N_CARGO];
	guint    n = 0;
	guint    k;
	gdouble *c = out->lot;

	memset (out, 0, sizeof *out);
	memcpy (&out->floor, data, sizeof out->floor);
	/* no level is as deep as that, and no cell has so much on it */
	if (!isfinite (out->floor.floor) || !isfinite (out->floor.mx) || !isfinite (out->floor.mz) ||
	    !(out->floor.h >= 0.0f && out->floor.h < 1e5f) || !(out->floor.area >= 0.0f && out->floor.area <= 2.0f) ||
	    (gdouble) out->floor.h * head->cell * head->cell > MOST)
		return FALSE;
	if (!head->carries)
		return TRUE;
	n = 2u * head->n_matters + 1u + (head->film ? 2u : 0u);
	memcpy (lot, data + sizeof out->floor, n * sizeof *lot);
	for (k = 0; k < n; k++)
		if (!(fabsf (lot[k]) < 1e9f))
			return FALSE;
	/* a little below nothing is what rounding leaves */
	for (k = 0; k < head->n_matters; k++)
	{
		if (map == NULL || map[k] >= MATTERS)
			continue;
		c[CARGO_MATTER + map[k]] += MAX (lot[k], 0.0f);
		c[CARGO_BED + map[k]] += MAX (lot[head->n_matters + k], 0.0f);
	}
	n = 2u * head->n_matters;
	c[CARGO_HEAT] = CLAMP ((gdouble) lot[n], -1e5 * out->floor.h, 1e5 * out->floor.h);
	if (head->film && lot[n + 1] > 0.0f)
	{
		c[CARGO_FILM] = lot[n + 1];
		c[CARGO_AGE] = MIN (lot[n + 2], 0.0f);
	}
	return TRUE;
}

/* How deep what is read from a file may stand on a floor.  Where the box is open above
 * a flood can rise over it, but not to any height. */
static gdouble
depth_for (LrgLiquidFlow *self,
           guint32        s)
{
	return MIN ((gdouble) SPAN (self, s)->room, 2.0 * self->n[1] * self->dx);
}

/* The floor that was there is another now: puts @volume (m3) with the lot of a
 * floor of @area m2 on what is near @point and has room.  Returns how much of
 * it had. */
static gdouble
settle_near (LrgLiquidFlow *self,
             const gfloat  *point,
             gdouble        radius,
             gdouble        volume,
             const gdouble *lot,
             gdouble        area)
{
	g_autoptr(GArray) under = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gdouble     cell = self->dx * self->dx;
	const gdouble     heat = volume > 0.0 ? lot[CARGO_HEAT] * area / volume : 0.0;
	gdouble           rest = volume;
	gboolean          laid = FALSE;
	guint             round;
	guint             i;
	gint              q;

	for (round = 0; round < 4 && (rest > 0.0 || !laid); round++, radius *= 2.0)
	{
		gdouble floors = 0.0;
		gdouble room = 0.0;
		gdouble part;

		spans_under (self, point, radius, under);
		for (i = 0; i < under->len; i++)
		{
			const guint32 s = g_array_index (under, guint32, i);

			floors += SPAN (self, s)->area * cell;
			room += MAX (depth_for (self, s) - self->h[s], 0.0) * SPAN (self, s)->area * cell;
		}
		if (!(floors > 0.0))
			continue;
		part = MIN (rest, room);
		for (i = 0; i < under->len; i++)
		{
			const guint32 s = g_array_index (under, guint32, i);
			gdouble      *c = self->cargo != NULL ? &self->cargo[(gsize) s * N_CARGO] : NULL;
			const gdouble dh = part > 0.0 ? part * MAX (depth_for (self, s) - self->h[s], 0.0) / room : 0.0;

			self->h[s] += dh;
			if (dh > 0.0)
				activate (self, s);
			if (c == NULL)
				continue;
			c[CARGO_HEAT] += dh * heat;
			for (q = 0; q < N_CARGO && !laid; q++)
				if (q != CARGO_HEAT)
					c[q] += lot[q] * area / floors;
		}
		laid = TRUE;
		rest -= part;
	}
	return volume - rest;
}

/* Everything that is there goes. */
static void
empty (LrgLiquidFlow *self)
{
	const gdouble cell = self->dx * self->dx;
	guint32       s;

	/* what bodies displace is in the depths and was never brought */
	self->left += lrg_liquid_flow_get_volume (self);
	for (s = 0; s < self->spans->len; s++)
	{
		self->h[s] = self->mx[s] = self->mz[s] = 0.0;
		if (self->cargo == NULL)
			continue;
		lose_cargo (self, &self->cargo[(gsize) s * N_CARGO], SPAN (self, s)->area * cell);
		memset (&self->cargo[(gsize) s * N_CARGO], 0, sizeof (gdouble) * N_CARGO);
	}
	g_clear_pointer (&self->film, lrg_liquid_free);
}

/* What was saved is known by its name, or by its numbers; @map gets the numbers its
 * matters have here. */
static void
know_kinds (LrgLiquidFlow    *self,
            const SaveHead   *head,
            const SaveMatter *matters,
            const SaveFilm   *film,
            guint            *map)
{
	guint k;

	for (k = 0; k < head->n_matters; k++)
	{
		g_autoptr(LrgLiquidMatter) known = lrg_liquid_matter_new_preset (matters[k].name);

		map[k] = lrg_liquid_flow_add_matter (self, known != NULL ? known : &matters[k].matter);
		if (map[k] == G_MAXUINT)
			g_warning ("LrgLiquidFlow: there is no room for the saved matter '%s'", matters[k].name);
	}
	if (head->film)
	{
		g_autoptr(LrgLiquid) known = film->name[0] != '\0' ? lrg_liquid_new_preset (film->name) : NULL;

		(void) set_film (self, known != NULL ? known : &film->liquid);
	}
}

gboolean
_lrg_liquid_flow_from_text (LrgLiquidFlow *self,
                            const gchar   *text)
{
	const gdouble       cell = self->dx * self->dx;
	const gdouble       fresh = _lrg_liquid_heat_of (self->liquid, self->liquid->temperature) - CELSIUS;
	gsize               size = 0;
	g_autofree guchar  *data = text != NULL && *text != '\0' ? g_base64_decode (text, &size) : NULL;
	g_autofree gdouble *had = NULL;
	SaveHead            head;
	SaveMatter          matters[MATTERS];
	SaveFilm            film;
	SavedFloor          was;
	guint               map[MATTERS];
	gdouble             shift[2];
	gdouble             rest;
	gboolean            same;
	gsize               at = sizeof head;
	gsize               row;
	guint               i;
	gint                q;

	if (data == NULL || size < sizeof head)
		return FALSE;
	memcpy (&head, data, sizeof head);
	if (head.magic != SAVE_MAGIC || head.version != SAVE_VERSION || head.n_matters > MATTERS || head.film > 1 ||
	    (!head.carries && (head.n_matters > 0 || head.film)) || !(head.cell > 1e-4f && head.cell < 1e4f) ||
	    !isfinite (head.origin[0]) || !isfinite (head.origin[1]) || !isfinite (head.origin[2]) ||
	    size - at < head.n_matters * sizeof *matters + (head.film ? sizeof film : 0))
		return FALSE;
	memcpy (matters, data + at, head.n_matters * sizeof *matters);
	at += head.n_matters * sizeof *matters;
	for (i = 0; i < head.n_matters; i++)
		matters[i].name[sizeof matters[i].name - 1] = '\0';
	memset (&film, 0, sizeof film);
	if (head.film)
	{
		memcpy (&film, data + at, sizeof film);
		at += sizeof film;
		film.name[sizeof film.name - 1] = '\0';
		if ((guint) film.liquid.family > LRG_LIQUID_FAMILY_ROCK)
			return FALSE;
	}
	row = sizeof (Column) + (head.carries ? sizeof (gfloat) * (2u * head.n_matters + 1u + (head.film ? 2u : 0u)) : 0);
	if ((size - at) / row != head.n || (size - at) % row != 0)
		return FALSE;
	/* all or nothing: what is there goes only for a text that is whole */
	for (i = 0; i < head.n; i++)
		if (!read_floor (&head, data + at + i * row, NULL, &was))
			return FALSE;

	empty (self);
	if (head.carries)
		start_cargo (self);
	self->warm |= head.warm != 0;
	know_kinds (self, &head, matters, &film, map);
	/* the box may have been moved or cut differently since */
	shift[0] = (head.origin[0] - self->origin[0]) / self->dx;
	shift[1] = (head.origin[2] - self->origin[2]) / self->dx;
	same = fabs (head.cell - self->dx) < 1e-5 * self->dx && fabs (shift[0] - floor (shift[0] + 0.5)) < 0.01 &&
	       fabs (shift[1] - floor (shift[1] + 0.5)) < 0.01;
	for (i = 0; i < head.n; i++)
	{
		const gdouble scale = head.cell / self->dx;
		const Column *c = &was.floor;
		gdouble       x;
		gdouble       z;
		gint          s = -1;

		(void) read_floor (&head, data + at + i * row, map, &was);
		if (!head.carries)
			was.lot[CARGO_HEAT] = c->h * fresh;
		if (self->film == NULL)
			was.lot[CARGO_FILM] = was.lot[CARGO_AGE] = 0.0;
		was.lot[CARGO_AGE] += was.lot[CARGO_FILM] * self->clock;
		/* the middle of the column, in cells of now */
		x = shift[0] + (c->x + 0.5) * scale;
		z = shift[1] + (c->z + 0.5) * scale;
		if (same && x >= 0.0 && z >= 0.0 && x < self->n[0] && z < self->n[2])
			s = span_at (self, (gint) x, (gint) z, c->floor + 0.01);
		if (s >= 0 && fabsf (SPAN (self, s)->floor - c->floor) < 0.05f && self->h[s] + c->h <= depth_for (self, s) * 1.01)
		{
			self->added += c->h * SPAN (self, s)->area * cell;
			self->h[s] += c->h;
			self->mx[s] = CLAMP (c->mx, -FASTEST * c->h, FASTEST * c->h);
			self->mz[s] = CLAMP (c->mz, -FASTEST * c->h, FASTEST * c->h);
			if (c->h > 0.0f)
				activate (self, (guint32) s);
			for (q = 0; self->cargo != NULL && q < N_CARGO; q++)
				self->cargo[(gsize) s * N_CARGO + q] += was.lot[q];
		}
		else
		{
			/* the floor is another: as near to it as there is one */
			const gdouble area = (gdouble) c->area * head.cell * head.cell;
			gfloat        p[3];

			p[0] = (gfloat) (self->origin[0] + x * self->dx);
			p[1] = c->floor + 0.05f;
			p[2] = (gfloat) (self->origin[2] + z * self->dx);
			self->added += settle_near (self, p, 0.5 * head.cell, c->h * area, was.lot, area);
		}
	}
	/* and the bodies that are in it now; they will ask for that room back */
	had = g_memdup2 (self->h, sizeof (gdouble) * MAX (self->room, 1u));
	rest = count_bodies (self, self->h, 1.0);
	for (i = 0; self->cargo != NULL && i < self->wet->len; i++)
	{
		/* which are as warm as what they are in */
		const guint32 s = g_array_index (self->wet, guint32, i);

		if (had[s] > DRY)
			self->cargo[(gsize) s * N_CARGO + CARGO_HEAT] *= self->h[s] / had[s];
	}
	(void) change_volume (self, self->owed_at, self->dx * 4.0, rest, NULL);
	disturb (self);
	return TRUE;
}
