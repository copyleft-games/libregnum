/* lrg-air-wind.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWind.
 *
 * The mean flow is of the mass-consistent kind (Sherman 1978) with wakes put
 * in first (Rockle 1990, as in QUIC-URB): a logarithmic profile over the
 * ground, dead or turning air before and behind each building by formulas
 * from wind tunnels, and then the smallest change that makes the flow keep its
 * volume and go through nothing solid.  Without buildings that is potential
 * flow, over hills say.  It is worked out for headings 22.5 degrees apart and
 * a speed of 1 m/s, and scales with the wind.
 *
 * Gusts are a box of turbulence with von Karman's spectrum that drifts by with
 * the wind (Taylor's hypothesis): one of 256 m for the long waves and one of
 * 32 m for the short ones.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-poisson-private.h"
#include "lrg-air-save-private.h"
#include "lrg-air-wind-private.h"

#define SECTORS      16
#define MOST_CELLS   120000u     /* of the place, before the space round it */
#define MOST_AROUND  24          /* cells */
#define MOST_FACADES 32768u
#define SLOPE        0.7f        /* steeper than this is a building, not a hill */
#define REFILL       1.15f       /* the correction blows the far end of dead air away again */
#define TURB_N       64
#define TURB_CUT     16.0        /* m, between long and short waves */

static const gdouble turb_cell[2] = { 4.0, 0.5 };

typedef struct
{
	gint   lo[2];                /* columns, x and z */
	gint   hi[2];
	gfloat base;                 /* m */
	gfloat height;               /* above it */
} Building;

/* What the wind goes round.  It never changes. */
typedef struct
{
	gfloat    origin[3];
	gfloat    h;
	gint      n[3];
	gsize     total;
	gfloat   *g[3];              /* open share of the faces to the next cell */
	guint8   *solid;
	gfloat   *ground;            /* m, a column */
	guint16  *building;          /* number + 1, a column */
	GArray   *buildings;
} Place;

/* The flow of a wind of 1 m/s at 10 m. */
typedef struct
{
	Place  *place;
	gfloat  roughness;           /* it was worked out for */
	gfloat *v;                   /* 3 a cell */
} Field;

typedef struct
{
	gfloat *v[2];                /* 3 a point: mean square 1 along each axis for all waves */
	gfloat  roughness;           /* what it was made for */
	guint   seed;
} Turbulence;

struct _AirWindState
{
	Field      *field[2];
	gfloat      share[2];
	Turbulence *turbulence;
	gdouble     drift[2][3];     /* of the boxes, in cells */
	gfloat      speed;
	gfloat      way[2];          /* x, z */
	gfloat      roughness;
	gfloat      gusts;           /* sigma of u against the friction-scaled mean */
	gfloat      ground;          /* m, beyond the place */
};

typedef struct
{
	gfloat   at[3];
	gfloat   normal[3];
	gfloat   way[2];
	Place   *place;
	gfloat   height;             /* of the building, above the ground */
	gfloat   base;
	gfloat   ratio;
	gfloat   shelter;
} Facade;

/* Where the other thread puts what it made.  Both hold on to it: a level that
 * ends does not wait for work that nobody needs any more. */
typedef struct
{
	GMutex      lock;                 /* of what follows */
	GCond       done;
	gboolean    busy;
	Place      *place;
	Field      *field;
	guint       sector;
	Turbulence *turb;
} Desk;

struct _LrgAirWind
{
	GObject         parent_instance;

	gfloat          speed;
	gfloat          heading;          /* degrees from x to z, where it goes */
	gfloat          roughness;
	gfloat          turbulence;       /* 1: as over land */
	gfloat          density;
	guint           seed;
	gdouble         time;
	gdouble         drift[3];         /* m */

	Turbulence     *turb;             /* NULL until somebody asks */
	Place          *place;
	Field          *fields[SECTORS];
	LrgAirSnapshot *next;             /* a place not yet looked at */

	GThreadPool    *pool;
	Desk           *desk;

	GHashTable     *facades;          /* of Facade, by place and normal */
};

G_DEFINE_FINAL_TYPE (LrgAirWind, lrg_air_wind, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SPEED,
	PROP_HEADING,
	PROP_ROUGHNESS,
	PROP_TURBULENCE,
	PROP_DENSITY,
	PROP_SEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

typedef struct
{
	Desk           *desk;
	LrgAirSnapshot *snap;             /* make a place of it, or */
	Place          *place;            /* a flow for it; without either, gusts */
	guint           sector;
	gfloat          roughness;
	guint           seed;
} Work;

static void
place_clear (gpointer data)
{
	Place *p = data;
	guint  k;

	for (k = 0; k < 3; k++)
		g_free (p->g[k]);
	g_free (p->solid);
	g_free (p->ground);
	g_free (p->building);
	g_array_unref (p->buildings);
}

static void
place_unref (Place *place)
{
	g_atomic_rc_box_release_full (place, place_clear);
}

static void
field_clear (gpointer data)
{
	Field *f = data;

	place_unref (f->place);
	g_free (f->v);
}

static void
field_unref (Field *field)
{
	g_atomic_rc_box_release_full (field, field_clear);
}

static void
turbulence_clear (gpointer data)
{
	Turbulence *t = data;

	g_free (t->v[0]);
	g_free (t->v[1]);
}

static void
turbulence_unref (Turbulence *turbulence)
{
	g_atomic_rc_box_release_full (turbulence, turbulence_clear);
}

static void
desk_clear (gpointer data)
{
	Desk *desk = data;

	g_clear_pointer (&desk->place, place_unref);
	g_clear_pointer (&desk->field, field_unref);
	g_clear_pointer (&desk->turb, turbulence_unref);
	g_mutex_clear (&desk->lock);
	g_cond_clear (&desk->done);
}

static void
desk_unref (Desk *desk)
{
	g_atomic_rc_box_release_full (desk, desk_clear);
}

/* The mean wind at a height over open land, 1 at 10 m. */
static gfloat
profile (gfloat z,
         gfloat roughness)
{
	return z <= 0.0f ? 0.0f : logf ((z + roughness) / roughness) / logf ((10.0f + roughness) / roughness);
}

/* ==========================================================================
 * The place
 * ========================================================================== */

static gsize
cell_of (const Place *p,
         gint         x,
         gint         y,
         gint         z)
{
	return (gsize) x + (gsize) p->n[0] * ((gsize) y + (gsize) p->n[1] * (gsize) z);
}

static gsize
column_of (const Place *p,
           gint         x,
           gint         z)
{
	return (gsize) x + (gsize) p->n[0] * (gsize) z;
}

/* The heights of the ground and what stands on it: the ground is the highest
 * surface below everything that is nowhere steeper than SLOPE. */
static void
find_buildings (Place *p)
{
	const gint         nx = p->n[0];
	const gint         nz = p->n[2];
	const gfloat       straight = SLOPE * p->h;
	const gfloat       across = SLOPE * p->h * (gfloat) G_SQRT2;
	g_autofree gfloat *top = g_new0 (gfloat, (gsize) nx * (gsize) nz);
	g_autoptr(GArray)  queue = g_array_new (FALSE, FALSE, sizeof (gint));
	gint               x;
	gint               y;
	gint               z;
	guint              turn;

	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			for (y = p->n[1]; y > 0; y--)
				if (p->solid[cell_of (p, x, y - 1, z)])
					break;
			top[column_of (p, x, z)] = p->origin[1] + p->h * (gfloat) y;
		}
	memcpy (p->ground, top, (gsize) nx * (gsize) nz * sizeof *top);
	for (turn = 0; turn < 2; turn++)
	{
		gint   s = turn == 0 ? 1 : -1;
		gint   i;
		gint   j;
		guint  k;

		for (j = 0; j < nz; j++)
			for (i = 0; i < nx; i++)
			{
				const gint way[4][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 }, { 1, -1 } };
				gfloat    *here;

				x = turn == 0 ? i : nx - 1 - i;
				z = turn == 0 ? j : nz - 1 - j;
				here = &p->ground[column_of (p, x, z)];
				for (k = 0; k < 4; k++)
				{
					gint nxt[2] = { x + s * way[k][0], z + s * way[k][1] };

					if (nxt[0] >= 0 && nxt[0] < nx && nxt[1] >= 0 && nxt[1] < nz)
						*here = MIN (*here, p->ground[column_of (p, nxt[0], nxt[1])] + (k < 2 ? straight : across));
				}
			}
	}
	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			Building b;
			guint    head;
			gfloat   high = -G_MAXFLOAT;

			if (p->building[column_of (p, x, z)] != 0
			    || top[column_of (p, x, z)] - p->ground[column_of (p, x, z)] < MAX (1.0f, 0.9f * p->h)
			    || p->buildings->len >= G_MAXUINT16 - 1u)
				continue;
			b.lo[0] = b.hi[0] = x;
			b.lo[1] = b.hi[1] = z;
			b.base = G_MAXFLOAT;
			g_array_set_size (queue, 0);
			g_array_append_val (queue, x);
			g_array_append_val (queue, z);
			p->building[column_of (p, x, z)] = (guint16) (p->buildings->len + 1u);
			for (head = 0; head < queue->len; head += 2)
			{
				const gint way[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
				gint       cx = g_array_index (queue, gint, head);
				gint       cz = g_array_index (queue, gint, head + 1u);
				guint      k;

				b.lo[0] = MIN (b.lo[0], cx);
				b.lo[1] = MIN (b.lo[1], cz);
				b.hi[0] = MAX (b.hi[0], cx);
				b.hi[1] = MAX (b.hi[1], cz);
				b.base = MIN (b.base, p->ground[column_of (p, cx, cz)]);
				high = MAX (high, top[column_of (p, cx, cz)]);
				for (k = 0; k < 4; k++)
				{
					gint  qx = cx + way[k][0];
					gint  qz = cz + way[k][1];
					gsize c;

					if (qx < 0 || qx >= nx || qz < 0 || qz >= nz)
						continue;
					c = column_of (p, qx, qz);
					/* it stands on the ground beside it */
					b.base = MIN (b.base, p->ground[c]);
					/* the middle of a wide flat house lies near the slope */
					if (p->building[c] != 0 || (top[c] - p->ground[c] < 0.5f * p->h && top[c] < high - 0.5f * p->h))
						continue;
					if (top[c] - p->ground[c] < 1e-3f && fabsf (top[c] - top[column_of (p, cx, cz)]) > 0.5f * p->h)
						continue;
					p->building[c] = (guint16) (p->buildings->len + 1u);
					g_array_append_val (queue, qx);
					g_array_append_val (queue, qz);
				}
			}
			b.height = high - b.base;
			g_array_append_val (p->buildings, b);
		}
}

static Place *
place_new (LrgAirSnapshot *snap)
{
	Place             *p = g_atomic_rc_box_new0 (Place);
	const gfloat       fine = lrg_air_snapshot_get_cell_size (snap, 2);
	g_autofree guint8 *outside = g_new0 (guint8, 65536);
	g_autofree guint8 *open = NULL;
	guint              n[3];
	gint               inner[3];
	gint               around[3];
	gint               s = 1;
	gfloat             origin[3];
	gfloat             highest;
	gint               c[3];
	guint              i;
	guint              k;

	lrg_air_snapshot_get_n_cells (snap, 2, n);
	lrg_air_snapshot_get_origin (snap, origin);
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);

		if (room->id < 65536u)
			outside[room->id] = room->outside;
	}
	while ((gsize) ((n[0] + (guint) s - 1u) / (guint) s) * ((n[1] + (guint) s - 1u) / (guint) s)
	       * ((n[2] + (guint) s - 1u) / (guint) s) > MOST_CELLS)
		s++;
	p->h = fine * (gfloat) s;
	highest = 0.0f;
	for (k = 0; k < 3; k++)
		inner[k] = (gint) ((n[k] + (guint) s - 1u) / (guint) s);
	/* room for the wind to go round what fills the grid */
	highest = p->h * (gfloat) inner[1];
	around[0] = around[2] = CLAMP ((gint) ceilf (1.5f * highest / p->h), 4, MOST_AROUND);
	around[1] = CLAMP (inner[1], 4, MOST_AROUND);
	for (k = 0; k < 3; k++)
	{
		p->n[k] = inner[k] + (k == 1 ? around[k] : 2 * around[k]);
		p->origin[k] = origin[k] - (k == 1 ? 0.0f : p->h * (gfloat) around[k]);
	}
	p->total = (gsize) p->n[0] * (gsize) p->n[1] * (gsize) p->n[2];
	for (k = 0; k < 3; k++)
		p->g[k] = g_new0 (gfloat, p->total);
	p->solid = g_new0 (guint8, p->total);
	p->ground = g_new0 (gfloat, (gsize) p->n[0] * (gsize) p->n[2]);
	p->building = g_new0 (guint16, (gsize) p->n[0] * (gsize) p->n[2]);
	p->buildings = g_array_new (FALSE, FALSE, sizeof (Building));

	/* the fine cells: bit 0 open to the wind, bits 1 to 3 the faces, half
	 * open or more */
	open = g_malloc0 ((gsize) n[0] * n[1] * n[2]);
	for (c[2] = 0; c[2] < (gint) n[2]; c[2]++)
		for (c[1] = 0; c[1] < (gint) n[1]; c[1]++)
			for (c[0] = 0; c[0] < (gint) n[0]; c[0]++)
			{
				LrgAirCell cell;
				guint8     bits = 0;

				(void) lrg_air_snapshot_get_cell (snap, 2, c[0], c[1], c[2], &cell);
				if (cell.volume > 0.3f && cell.room < 65536u && outside[cell.room])
					bits = 1;
				for (k = 0; k < 3; k++)
					if (cell.face[k] > 0.5f)
						bits |= (guint8) (2u << k);
				open[(gsize) c[0] + (gsize) n[0] * ((gsize) c[1] + (gsize) n[1] * (gsize) c[2])] = bits;
			}
#define FINE(x, y, z) open[(gsize) (x) + (gsize) n[0] * ((gsize) (y) + (gsize) n[1] * (gsize) (z))]
	for (c[2] = 0; c[2] < p->n[2]; c[2]++)
		for (c[1] = 0; c[1] < p->n[1]; c[1]++)
			for (c[0] = 0; c[0] < p->n[0]; c[0]++)
			{
				/* beyond the grid its edge goes on */
				gint  at[3];
				gint  f[3];
				gint  sum = 0;
				gint  all = 0;

				for (k = 0; k < 3; k++)
					at[k] = CLAMP (c[k] - (k == 1 ? 0 : around[k]), 0, inner[k] - 1);
				if (c[1] >= inner[1])
					continue;
				for (f[2] = at[2] * s; f[2] < MIN ((at[2] + 1) * s, (gint) n[2]); f[2]++)
					for (f[1] = at[1] * s; f[1] < MIN ((at[1] + 1) * s, (gint) n[1]); f[1]++)
						for (f[0] = at[0] * s; f[0] < MIN ((at[0] + 1) * s, (gint) n[0]); f[0]++)
						{
							sum += FINE (f[0], f[1], f[2]) & 1;
							all++;
						}
				p->solid[cell_of (p, c[0], c[1], c[2])] = 2 * sum < all;
			}
	/* a face is as open as the ways through it from middle to middle */
	for (c[2] = 0; c[2] < p->n[2]; c[2]++)
		for (c[1] = 0; c[1] < p->n[1]; c[1]++)
			for (c[0] = 0; c[0] < p->n[0]; c[0]++)
				for (k = 0; k < 3; k++)
				{
					gint     d[3] = { c[0], c[1], c[2] };
					gint     from[3];
					gboolean beyond = FALSE;
					gint     ways = 0;
					gint     all = 0;
					gint     u;
					gint     v;
					guint    j;

					if (++d[k] >= p->n[k] || p->solid[cell_of (p, c[0], c[1], c[2])] || p->solid[cell_of (p, d[0], d[1], d[2])])
						continue;
					for (j = 0; j < 3; j++)
					{
						gint low = c[j] - (j == 1 ? 0 : around[j]);
						gint high = d[j] - (j == 1 ? 0 : around[j]);

						beyond = beyond || low < 0 || high >= inner[j];
						from[j] = low * s;
					}
					if (beyond)
					{
						p->g[k][cell_of (p, c[0], c[1], c[2])] = 1.0f;
						continue;
					}
					for (u = 0; u < s; u++)
						for (v = 0; v < s; v++)
						{
							gint     q[3];
							gint     step;
							gboolean way = TRUE;

							q[(k + 1u) % 3u] = from[(k + 1u) % 3u] + u;
							q[(k + 2u) % 3u] = from[(k + 2u) % 3u] + v;
							for (step = s / 2; step < s / 2 + s && way; step++)
							{
								q[k] = from[k] + step;
								way = q[0] < (gint) n[0] && q[1] < (gint) n[1] && q[2] < (gint) n[2]
								      && (FINE (q[0], q[1], q[2]) >> (1u + k) & 1);
							}
							ways += way;
							all++;
						}
					p->g[k][cell_of (p, c[0], c[1], c[2])] = (gfloat) ways / (gfloat) all;
				}
#undef FINE
	find_buildings (p);
	return p;
}

/* ==========================================================================
 * The flow
 * ========================================================================== */

/* Which building a line of the wind meets from cell @c on, going @way (x, z):
 * its number + 1, or 0; @out_far are the metres to it. */
static guint
meet (const Place  *p,
      const gint   *c,
      const gfloat *way,
      gfloat        most,
      gfloat       *out_far)
{
	gfloat step = p->h;
	gfloat far;

	for (far = step; far <= most; far += step)
	{
		gint x = (gint) floorf ((gfloat) c[0] + 0.5f + way[0] * far / p->h);
		gint z = (gint) floorf ((gfloat) c[2] + 0.5f + way[1] * far / p->h);

		if (x < 0 || x >= p->n[0] || z < 0 || z >= p->n[2])
			return 0;
		if (p->solid[cell_of (p, x, c[1], z)])
		{
			*out_far = far - 0.5f * step;
			return p->building[column_of (p, x, z)];
		}
	}
	return 0;
}

/* Length along the wind and width across it of a building, and where its
 * middle lies across. */
static void
turn_building (const Place    *p,
               const Building *b,
               const gfloat   *way,
               gfloat         *out_length,
               gfloat         *out_width,
               gfloat         *out_middle)
{
	gfloat size[2] = { p->h * (gfloat) (b->hi[0] - b->lo[0] + 1), p->h * (gfloat) (b->hi[1] - b->lo[1] + 1) };
	gfloat mid[2] = { 0.5f * (gfloat) (b->lo[0] + b->hi[0] + 1), 0.5f * (gfloat) (b->lo[1] + b->hi[1] + 1) };

	*out_length = fabsf (way[0]) * size[0] + fabsf (way[1]) * size[1];
	*out_width = fabsf (way[1]) * size[0] + fabsf (way[0]) * size[1];
	*out_middle = p->h * (mid[0] * -way[1] + mid[1] * way[0]);
}

/* How long the dead air behind a building is: Fackrell 1984. */
static gfloat
cavity (gfloat length,
        gfloat width,
        gfloat height)
{
	return 1.8f * width / (powf (CLAMP (length / height, 0.3f, 3.0f), 0.3f) * (1.0f + 0.24f * width / height));
}

/* What buildings leave of the wind in cell @c: a factor for the profile at its
 * height in @out_share and what is added in units of the profile at the height
 * of the building, @out_back. */
static void
wake (const Place  *p,
      const gint   *c,
      const gfloat *way,
      gfloat        roughness,
      gfloat       *out_share,
      gfloat       *out_back)
{
	const gfloat y = p->h * (((gfloat) c[0] + 0.5f) * -way[1] + ((gfloat) c[2] + 0.5f) * way[0]);
	const gfloat z = p->origin[1] + p->h * ((gfloat) c[1] + 0.5f);
	const gfloat back[2] = { -way[0], -way[1] };
	gfloat       far;
	guint        number;

	*out_share = 1.0f;
	*out_back = 0.0f;
	/* behind one */
	number = meet (p, c, back, 60.0f * p->h, &far);
	if (number != 0)
	{
		const Building *b = &g_array_index (p->buildings, Building, number - 1u);
		gfloat          length;
		gfloat          width;
		gfloat          middle;
		gfloat          up = (z - b->base) / b->height;
		gfloat          side;
		gfloat          reach;

		turn_building (p, b, way, &length, &width, &middle);
		side = 2.0f * (y - middle) / width;
		if (up < 1.0f && fabsf (side) < 1.0f)
		{
			reach = cavity (length, width, b->height) * sqrtf ((1.0f - up * up) * (1.0f - side * side));
			if (far < REFILL * reach)
			{
				*out_share = 0.0f;
				*out_back = -(1.0f - far / (REFILL * reach)) * (1.0f - far / (REFILL * reach)) * profile (b->height, roughness);
				return;
			}
			if (far < 3.0f * reach)
				*out_share = 1.0f - powf (reach / far, 1.5f);
		}
	}
	/* before one */
	number = meet (p, c, way, 30.0f * p->h, &far);
	if (number != 0)
	{
		const Building *b = &g_array_index (p->buildings, Building, number - 1u);
		gfloat          length;
		gfloat          width;
		gfloat          middle;
		gfloat          up = (z - b->base) / (0.6f * b->height);
		gfloat          side;

		turn_building (p, b, way, &length, &width, &middle);
		side = 2.0f * (y - middle) / width;
		if (up < 1.0f && fabsf (side) < 1.0f
		    && far < 1.5f * width / (1.0f + 0.8f * width / b->height) * sqrtf ((1.0f - up * up) * (1.0f - side * side)))
			*out_share = 0.0f;
	}
}

static Field *
field_new (Place  *p,
           guint   sector,
           gfloat  roughness)
{
	Field               *field = g_atomic_rc_box_new0 (Field);
	g_autoptr(AirPoisson) poisson = _lrg_air_poisson_new (p->n, NULL);
	const gdouble        angle = 2.0 * G_PI * sector / SECTORS;
	const gfloat         way[2] = { (gfloat) cos (angle), (gfloat) sin (angle) };
	g_autofree gfloat   *u = g_new0 (gfloat, 2u * p->total);      /* first along x, then z */
	g_autofree gfloat   *b = g_new0 (gfloat, p->total);
	g_autofree gfloat   *x = g_new0 (gfloat, p->total);
	const gsize          stride[3] = { 1u, (gsize) p->n[0], (gsize) p->n[0] * (gsize) p->n[1] };
	const guint          sides = LRG_AIR_SIDE_ALL & ~(guint) LRG_AIR_SIDE_Y_MIN;
	gint                 c[3];
	gsize                i = 0;
	guint                k;

	field->place = g_atomic_rc_box_acquire (p);
	field->roughness = roughness;
	field->v = g_new0 (gfloat, 3u * p->total);
	for (c[2] = 0; c[2] < p->n[2]; c[2]++)
		for (c[1] = 0; c[1] < p->n[1]; c[1]++)
			for (c[0] = 0; c[0] < p->n[0]; c[0]++, i++)
			{
				gfloat share;
				gfloat back;
				gfloat speed;

				if (p->solid[i])
					continue;
				speed = profile (p->origin[1] + p->h * ((gfloat) c[1] + 0.5f) - p->ground[column_of (p, c[0], c[2])], roughness);
				wake (p, c, way, roughness, &share, &back);
				speed = speed * share + back;
				u[i] = speed * way[0];
				u[p->total + i] = speed * way[1];
			}
	/* through the face ahead of cell i along k, before the correction */
#define FIRST(i, k, last) \
	((k) == 1 ? 0.0f : (last) ? u[((k) == 0 ? 0 : p->total) + (i)] \
	                          : 0.5f * (u[((k) == 0 ? 0 : p->total) + (i)] + u[((k) == 0 ? 0 : p->total) + (i) + stride[k]]))
	for (i = 0, c[2] = 0; c[2] < p->n[2]; c[2]++)
		for (c[1] = 0; c[1] < p->n[1]; c[1]++)
			for (c[0] = 0; c[0] < p->n[0]; c[0]++, i++)
			{
				if (p->solid[i])
					continue;
				for (k = 0; k < 3; k++)
				{
					gboolean last = c[k] + 1 == p->n[k];

					b[i] += (last ? 1.0f : p->g[k][i]) * FIRST (i, k, last);
					if (c[k] > 0)
						b[i] -= p->g[k][i - stride[k]] * FIRST (i - stride[k], k, FALSE);
					else
						b[i] -= FIRST (i, k, TRUE);
				}
			}
	_lrg_air_poisson_set_faces (poisson, (const gfloat *const *) p->g, sides, p->solid);
	(void) _lrg_air_poisson_solve (poisson, b, x, 1e-4, 60, NULL);
	for (i = 0, c[2] = 0; c[2] < p->n[2]; c[2]++)
		for (c[1] = 0; c[1] < p->n[1]; c[1]++)
			for (c[0] = 0; c[0] < p->n[0]; c[0]++, i++)
			{
				if (p->solid[i])
					continue;
				for (k = 0; k < 3; k++)
				{
					gboolean last = c[k] + 1 == p->n[k];
					gfloat   ahead = 0.0f;
					gfloat   behind = 0.0f;

					if (last)
						ahead = FIRST (i, k, TRUE) - x[i];
					else if (p->g[k][i] > 0.0f)
						ahead = FIRST (i, k, FALSE) + x[i + stride[k]] - x[i];
					if (c[k] == 0)
						behind = k == 1 ? 0.0f : FIRST (i, k, TRUE) + x[i];
					else if (p->g[k][i - stride[k]] > 0.0f)
						behind = FIRST (i - stride[k], k, FALSE) + x[i] - x[i - stride[k]];
					field->v[3u * i + k] = 0.5f * (ahead + behind);
				}
			}
#undef FIRST
	return field;
}

/* The flow in units of the wind at 10 m; FALSE outside of the place. */
static gboolean
field_at (const Field  *field,
          const gfloat *point,
          gfloat       *out)
{
	const Place *p = field->place;
	gint         c[3];
	gfloat       t[3];
	guint        k;
	guint        i;

	for (k = 0; k < 3; k++)
	{
		gfloat at = (point[k] - p->origin[k]) / p->h - 0.5f;

		if (at < -0.5f || at > (gfloat) p->n[k] - 0.5f)
			return FALSE;
		c[k] = (gint) floorf (at);
		t[k] = at - (gfloat) c[k];
	}
	out[0] = out[1] = out[2] = 0.0f;
	for (i = 0; i < 8; i++)
	{
		gint          at[3];
		gfloat        w = 1.0f;
		const gfloat *v;

		for (k = 0; k < 3; k++)
		{
			at[k] = CLAMP (c[k] + (gint) (i >> k & 1u), 0, p->n[k] - 1);
			w *= i >> k & 1u ? t[k] : 1.0f - t[k];
		}
		v = field->v + 3u * cell_of (p, at[0], at[1], at[2]);
		for (k = 0; k < 3; k++)
			out[k] += w * v[k];
	}
	return TRUE;
}

/* ==========================================================================
 * Gusts
 * ========================================================================== */

/* In place, 2^k numbers of real and imaginary part, @stride apart. */
static void
transform (gfloat *data,
           gint    n,
           gsize   stride)
{
	gfloat line[2 * TURB_N];
	gint   i;
	gint   j = 0;
	gint   size;

	for (i = 0; i < n; i++)
	{
		gint bit = n >> 1;

		line[2 * j] = data[2u * (gsize) i * stride];
		line[2 * j + 1] = data[2u * (gsize) i * stride + 1u];
		for (; bit > 0 && (j & bit); bit >>= 1)
			j ^= bit;
		j |= bit;
	}
	for (size = 2; size <= n; size *= 2)
	{
		gdouble angle = 2.0 * G_PI / size;

		for (j = 0; j < size / 2; j++)
		{
			gfloat wr = (gfloat) cos (angle * j);
			gfloat wi = (gfloat) sin (angle * j);

			for (i = j; i < n; i += size)
			{
				gfloat *a = line + 2 * i;
				gfloat *b = line + 2 * (i + size / 2);
				gfloat  r = b[0] * wr - b[1] * wi;
				gfloat  m = b[0] * wi + b[1] * wr;

				b[0] = a[0] - r;
				b[1] = a[1] - m;
				a[0] += r;
				a[1] += m;
			}
		}
	}
	for (i = 0; i < n; i++)
	{
		data[2u * (gsize) i * stride] = line[2 * i];
		data[2u * (gsize) i * stride + 1u] = line[2 * i + 1];
	}
}

static gdouble
normal_number (GRand *rand)
{
	return sqrt (-2.0 * log (1.0 - g_rand_double (rand))) * cos (2.0 * G_PI * g_rand_double (rand));
}

/* How long gusts are at 10 m: EN 1991-1-4, B.1. */
static gdouble
gust_length (gdouble roughness)
{
	return 300.0 * pow (10.0 / 200.0, 0.67 + 0.05 * log (roughness));
}

/* Boxes of turbulence of variance 1 along each axis, with waves as long as they
 * are over land of that roughness.  Takes some tens of milliseconds. */
static Turbulence *
turbulence_new (gfloat  roughness,
                guint32 seed)
{
	const gdouble     length = gust_length (roughness);
	Turbulence       *t = g_atomic_rc_box_new0 (Turbulence);
	g_autoptr(GRand)  rand = g_rand_new_with_seed (seed);
	const gsize       total = TURB_N * TURB_N * TURB_N;
	const gdouble     scale = 1.339 * length;
	guint             box;

	t->roughness = roughness;
	t->seed = seed;
	for (box = 0; box < 2; box++)
	{
		const gdouble h = turb_cell[box];
		const gdouble dk = 2.0 * G_PI / (TURB_N * h);
		gfloat       *wave[3];
		gint          m[3];
		gsize         i = 0;
		guint         k;

		for (k = 0; k < 3; k++)
			wave[k] = g_new0 (gfloat, 2u * total);
		for (m[2] = 0; m[2] < TURB_N; m[2]++)
			for (m[1] = 0; m[1] < TURB_N; m[1]++)
				for (m[0] = 0; m[0] < TURB_N; m[0]++, i++)
				{
					gdouble q[3];
					gdouble xi[6];
					gdouble k2 = 0.0;
					gdouble size;
					gdouble energy;
					gdouble lift = 1.0;
					guint   part;

					for (k = 0; k < 6; k++)
						xi[k] = normal_number (rand) * (0.5 * G_SQRT2);
					for (k = 0; k < 3; k++)
					{
						q[k] = dk * (m[k] <= TURB_N / 2 ? m[k] : m[k] - TURB_N);
						k2 += q[k] * q[k];
						/* what reading between the points will take away */
						if (m[k] != 0)
							lift *= pow (0.5 * q[k] * h / sin (0.5 * q[k] * h), 2.0);
					}
					size = sqrt (k2);
					if (k2 <= 0.0 || (box == 0 ? size >= 2.0 * G_PI / TURB_CUT
					                           : size < 2.0 * G_PI / TURB_CUT || size > 2.0 * G_PI / (4.0 * h)))
						continue;
					/* von Karman, for a variance of 1 */
					energy = 1.4528 * scale * pow (size * scale, 4.0) / pow (1.0 + k2 * scale * scale, 17.0 / 6.0);
					energy = lift * sqrt (2.0 * energy / (4.0 * G_PI * k2) * dk * dk * dk);
					for (part = 0; part < 2; part++)
					{
						gdouble along = (xi[part] * q[0] + xi[part + 2u] * q[1] + xi[part + 4u] * q[2]) / k2;

						for (k = 0; k < 3; k++)
							wave[k][2u * i + part] = (gfloat) (energy * (xi[part + 2u * k] - along * q[k]));
					}
				}
		t->v[box] = g_new (gfloat, 3u * total);
		for (k = 0; k < 3; k++)
		{
			gsize a;
			gsize b;

			for (a = 0; a < TURB_N; a++)
				for (b = 0; b < TURB_N; b++)
					transform (wave[k] + 2u * (TURB_N * (b + TURB_N * a)), TURB_N, 1);
			for (a = 0; a < TURB_N; a++)
				for (b = 0; b < TURB_N; b++)
					transform (wave[k] + 2u * (b + TURB_N * TURB_N * a), TURB_N, TURB_N);
			for (a = 0; a < TURB_N; a++)
				for (b = 0; b < TURB_N; b++)
					transform (wave[k] + 2u * (b + TURB_N * a), TURB_N, TURB_N * TURB_N);
			for (i = 0; i < total; i++)
				t->v[box][3u * i + k] = wave[k][2u * i];
			g_free (wave[k]);
		}
	}
	return t;
}

static gboolean
is_gusty (LrgAirWind *self)
{
	return self->speed > 0.0f && self->turbulence > 0.0f;
}

static void
turbulence_at (const AirWindState *self,
               const gfloat       *point,
               gfloat             *out)
{
	guint box;
	guint i;
	guint k;

	out[0] = out[1] = out[2] = 0.0f;
	if (self->turbulence == NULL || !isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
		return;
	for (box = 0; box < 2; box++)
	{
		const gfloat *v = self->turbulence->v[box];
		gint          c[3];
		gfloat        t[3];

		for (k = 0; k < 3; k++)
		{
			gdouble at = point[k] / turb_cell[box] - self->drift[box][k];
			gdouble low = floor (at);

			t[k] = (gfloat) (at - low);
			c[k] = (gint) (low - TURB_N * floor (low / TURB_N));
		}
		for (i = 0; i < 8; i++)
		{
			gfloat w = 1.0f;
			gsize  at;

			for (k = 0; k < 3; k++)
				w *= i >> k & 1u ? t[k] : 1.0f - t[k];
			at = (gsize) ((c[0] + (gint) (i & 1u)) % TURB_N)
			     + TURB_N * ((gsize) ((c[1] + (gint) (i >> 1 & 1u)) % TURB_N) + TURB_N * (gsize) ((c[2] + (gint) (i >> 2)) % TURB_N));
			for (k = 0; k < 3; k++)
				out[k] += w * v[3u * at + k];
		}
	}
}

/* ==========================================================================
 * The wind at one moment
 * ========================================================================== */

AirWindState *
_lrg_air_wind_state_new (LrgAirWind *self)
{
	AirWindState *state = g_new0 (AirWindState, 1);
	const gdouble angle = self->heading * G_PI / 180.0;
	gdouble       at = self->heading / (360.0 / SECTORS);
	guint         first;
	guint         i;

	/* a wind that is there from the beginning has its gusts at once, that takes
	 * a moment while a level loads; what changes later comes from the other
	 * thread, and until then the old ones go on */
	if (self->turb == NULL && is_gusty (self) && self->time < 1.0)
		self->turb = turbulence_new (self->roughness, self->seed);
	at -= SECTORS * floor (at / SECTORS);
	first = (guint) at % SECTORS;
	for (i = 0; i < 2; i++)
	{
		Field *field = self->fields[(first + i) % SECTORS];

		state->share[i] = (gfloat) (i == 0 ? 1.0 - (at - floor (at)) : at - floor (at));
		if (field != NULL)
			state->field[i] = g_atomic_rc_box_acquire (field);
		else
			state->share[i] = 0.0f;
	}
	state->turbulence = self->turb != NULL ? g_atomic_rc_box_acquire (self->turb) : NULL;
	state->speed = self->speed;
	state->way[0] = (gfloat) cos (angle);
	state->way[1] = (gfloat) sin (angle);
	state->roughness = self->roughness;
	/* sigma of u = U* / 0.4 for all heights (EN 1991-1-4, 4.4) */
	state->gusts = self->turbulence * self->speed / logf ((10.0f + self->roughness) / self->roughness);
	for (i = 0; i < 2; i++)
	{
		gdouble size = TURB_N * turb_cell[i];

		state->drift[i][0] = fmod (self->drift[0], size) / turb_cell[i];
		state->drift[i][1] = fmod (self->drift[1], size) / turb_cell[i];
		state->drift[i][2] = fmod (self->drift[2], size) / turb_cell[i];
	}
	if (self->place != NULL)
		state->ground = self->place->ground[0];
	return state;
}

void
_lrg_air_wind_state_free (AirWindState *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < 2; i++)
		if (self->field[i] != NULL)
			field_unref (self->field[i]);
	g_clear_pointer (&self->turbulence, turbulence_unref);
	g_free (self);
}

void
_lrg_air_wind_state_sample (const AirWindState *self,
                            const gfloat       *point,
                            gboolean            gusts,
                            gfloat             *out)
{
	const gfloat free_speed = profile (MAX (point[1] - self->ground, 0.0f), self->roughness);
	gfloat       sum = 0.0f;
	gfloat       gust[3];
	gfloat       part;
	gfloat       local;
	guint        i;
	guint        k;

	out[0] = out[1] = out[2] = 0.0f;
	if (self->speed <= 0.0f)
		return;
	for (i = 0; i < 2; i++)
	{
		gfloat v[3];

		if (self->share[i] <= 0.0f || !field_at (self->field[i], point, v))
			continue;
		sum += self->share[i];
		for (k = 0; k < 3; k++)
			out[k] += self->share[i] * v[k];
	}
	if (sum > 0.0f)
		for (k = 0; k < 3; k++)
			out[k] /= sum;
	else
	{
		out[0] = free_speed * self->way[0];
		out[2] = free_speed * self->way[1];
	}
	local = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	for (k = 0; k < 3; k++)
		out[k] *= self->speed;
	if (!gusts || self->gusts <= 0.0f)
		return;
	/* gusts are as strong as the wind is there, and do not end behind a wall */
	part = free_speed > 0.0f ? CLAMP (local / free_speed, 0.35f, 1.5f) : 0.0f;
	part *= self->gusts;
	turbulence_at (self, point, gust);
	/* across the wind 0.78, up and down 0.55 (Counihan 1975) */
	out[0] += part * (gust[0] * self->way[0] - 0.78f * gust[2] * self->way[1]);
	out[1] += part * 0.55f * gust[1] * MIN (1.0f, (point[1] - self->ground) * 0.5f);
	out[2] += part * (gust[0] * self->way[1] + 0.78f * gust[2] * self->way[0]);
}

void
lrg_air_wind_sample (LrgAirWind   *self,
                     const gfloat *point,
                     gfloat       *out)
{
	AirWindState *state;

	g_return_if_fail (LRG_IS_AIR_WIND (self) && point != NULL && out != NULL);
	state = _lrg_air_wind_state_new (self);
	_lrg_air_wind_state_sample (state, point, TRUE, out);
	_lrg_air_wind_state_free (state);
}

void
lrg_air_wind_sample_mean (LrgAirWind   *self,
                          const gfloat *point,
                          gfloat       *out)
{
	AirWindState *state;

	g_return_if_fail (LRG_IS_AIR_WIND (self) && point != NULL && out != NULL);
	state = _lrg_air_wind_state_new (self);
	_lrg_air_wind_state_sample (state, point, FALSE, out);
	_lrg_air_wind_state_free (state);
}

/* ==========================================================================
 * Facades
 * ========================================================================== */

gdouble
lrg_air_wind_get_pressure_coefficient (gdouble degrees,
                                       gdouble ratio)
{
	const gdouble a = degrees * G_PI / 180.0;
	const gdouble g = log (CLAMP (ratio, 0.125, 8.0));

	/* as EnergyPlus has it, Engineering Reference, Airflow Network; the third
	 * term changes its sign with g and is even in the angle only for it */
	return 0.6 * log (1.248 - 0.703 * sin (0.5 * a) - 1.175 * pow (sin (a), 2.0) + 0.131 * pow (sin (2.0 * a * g), 3.0)
	                  + 0.769 * cos (0.5 * a) + 0.07 * g * g * pow (sin (0.5 * a), 2.0) + 0.717 * pow (cos (0.5 * a), 2.0));
}

/* By @at and @normal, that follow each other. */
static guint
facade_hash (gconstpointer key)
{
	const Facade *f = key;
	guint32       bits[6];
	guint         hash = 0;
	guint         i;

	memcpy (bits, f->at, sizeof f->at);
	memcpy (bits + 3, f->normal, sizeof f->normal);
	for (i = 0; i < 6; i++)
		hash = (hash ^ bits[i]) * 0x9e3779b1u ^ hash >> 15;
	return hash;
}

static gboolean
facade_equal (gconstpointer a,
              gconstpointer b)
{
	const Facade *x = a;
	const Facade *y = b;

	return memcmp (x->at, y->at, sizeof x->at) == 0 && memcmp (x->normal, y->normal, sizeof x->normal) == 0;
}

static const Facade *
find_facade (LrgAirWind   *self,
             const gfloat *point,
             const gfloat *normal,
             const gfloat *way)
{
	const Place  *p = self->place;
	const Facade *old;
	Facade       *made;
	Facade        f;
	guint         i;
	guint         k;
	guint         number = 0;
	gint          c[3];

	memset (&f, 0, sizeof f);
	memcpy (f.at, point, sizeof f.at);
	memcpy (f.normal, normal, sizeof f.normal);
	old = g_hash_table_lookup (self->facades, &f);
	if (old != NULL && old->place == p && old->way[0] * way[0] + old->way[1] * way[1] > 0.9994f)
		return old;
	memcpy (f.way, way, sizeof f.way);
	f.place = (Place *) p;
	f.height = MAX (point[1] - (p != NULL ? p->ground[0] : 0.0f), 0.5f);
	f.base = p != NULL ? p->ground[0] : 0.0f;
	f.ratio = 1.0f;
	f.shelter = 1.0f;
	/* the building behind the wall */
	for (i = 0; p != NULL && i < 6 && number == 0; i++)
	{
		for (k = 0; k < 3; k++)
			c[k] = (gint) floorf ((point[k] - normal[k] * p->h * 0.5f * (gfloat) i - p->origin[k]) / p->h);
		if (c[0] >= 0 && c[0] < p->n[0] && c[2] >= 0 && c[2] < p->n[2])
			number = p->building[column_of (p, c[0], c[2])];
	}
	if (number != 0)
	{
		const Building *b = &g_array_index (p->buildings, Building, number - 1u);
		const gfloat    back[2] = { -way[0], -way[1] };
		gfloat          size[2] = { (gfloat) (b->hi[0] - b->lo[0] + 1), (gfloat) (b->hi[1] - b->lo[1] + 1) };
		gfloat          far;
		guint           other;

		f.height = b->height;
		f.base = b->base;
		f.ratio = fabsf (normal[0]) > fabsf (normal[2]) ? size[1] / size[0] : size[0] / size[1];
		/* upwind out of the building, and on to the next */
		c[1] = CLAMP ((gint) floorf ((b->base + 0.5f * b->height - p->origin[1]) / p->h), 0, p->n[1] - 1);
		for (i = 0; i < 400u; i++)
		{
			gint x = c[0] + (gint) floorf (0.5f + back[0] * (gfloat) i);
			gint z = c[2] + (gint) floorf (0.5f + back[1] * (gfloat) i);

			if (x < 0 || x >= p->n[0] || z < 0 || z >= p->n[2])
				break;
			if (x >= b->lo[0] && x <= b->hi[0] && z >= b->lo[1] && z <= b->hi[1])
				continue;
			if (p->solid[cell_of (p, x, c[1], z)] && p->building[column_of (p, x, z)] == number)
				continue;
			c[0] = x;
			c[2] = z;
			if (p->solid[cell_of (p, x, c[1], z)])
				other = p->building[column_of (p, x, z)], far = 0.5f * p->h;
			else
				other = meet (p, c, back, 200.0f, &far);
			if (other != 0 && other != number)
			{
				const Building *o = &g_array_index (p->buildings, Building, other - 1u);
				gfloat          length;
				gfloat          width;
				gfloat          middle;
				gfloat          reach;
				gfloat          up = 0.5f * b->height / o->height;

				turn_building (p, o, way, &length, &width, &middle);
				reach = up < 1.0f ? cavity (length, width, o->height) * sqrtf (1.0f - up * up) : 0.0f;
				f.shelter = far < 1.05f * reach ? 0.1f : MAX (0.1f, 1.0f - powf (reach / far, 1.5f));
			}
			break;
		}
	}
	/* those of doors that moved on stay behind */
	if (g_hash_table_size (self->facades) > MOST_FACADES)
		g_hash_table_remove_all (self->facades);
	made = g_memdup2 (&f, sizeof f);
	(void) g_hash_table_replace (self->facades, made, made);
	return made;
}

/* The gust is that before the middle of the wall. */
gdouble
_lrg_air_wind_state_pressure (LrgAirWind         *self,
                              const AirWindState *state,
                              const gfloat       *point,
                              const gfloat       *normal)
{
	const Facade *f;
	gfloat        gust[3];
	gfloat        mean;
	gfloat        flow[2];
	gfloat        speed;
	gfloat        level;
	gdouble       coefficient;

	if (self->speed <= 0.0f)
		return 0.0;
	f = find_facade (self, point, normal, state->way);
	mean = self->speed * profile (f->height, self->roughness) * f->shelter;
	gust[0] = gust[1] = gust[2] = 0.0f;
	if (state->gusts > 0.0f)
	{
		const gfloat at[3] = { point[0] + 2.0f * normal[0], point[1], point[2] + 2.0f * normal[2] };

		turbulence_at (state, at, gust);
	}
	mean += state->gusts * MAX (f->shelter, 0.35f) * gust[0];
	flow[0] = mean * state->way[0] - 0.78f * state->gusts * f->shelter * gust[2] * state->way[1];
	flow[1] = mean * state->way[1] + 0.78f * state->gusts * f->shelter * gust[2] * state->way[0];
	speed = sqrtf (flow[0] * flow[0] + flow[1] * flow[1]);
	if (speed <= 0.0f)
		return 0.0;
	level = sqrtf (normal[0] * normal[0] + normal[2] * normal[2]);
	if (level < 0.5f)
		/* flat roofs lie in the air that breaks away over the edge */
		coefficient = normal[1] > 0.0f ? -0.6 : 0.0;
	else
		coefficient = lrg_air_wind_get_pressure_coefficient (
		                  acos (CLAMP (-(normal[0] * flow[0] + normal[2] * flow[1]) / (level * speed), -1.0f, 1.0f)) * 180.0 / G_PI,
		                  f->ratio);
	return coefficient * 0.5 * self->density * speed * speed;
}

gdouble
lrg_air_wind_get_pressure (LrgAirWind   *self,
                           const gfloat *point,
                           const gfloat *normal)
{
	AirWindState *state;
	gdouble       pressure;

	g_return_val_if_fail (LRG_IS_AIR_WIND (self) && point != NULL && normal != NULL, 0.0);
	if (self->speed <= 0.0f)
		return 0.0;
	state = _lrg_air_wind_state_new (self);
	pressure = _lrg_air_wind_state_pressure (self, state, point, normal);
	_lrg_air_wind_state_free (state);
	return pressure;
}

/* ==========================================================================
 * The other thread
 * ========================================================================== */

static void
work_free (Work *work)
{
	g_clear_pointer (&work->snap, lrg_air_snapshot_unref);
	g_clear_pointer (&work->place, place_unref);
	g_clear_pointer (&work->desk, desk_unref);
	g_free (work);
}

static void
do_work (gpointer data,
         gpointer user_data)
{
	Work       *work = data;
	Desk       *desk = work->desk;
	Place      *place = NULL;
	Field      *field = NULL;
	Turbulence *turb = NULL;

	if (work->snap != NULL)
		place = place_new (work->snap);
	else if (work->place == NULL)
		turb = turbulence_new (work->roughness, work->seed);
	else
		field = field_new (work->place, work->sector, work->roughness);
	(void) user_data;
	g_mutex_lock (&desk->lock);
	desk->place = place;
	desk->field = field;
	desk->turb = turb;
	desk->sector = work->sector;
	desk->busy = FALSE;
	g_cond_broadcast (&desk->done);
	g_mutex_unlock (&desk->lock);
	work_free (work);
}

/* Takes over what is ready and hands out what is missing.  FALSE when nothing
 * is. */
static gboolean
manage (LrgAirWind *self)
{
	Desk   *desk = self->desk;
	Work   *work = NULL;
	gdouble at = self->heading / (360.0 / SECTORS);
	guint   first;
	guint   i;

	g_mutex_lock (&desk->lock);
	if (desk->busy)
	{
		g_mutex_unlock (&desk->lock);
		return TRUE;
	}
	if (desk->place != NULL)
	{
		g_clear_pointer (&self->place, place_unref);
		self->place = g_steal_pointer (&desk->place);
		g_hash_table_remove_all (self->facades);
	}
	if (desk->field != NULL)
	{
		g_clear_pointer (&self->fields[desk->sector], field_unref);
		self->fields[desk->sector] = g_steal_pointer (&desk->field);
	}
	if (desk->turb != NULL)
	{
		g_clear_pointer (&self->turb, turbulence_unref);
		self->turb = g_steal_pointer (&desk->turb);
	}
	g_mutex_unlock (&desk->lock);

	at -= SECTORS * floor (at / SECTORS);
	first = (guint) at % SECTORS;
	if (self->next != NULL)
	{
		work = g_new0 (Work, 1);
		work->snap = g_steal_pointer (&self->next);
	}
	else if (self->place != NULL && self->speed > 0.0f)
		for (i = 0; i < 2 && work == NULL; i++)
		{
			guint  sector = (first + i) % SECTORS;
			Field *field = self->fields[sector];

			/* on the heading of one the other is not needed */
			if (i == 1 && at - floor (at) < 1e-4)
				break;
			if (field != NULL && field->place == self->place && field->roughness == self->roughness)
				continue;
			work = g_new0 (Work, 1);
			work->place = g_atomic_rc_box_acquire (self->place);
			work->sector = sector;
			work->roughness = self->roughness;
		}
	if (work == NULL && is_gusty (self)
	    && (self->turb == NULL || self->turb->roughness != self->roughness || self->turb->seed != self->seed))
	{
		work = g_new0 (Work, 1);
		work->roughness = self->roughness;
		work->seed = self->seed;
	}
	if (work == NULL)
		return FALSE;
	work->desk = g_atomic_rc_box_acquire (desk);
	desk->busy = TRUE;
	/* without a new thread it waits for one: it is in the queue either way */
	(void) g_thread_pool_push (self->pool, work, NULL);
	return TRUE;
}

void
_lrg_air_wind_drift (gdouble *drift,
                     gdouble  angle,
                     gdouble  speed,
                     gdouble  seconds)
{
	/* a little askew, so that a place meets another part of the box each time
	 * it comes by */
	drift[0] += (cos (angle) - 0.0618 * sin (angle)) * speed * seconds;
	drift[1] += 0.0414 * speed * seconds;
	drift[2] += (sin (angle) + 0.0618 * cos (angle)) * speed * seconds;
}

void
lrg_air_wind_step (LrgAirWind *self,
                   gdouble     dt)
{
	const gdouble angle = (gdouble) self->heading * G_PI / 180.0;

	g_return_if_fail (LRG_IS_AIR_WIND (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));

	self->time += dt;
	_lrg_air_wind_drift (self->drift, angle, self->speed, dt);
	(void) manage (self);
}

void
_lrg_air_wind_get_drift (LrgAirWind *self,
                         gdouble    *out)
{
	memcpy (out, self->drift, sizeof self->drift);
}

void
_lrg_air_wind_set_drift (LrgAirWind    *self,
                         const gdouble *drift)
{
	guint k;

	/* from a file or from another machine: the gusts look up their cell with it */
	for (k = 0; k < 3; k++)
		if (!(fabs (drift[k]) <= 1e13))
			return;
	memcpy (self->drift, drift, sizeof self->drift);
}

void
lrg_air_wind_finish (LrgAirWind *self)
{
	g_return_if_fail (LRG_IS_AIR_WIND (self));

	while (manage (self))
	{
		g_mutex_lock (&self->desk->lock);
		while (self->desk->busy)
			g_cond_wait (&self->desk->done, &self->desk->lock);
		g_mutex_unlock (&self->desk->lock);
	}
}

void
lrg_air_wind_set_snapshot (LrgAirWind     *self,
                           LrgAirSnapshot *snapshot)
{
	g_return_if_fail (LRG_IS_AIR_WIND (self));

	g_clear_pointer (&self->next, lrg_air_snapshot_unref);
	if (snapshot != NULL)
		self->next = lrg_air_snapshot_ref (snapshot);
	(void) manage (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

void
lrg_air_wind_set_velocity (LrgAirWind *self,
                           gfloat      x,
                           gfloat      z)
{
	g_return_if_fail (LRG_IS_AIR_WIND (self) && isfinite (x) && isfinite (z));

	/* no more than the property takes */
	self->speed = MIN (hypotf (x, z), 150.0f);
	if (self->speed > 0.0f)
		self->heading = atan2f (z, x) * (gfloat) (180.0 / G_PI);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SPEED]);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HEADING]);
}

void
lrg_air_wind_get_velocity (LrgAirWind *self,
                           gfloat     *out_x,
                           gfloat     *out_z)
{
	g_return_if_fail (LRG_IS_AIR_WIND (self));

	if (out_x != NULL)
		*out_x = self->speed * cosf (self->heading * (gfloat) (G_PI / 180.0));
	if (out_z != NULL)
		*out_z = self->speed * sinf (self->heading * (gfloat) (G_PI / 180.0));
}

static void
lrg_air_wind_finalize (GObject *object)
{
	LrgAirWind *self = LRG_AIR_WIND (object);
	guint       i;

	/* what is in work ends by itself */
	g_thread_pool_free (self->pool, FALSE, FALSE);
	g_clear_pointer (&self->desk, desk_unref);
	g_clear_pointer (&self->next, lrg_air_snapshot_unref);
	g_clear_pointer (&self->place, place_unref);
	for (i = 0; i < SECTORS; i++)
		g_clear_pointer (&self->fields[i], field_unref);
	g_clear_pointer (&self->turb, turbulence_unref);
	g_hash_table_unref (self->facades);
	G_OBJECT_CLASS (lrg_air_wind_parent_class)->finalize (object);
}

static void
lrg_air_wind_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgAirWind *self = LRG_AIR_WIND (object);

	switch (prop_id)
	{
	case PROP_SPEED:      g_value_set_float (value, self->speed); break;
	case PROP_HEADING:    g_value_set_float (value, self->heading); break;
	case PROP_ROUGHNESS:  g_value_set_float (value, self->roughness); break;
	case PROP_TURBULENCE: g_value_set_float (value, self->turbulence); break;
	case PROP_DENSITY:    g_value_set_float (value, self->density); break;
	case PROP_SEED:       g_value_set_uint (value, self->seed); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_wind_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgAirWind *self = LRG_AIR_WIND (object);

	switch (prop_id)
	{
	case PROP_SPEED:
		self->speed = g_value_get_float (value);
		break;
	case PROP_HEADING:
		self->heading = g_value_get_float (value);
		break;
	case PROP_ROUGHNESS:
		/* the flow and the gusts that belong to it are made on the other thread */
		self->roughness = g_value_get_float (value);
		break;
	case PROP_TURBULENCE:
		self->turbulence = g_value_get_float (value);
		break;
	case PROP_DENSITY:
		self->density = g_value_get_float (value);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_wind_class_init (LrgAirWindClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_wind_finalize;
	object_class->get_property = lrg_air_wind_get_property;
	object_class->set_property = lrg_air_wind_set_property;

	/**
	 * LrgAirWind:speed:
	 *
	 * The mean wind 10 m above open land, in m/s: 5 is a gentle breeze, 14
	 * moves whole trees, 25 is a storm.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "m/s at 10 m", 0.0f, 150.0f, 0.0f, flags);

	/**
	 * LrgAirWind:heading:
	 *
	 * Where it blows to, in degrees from x towards z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HEADING] = g_param_spec_float ("heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, flags);

	/**
	 * LrgAirWind:roughness:
	 *
	 * The roughness length of the land in metres: 0.0003 at sea, 0.05 for
	 * fields, 0.3 for suburbs, 1 for cities (EN 1991-1-4, table 4.1).  When it
	 * changes while the wind blows, the gusts of before go on for the fractions
	 * of a second that another thread needs for the new ones.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ROUGHNESS] = g_param_spec_float ("roughness", NULL, "Roughness length in m", 0.0003f, 3.0f, 0.05f, flags);

	/**
	 * LrgAirWind:turbulence:
	 *
	 * How gusty it is, 1 for what the roughness gives, 0 for a steady wind.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TURBULENCE] = g_param_spec_float ("turbulence", NULL, "Strength of gusts", 0.0f, 3.0f, 1.0f, flags);

	/**
	 * LrgAirWind:density:
	 *
	 * Of the air, in kg/m3, for the pressure on facades.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DENSITY] = g_param_spec_float ("density", NULL, "kg/m3", 0.0f, 2000.0f, 1.2f, flags);

	/**
	 * LrgAirWind:seed:
	 *
	 * Which gusts come.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Of the gusts", 0, G_MAXUINT, 1, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_wind_init (LrgAirWind *self)
{
	self->turbulence = 1.0f;
	self->density = 1.2f;
	self->seed = 1;
	self->roughness = 0.05f;
	self->facades = g_hash_table_new_full (facade_hash, facade_equal, g_free, NULL);
	self->desk = g_atomic_rc_box_new0 (Desk);
	g_mutex_init (&self->desk->lock);
	g_cond_init (&self->desk->done);
	self->pool = g_thread_pool_new (do_work, NULL, 1, FALSE, NULL);
}

LrgAirWind *
lrg_air_wind_new (void)
{
	return g_object_new (LRG_TYPE_AIR_WIND, NULL);
}
