/* lrg-surface-drops.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurfaceDrops.  A drop is a place on a triangle, a volume and the circle it
 * covers; its shape is the one lrg-sessile.c knows for these.  Its edge stays
 * where it is until the angle there gets larger than the advancing or smaller
 * than the receding one, and the difference of the two is what holds it.  When
 * more pulls at it, it runs, as fast as the friction in its edge lets it.
 * Between the drops there is a film, by the points of the mesh, that runs down
 * thinner and thinner and tears into beads.
 *
 * Only corners that something lies on are posed, for the last three poses, from
 * which come the speed and the push of a surface that moves.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-surface-drops.h"
#include "lrg-surface-drops-private.h"
#include "lrg-sessile.h"
#include "../core/lrg-math3d.h"
#include "../replay/lrg-sim-stateful.h"

#define AIR          (1.2)           /* kg/m3 */
#define AIR_THICK    (1.8e-5)        /* Pa s */
#define LEAST_DROP   (2e-12)         /* m3: smaller ones are film */
#define SPRAY        (6e-11)         /* m3: half a millimetre */
#define MOST_POINTS  (200000)
#define MOST_AIR     (4096)
#define FAR_FALL     (4.0)           /* s */
#define FAR_BELOW    (2.0f)          /* m under the thing: it is somewhere else's then */
#define STEP         (0.0084)        /* s, the longest for what runs */
#define MOST_STEPS   (64)
#define TOP_SPEED    (20.0f)         /* m/s along the surface */
#define TOP_ACC      (3000.0f)       /* m/s2: more is a jump */
#define COMMON       (0.002f)        /* m: drops up to this radius are found by the grid, larger ones one by one */
#define GRID         (4096)          /* power of two */
#define DOZE         (4)             /* a drop that rests is looked at every so many frames ... */
#define EASY         (0.7f)          /* ... while no more than this of its grip is asked for */
#define NEAR_ANGLE   (5.0)           /* degrees: who recedes at less leaves all of it behind */
#define SLIP         (self->law[LAW_SLIP])
#define TEAR         (self->law[LAW_TEAR])
#define SPECKS       (self->law[LAW_HOLES])
#define FOG_FULL     (1.5e-5)        /* m of dew before beads are seen in it */
#define POSES        (3)
#define CLUSTER      (32)            /* triangles in one ball */
#define GROUP        (16)            /* balls in a ball round them */

/* The constants of the laws, that a game may change. */
enum
{
	LAW_RUN,
	LAW_GRIP,
	LAW_MOVING,
	LAW_SLIP,
	LAW_EDGE,
	LAW_TEAR,
	LAW_HOLES,
	LAW_WIND,
	LAW_WIND_GRIP,
	LAW_SPLASH,
	LAW_WASH,
	N_LAWS
};

static const SurfaceDropsLaw laws[N_LAWS] = {
	{ "run-speed", NULL, 1.0, 1e-3, 1e3, "how fast drops run, against life" },
	{ "grip", NULL, 1.0, 0.0, 100.0, "how hard their edge holds, against life" },
	{ "moving-grip", NULL, 0.9, 0.0, 1.0, "share of that grip once the edge moves (Li and others 2023, middle of 23 pairs)" },
	{ "slip", NULL, 11.0, 1.0, 100.0, "ln of the size of a drop by that of what slips at its edge (de Gennes 1985: 10 to 12)" },
	{ "edge-friction", "Pa s", 0.025, 0.0, 1e3, "of the line where liquid, air and surface meet, beside that by viscosity (one number for the 23 pairs of Li and others 2023)" },
	{ "tear", "m", 6e-5, 0.0, 1e-2, "a film thinner than this tears at some speck of dust; a guess" },
	{ "holes", "1/(m2 s)", 3e4, 0.0, 1e9, "holes in a film that will not wet the surface; a guess" },
	{ "wind-drag", NULL, 0.44, 0.0, 100.0, "of a drop on a surface (White and Schmucker 2020)" },
	{ "wind-grip", NULL, 0.77, 0.0, 10.0, "by how much more its edge holds against wind than against weight (the same)" },
	{ "splash", NULL, 57.7, 1.0, 1e6, "We^1/2 Re^1/4 above which a drop splashes (Mundo and others 1995)" },
	{ "wash", "1/s", 2.0, 0.0, 1e3, "how fast drops take up what has dried where they run; a guess" }
};

typedef struct
{
	gfloat p[3];
	gfloat n[3];
	gfloat v[3];
	gfloat a[3];
} Now;

/* Where a point was when it was last asked for, and the time before. */
typedef struct
{
	gfloat  p[2][3];
	guint32 round[2];
} Past;

typedef struct
{
	gdouble volume;
	gdouble stain;         /* kg */
	gint32  tri;
	gfloat  b[3];
	gfloat  v[2];          /* m/s, along the first side of the triangle and across */
	gfloat  way[2];        /* where to it is drawn out */
	gfloat  stretch;
	gfloat  lean;          /* 0 upright .. 1 about to slide */
	gfloat  radius;
	gfloat  height;
	gfloat  angle;         /* degrees */
	gfloat  acc[3];        /* of the surface, as it feels it */
	gfloat  wind[3];
	gfloat  age;
	gfloat  shed;          /* m3 on its way into the next bead behind it */
	gfloat  shed_stain;    /* kg */
	gfloat  ran;           /* m since the last bead */
	gfloat  made_volume;   /* what its shape was worked out for */
	gfloat  made_length;
	gfloat  seen;          /* as wide as it was when it last looked who is beside it */
	guint32 number;
	guint8  moves;
	guint8  edge;          /* at a side without a neighbour */
	guint8  dead;
	guint8  fresh;         /* has to look who is beside it */
	guint8  dozes;         /* nothing is worked out for it in this frame */
	/* from here on not saved: worked out from the rest */
	gfloat  p[3];
	gfloat  n[3];
	gfloat  e1[3];
	gfloat  e2[3];
	gfloat  r[3];          /* in the rest pose, where who is beside whom does not change */
	gfloat  rn[3];
	guint32 posed;         /* the round @p to @e2 are of */
	gint32  next;          /* in the grid */
	gint32  cell;
} Drop;

#define DROP_SAVED (G_STRUCT_OFFSET (Drop, p))

typedef struct
{
	gdouble volume;
	gdouble stain;
	gfloat  p[3];
	gfloat  v[3];
	gfloat  age;
	guint32 number;
} Falling;

typedef struct
{
	gfloat  matrix[16];
	gfloat *bones;
	gfloat *positions;
	guint   n_bones;
	gboolean posed;        /* @positions counts */
} Pose;

typedef struct
{
	gchar                   *name;
	LrgSurfaceDropsRuleFunc  func;
	gpointer                 data;
	GDestroyNotify           destroy;
	gboolean                 own;          /* gets the drop itself as its data */
} Rule;

typedef struct
{
	SurfaceDropsFollowFunc func;
	gpointer               data;
	GDestroyNotify         destroy;
} Follow;

typedef struct
{
	gint32 from[3];        /* vertices of the mesh it lies between */
	gfloat share[3];
} Origin;

struct _LrgSurfaceDrops
{
	GObject      parent_instance;

	LrgLiquid   *liquid;

	/* the mesh as it was given */
	guint        n_vertices;
	gfloat      *rest_v;
	guint16     *joints;
	gfloat      *weights;
	gfloat      *guides;       /* 4 a point */
	gboolean     soaked_shown; /* somebody else shows what is in the material */

	/* and as it is used: every point once */
	guint        n_points;
	guint        n_tris;
	guint32     *tris;
	gint32      *beside;       /* 3 a triangle: the one across the side that has not the corner, times 4 and its corner */
	Origin      *origin;
	gfloat      *rest;         /* 3 a point */
	gfloat      *rest_n;
	gfloat      *area;         /* m2 of the film's points */
	gfloat      *bend;         /* 1/m: how convex it is there */
	guint32     *first;        /* n_points + 1: the neighbours of each */
	guint32     *near_;
	gfloat      *open;         /* width of the way to it by its length */
	guint32     *tri_first;    /* the triangles of each */
	guint32     *tri_of;
	guint8      *rim;          /* at a side without a neighbour */
	gdouble     *cdf;          /* area up to and with each triangle */
	gfloat      *advancing;
	gfloat      *receding;
	guint32     *chance;       /* a number each point keeps */
	gfloat      *draws;        /* how much liquid gathers there when a film tears */
	gfloat      *patch;        /* share of its angles that it has there, for lrg_surface_drops_set_patches() */
	gfloat      *whole[2];     /* the angles without that */
	gfloat      *gap;          /* root of its area */
	gfloat      *puddle;       /* how thick a film has to be to stay whole */
	gfloat      *retreat;      /* m/s, how fast it draws back */

	/* the film */
	gdouble     *film;         /* m3 */
	gdouble     *stain;        /* kg */
	gfloat      *fog;          /* share of it that is fine dew */
	gfloat      *soaked;       /* kg/m2 */
	gdouble     *crust;        /* kg that stayed when it dried or was drunk */
	gboolean     crusted;      /* there is some */
	guint8      *wet;          /* in the list */
	guint8      *torn;         /* no film stays here: it draws together */
	guint8      *under;        /* in the bath */
	guint8      *pressed;      /* (nullable): something lies on it, and keeps a film together */
	guint32     *wets;
	guint        n_wets;
	gdouble     *change;
	gdouble     *change_stain;

	/* pose */
	Pose         poses[POSES];
	guint        n_poses;      /* that are known */
	gdouble      times[2];     /* s between them */
	gboolean     fresh_pose;   /* poses[0] is that of the next advance */
	gboolean     jumped;
	guint        still;        /* advances in which nothing has moved */
	gboolean     calm;         /* no jerk that what rests would have to feel */
	Now         *now;
	guint32     *stamp;
	guint32      round;
	Past        *past;
	guint32      pose_at[POSES];   /* the round in which each pose was the one of now */
	guint32      pose_round;

	Drop        *drops;
	guint        n;
	guint        n_dead;
	guint        max;
	gint32      *grid;
	GArray      *large;        /* indices of drops wider than COMMON */
	Falling     *fall;
	guint        n_fall;
	guint32      numbers;
	gdouble      film_time;    /* s, of the film */
	guint        film_steps;
	gdouble     *moved;        /* when the film at a point was last looked at */
	guint8      *naps;         /* for how many steps it need not be */
	guint32      frames;       /* counted on their own: a serial number may go up by several */
	gboolean     moving_on;    /* the drops are gone through one by one */

	GArray      *rules;
	gfloat       gravity[3];
	gdouble      unevenness;
	gdouble      uptake;
	gdouble      capacity;
	gdouble      difference;
	gdouble      transfer;
	gdouble      dew;          /* s that have not been given out yet */
	gfloat       bath;
	gfloat       bath_was;     /* in the last advance */
	gdouble      solids;       /* kg of dry matter by m3 of the liquid */
	gdouble      law[N_LAWS];
	LrgAirVelocityFunc wind;
	gpointer     wind_data;
	GDestroyNotify wind_destroy;
	LrgSurfaceDropsDrinkFunc drink;
	gpointer     drink_data;
	GDestroyNotify drink_destroy;
	LrgSurfaceDropsLandFunc land;
	gpointer     land_data;
	GDestroyNotify land_destroy;
	LrgSurfaceDropsShelterFunc shelter;
	gpointer     shelter_data;
	GDestroyNotify shelter_destroy;
	GArray      *follows;      /* Follow: what goes on with every advance */

	gdouble      added;
	gdouble      dewed;
	gdouble      drunk;
	gdouble      dried;
	gdouble      left;
	gdouble      stain_added;  /* kg */
	gdouble      stain_left;
	gdouble      residue;      /* of the liquid itself, in @crust or gone from it */
	guint64      dice;
	guint        serial;

	/* for shots: balls round every CLUSTER triangles */
	gfloat      *balls;
	guint32     *order;        /* the triangles, those next to each other together */
	guint32      balls_round;
	gfloat       rest_size[3];
	gfloat       all_lo[3];
	gfloat       all_hi[3];

	GArray      *out;
	GArray      *out_fall;

	/* of the liquid, in short */
	gdouble      sigma;
	gdouble      rho;
	gdouble      eta;
	gdouble      yield;
};

static void lrg_surface_drops_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSurfaceDrops, lrg_surface_drops, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_surface_drops_stateful_init))

/* ==========================================================================
 * Small things
 * ========================================================================== */

#define DOT(a, b)  ((a)[0] * (b)[0] + (a)[1] * (b)[1] + (a)[2] * (b)[2])

static inline void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *o)
{
	o[0] = a[1] * b[2] - a[2] * b[1];
	o[1] = a[2] * b[0] - a[0] * b[2];
	o[2] = a[0] * b[1] - a[1] * b[0];
}

static inline gfloat
unit (gfloat *v)
{
	const gfloat l = sqrtf (DOT (v, v));
	guint        k;

	for (k = 0; k < 3 && l > 1e-20f; k++)
		v[k] /= l;
	return l;
}

static gdouble
sane (gdouble x,
      gdouble least,
      gdouble most,
      gdouble otherwise)
{
	return isfinite (x) ? CLAMP (x, least, most) : otherwise;
}

static gboolean
is_sane (const gfloat *v,
         guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!isfinite (v[i]) || fabsf (v[i]) > 1e9f)
			return FALSE;
	return TRUE;
}

static inline guint32
hash (guint32 x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

/* 0 .. 1, smooth over @size, another one for each @salt. */
static gfloat
cloudy (const gfloat *p,
        gfloat        size,
        guint32       salt)
{
	gint   c[3];
	gfloat f[3];
	gfloat sum = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		const gfloat x = CLAMP (p[k] / size, -1e8f, 1e8f);

		c[k] = (gint) floorf (x);
		f[k] = x - (gfloat) c[k];
		f[k] = f[k] * f[k] * (3.0f - 2.0f * f[k]);
	}
	for (i = 0; i < 8; i++)
	{
		const guint32 h = hash ((guint32) (c[0] + (gint) (i & 1)) * 73856093u ^ (guint32) (c[1] + (gint) (i >> 1 & 1)) * 19349663u ^
		                        (guint32) (c[2] + (gint) (i >> 2)) * 83492791u ^ salt);

		sum += (gfloat) (h >> 8) / 16777216.0f * (i & 1 ? f[0] : 1.0f - f[0]) * (i & 2 ? f[1] : 1.0f - f[1]) * (i & 4 ? f[2] : 1.0f - f[2]);
	}
	return sum;
}

/* xorshift64*: its own, so that saves go on as they would have */
static gdouble
roll (LrgSurfaceDrops *self)
{
	self->dice ^= self->dice >> 12;
	self->dice ^= self->dice << 25;
	self->dice ^= self->dice >> 27;
	return (gdouble) ((self->dice * G_GUINT64_CONSTANT (2685821657736338717)) >> 11) / 9007199254740992.0;
}

/* ==========================================================================
 * The mesh
 * ========================================================================== */

typedef struct
{
	gfloat p[3];
} Place;

static guint
place_hash (gconstpointer key)
{
	const guint32 *u = key;

	return hash (u[0] ^ hash (u[1] ^ hash (u[2])));
}

static gboolean
place_equal (gconstpointer a,
             gconstpointer b)
{
	return memcmp (a, b, sizeof (Place)) == 0;
}

static guint32
sew (GHashTable   *places,
     GPtrArray    *keys,
     GArray       *points,
     GArray       *origins,
     gfloat        grain,
     const gfloat *p,
     const Origin *o)
{
	Place    k;
	gpointer found;
	guint    i;

	for (i = 0; i < 3; i++)
		k.p[i] = roundf (p[i] / grain) + 0.0f;      /* no -0 */
	if (g_hash_table_lookup_extended (places, &k, NULL, &found))
		return GPOINTER_TO_UINT (found);
	{
		Place        *mine = g_new (Place, 1);
		const guint32 n = points->len / 3;

		*mine = k;
		g_ptr_array_add (keys, mine);
		g_hash_table_insert (places, mine, GUINT_TO_POINTER (n));
		g_array_append_vals (points, p, 3);
		g_array_append_vals (origins, o, 1);
		return n;
	}
}

/* A triangle on its way to smaller ones: its corners, the triangle of the mesh
 * it is a part of, and where in that the corners are. */
typedef struct
{
	guint32 c[3];
	guint32 of;
	gfloat  b[3][3];
} Piece;

/* Halves the sides that are longer than @spacing until there are none.  A side
 * is cut for both its triangles, so no gaps come between them, and long thin
 * triangles are only cut across. */
static void
divide (LrgSurfaceDrops   *self,
        const guint32     *indices,
        guint              n_tris,
        gfloat             spacing)
{
	g_autoptr(GHashTable) places = g_hash_table_new (place_hash, place_equal);
	g_autoptr(GPtrArray)  keys = g_ptr_array_new_with_free_func (g_free);
	GArray               *points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	GArray               *origins = g_array_new (FALSE, FALSE, sizeof (Origin));
	GArray               *pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	gfloat                lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat                hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat                grain;
	guint                 round;
	guint                 i;
	guint                 k;
	guint                 j;

	for (i = 0; i < self->n_vertices * 3; i++)
	{
		lo[i % 3] = MIN (lo[i % 3], self->rest_v[i]);
		hi[i % 3] = MAX (hi[i % 3], self->rest_v[i]);
	}
	for (i = 0; i < 3; i++)
		self->rest_size[i] = hi[i] - lo[i];
	grain = MAX (MAX (hi[0] - lo[0], MAX (hi[1] - lo[1], hi[2] - lo[2])) * 2e-6f, 1e-7f);
	for (i = 0; i < n_tris; i++)
	{
		Piece p;

		memset (&p, 0, sizeof p);
		p.of = i;
		for (k = 0; k < 3; k++)
		{
			const guint32 v = indices[i * 3 + k];
			Origin        o = { { (gint32) v, (gint32) v, (gint32) v }, { 1.0f, 0.0f, 0.0f } };

			p.b[k][k] = 1.0f;
			p.c[k] = sew (places, keys, points, origins, grain, &self->rest_v[v * 3], &o);
		}
		if (p.c[0] != p.c[1] && p.c[1] != p.c[2] && p.c[0] != p.c[2])
			g_array_append_val (pieces, p);
	}
	for (round = 0; round < 32 && spacing > 0.0f && points->len / 3 < MOST_POINTS; round++)
	{
		GArray  *next = g_array_sized_new (FALSE, FALSE, sizeof (Piece), pieces->len * 2);
		gboolean any = FALSE;

		for (i = 0; i < pieces->len; i++)
		{
			const Piece p = g_array_index (pieces, Piece, i);
			gint64      mid[3];
			gfloat      bary[3][3];
			guint       cut = 0;

			for (k = 0; k < 3; k++)
			{
				const guint   l = (k + 1) % 3;
				const gfloat *a = &g_array_index (points, gfloat, p.c[k] * 3);
				const gfloat *b = &g_array_index (points, gfloat, p.c[l] * 3);
				const gfloat  d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };

				mid[k] = -1;
				if (DOT (d, d) > spacing * spacing)
				{
					const gfloat m[3] = { 0.5f * (a[0] + b[0]), 0.5f * (a[1] + b[1]), 0.5f * (a[2] + b[2]) };
					Origin       o;

					for (j = 0; j < 3; j++)
					{
						bary[k][j] = 0.5f * (p.b[k][j] + p.b[l][j]);
						o.from[j] = (gint32) indices[p.of * 3 + j];
						o.share[j] = bary[k][j];
					}
					mid[k] = sew (places, keys, points, origins, grain, m, &o);
					cut++;
				}
			}
			any |= cut > 0;
			if (cut == 0)
				g_array_append_val (next, p);
			else
			{
				/* the corner and the halves of its two sides, then what is
				 * left, a triangle or four corners */
				guint32 ring[6];
				gfloat  where[6][3];
				guint   n = 0;
				guint   at = 0;

				for (k = 0; k < 3; k++)
				{
					ring[n] = p.c[k];
					memcpy (where[n++], p.b[k], sizeof p.b[k]);
					if (mid[k] >= 0)
					{
						ring[n] = (guint32) mid[k];
						memcpy (where[n++], bary[k], sizeof bary[k]);
					}
				}
				/* cut off the ears whose cut is shortest */
				while (n > 3)
				{
					gfloat least = G_MAXFLOAT;
					Piece  q;

					for (k = 0; k < n; k++)
					{
						const guint   u = (k + n - 1) % n;
						const guint   v = (k + 1) % n;
						const gfloat *a = &g_array_index (points, gfloat, ring[u] * 3);
						const gfloat *b = &g_array_index (points, gfloat, ring[v] * 3);
						const gfloat *c = &g_array_index (points, gfloat, ring[k] * 3);
						const gfloat  d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
						const gfloat  e[3] = { a[0] - c[0], a[1] - c[1], a[2] - c[2] };
						gfloat        x[3];

						/* the middle of a side is no ear */
						cross (d, e, x);
						if (DOT (d, d) < least && DOT (x, x) > 1e-6f * DOT (d, d) * DOT (e, e))
						{
							least = DOT (d, d);
							at = k;
						}
					}
					q.of = p.of;
					for (k = 0; k < 3; k++)
					{
						const guint u = (at + n - 1 + k) % n;

						q.c[k] = ring[u];
						memcpy (q.b[k], where[u], sizeof where[u]);
					}
					if (q.c[0] != q.c[1] && q.c[1] != q.c[2] && q.c[0] != q.c[2])
						g_array_append_val (next, q);
					for (k = at; k + 1 < n; k++)
					{
						ring[k] = ring[k + 1];
						memcpy (where[k], where[k + 1], sizeof where[k]);
					}
					n--;
				}
				{
					Piece q;

					q.of = p.of;
					for (k = 0; k < 3; k++)
					{
						q.c[k] = ring[k];
						memcpy (q.b[k], where[k], sizeof where[k]);
					}
					if (q.c[0] != q.c[1] && q.c[1] != q.c[2] && q.c[0] != q.c[2])
						g_array_append_val (next, q);
				}
			}
		}
		g_array_unref (pieces);
		pieces = next;
		if (!any)
			break;
	}
	self->n_points = points->len / 3;
	self->n_tris = pieces->len;
	self->tris = g_new (guint32, MAX (self->n_tris, 1) * 3);
	for (i = 0; i < self->n_tris; i++)
		memcpy (&self->tris[i * 3], g_array_index (pieces, Piece, i).c, 3 * sizeof (guint32));
	g_array_unref (pieces);
	self->rest = (gfloat *) (gpointer) g_array_free (points, FALSE);
	self->origin = (Origin *) (gpointer) g_array_free (origins, FALSE);
}

typedef struct
{
	guint32 a;
	guint32 b;
	guint32 side;          /* triangle times 4 and the corner across */
} Side;

static gint
compare_sides (gconstpointer p,
               gconstpointer q)
{
	const Side *x = p;
	const Side *y = q;

	if (x->a != y->a)
		return x->a < y->a ? -1 : 1;
	if (x->b != y->b)
		return x->b < y->b ? -1 : 1;
	return x->side < y->side ? -1 : x->side > y->side ? 1 : 0;
}

typedef struct
{
	guint32 to;
	gfloat  open;
} Way;

/* Who is beside whom, how much belongs to each point, and how it bends there. */
static void
join_up (LrgSurfaceDrops *self)
{
	const guint nt = self->n_tris;
	const guint np = self->n_points;
	Side       *sides = g_new (Side, nt * 3);
	gfloat     *lean = g_new0 (gfloat, np * 3);
	guint32    *fill;
	gdouble     sum = 0.0;
	guint       n_ways = 0;
	guint       i;
	guint       k;

	self->beside = g_new (gint32, nt * 3);
	self->area = g_new0 (gfloat, np);
	self->bend = g_new0 (gfloat, np);
	self->rest_n = g_new0 (gfloat, np * 3);
	self->rim = g_new0 (guint8, np);
	self->cdf = g_new (gdouble, nt);
	self->first = g_new0 (guint32, np + 1);
	self->tri_first = g_new0 (guint32, np + 1);
	self->tri_of = g_new (guint32, nt * 3);
	for (i = 0; i < nt; i++)
	{
		const guint32 *t = &self->tris[i * 3];
		const gfloat  *p[3] = { &self->rest[t[0] * 3], &self->rest[t[1] * 3], &self->rest[t[2] * 3] };
		const gfloat   d1[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] };
		const gfloat   d2[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
		gfloat         n[3];
		gfloat         a;

		cross (d1, d2, n);
		a = 0.5f * sqrtf (DOT (n, n));
		sum += a;
		self->cdf[i] = sum;
		for (k = 0; k < 3; k++)
		{
			const guint32 x = t[(k + 1) % 3];
			const guint32 y = t[(k + 2) % 3];
			guint         j;

			sides[i * 3 + k].a = MIN (x, y);
			sides[i * 3 + k].b = MAX (x, y);
			sides[i * 3 + k].side = i * 4 + k;
			self->area[t[k]] += a / 3.0f;
			self->tri_first[t[k] + 1]++;
			for (j = 0; j < 3; j++)
				self->rest_n[t[k] * 3 + j] += n[j];
		}
	}
	for (i = 0; i < np; i++)
	{
		self->tri_first[i + 1] += self->tri_first[i];
		if (unit (&self->rest_n[i * 3]) < 1e-20f)
			self->rest_n[i * 3 + 1] = 1.0f;
		self->area[i] = MAX (self->area[i], 1e-12f);
	}
	fill = g_memdup2 (self->tri_first, sizeof (guint32) * np);
	for (i = 0; i < nt * 3; i++)
		self->tri_of[fill[self->tris[i]]++] = i / 3;
	g_free (fill);

	qsort (sides, nt * 3, sizeof *sides, compare_sides);
	for (i = 0; i < nt * 3;)
	{
		guint j = i + 1;

		while (j < nt * 3 && sides[j].a == sides[i].a && sides[j].b == sides[i].b)
			j++;
		/* where more than two meet they go round */
		for (k = i; k < j; k++)
			self->beside[(sides[k].side >> 2) * 3 + (sides[k].side & 3)] = j - i < 2 ? -1 : (gint32) sides[k + 1 < j ? k + 1 : i].side;
		if (j - i < 2)
			self->rim[sides[i].a] = self->rim[sides[i].b] = 1;
		self->first[sides[i].a + 1]++;
		self->first[sides[i].b + 1]++;
		n_ways += 2;
		i = j;
	}
	for (i = 0; i < np; i++)
		self->first[i + 1] += self->first[i];
	self->near_ = g_new (guint32, MAX (n_ways, 1));
	self->open = g_new (gfloat, MAX (n_ways, 1));
	fill = g_memdup2 (self->first, sizeof (guint32) * np);
	for (i = 0; i < nt * 3;)
	{
		const guint32 a = sides[i].a;
		const guint32 b = sides[i].b;
		const gfloat *pa = &self->rest[a * 3];
		const gfloat *pb = &self->rest[b * 3];
		const gfloat  d[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
		const gfloat  l = MAX (sqrtf (DOT (d, d)), 1e-9f);
		gfloat        wide = 0.0f;
		guint         j;

		for (j = i; j < nt * 3 && sides[j].a == a && sides[j].b == b; j++)
		{
			/* half the cotangent of the angle across: so what flows out of a
			 * point is right for a slope that is even over its triangles */
			const gfloat *q = &self->rest[self->tris[(sides[j].side >> 2) * 3 + (sides[j].side & 3)] * 3];
			const gfloat  x[3] = { pa[0] - q[0], pa[1] - q[1], pa[2] - q[2] };
			const gfloat  y[3] = { pb[0] - q[0], pb[1] - q[1], pb[2] - q[2] };
			gfloat        n[3];

			cross (x, y, n);
			wide += 0.5f * l * CLAMP (DOT (x, y) / MAX (sqrtf (DOT (n, n)), 1e-20f), 0.0f, 5.0f);
		}
		self->near_[fill[a]] = b;
		self->open[fill[a]++] = wide;
		self->near_[fill[b]] = a;
		self->open[fill[b]++] = wide;
		/* how far the neighbour lies below the plane here: 2 h / l2 */
		self->bend[a] -= 2.0f * DOT (d, &self->rest_n[a * 3]) / l;
		self->bend[b] += 2.0f * DOT (d, &self->rest_n[b * 3]) / l;
		lean[a] += l;
		lean[b] += l;
		i = j;
	}
	for (i = 0; i < np; i++)
		self->bend[i] /= MAX (lean[i], 1e-12f);
	g_free (fill);
	g_free (lean);
	g_free (sides);
}

/* ==========================================================================
 * Where the points are
 * ========================================================================== */

/* Where a corner is in a pose and, with @out_n, which way is out there: its normal
 * goes with its bones.  That of cloth comes from its triangles. */
static void
place_vertex (const LrgSurfaceDrops *self,
              const Pose            *pose,
              guint                  v,
              gfloat                *out)
{
	const gfloat *r = pose->posed ? &pose->positions[v * 3] : &self->rest_v[v * 3];
	const gfloat *m = pose->matrix;
	gfloat        q[3] = { r[0], r[1], r[2] };
	guint         k;

	if (pose->n_bones > 0 && self->joints != NULL)
	{
		const guint16 *j = &self->joints[v * 4];
		const gfloat  *w = &self->weights[v * 4];
		gfloat         sum = 0.0f;
		gfloat         s[3] = { 0.0f, 0.0f, 0.0f };
		guint          i;

		for (i = 0; i < 4; i++)
		{
			const gfloat *b;

			if (w[i] <= 0.0f || j[i] >= pose->n_bones)
				continue;
			b = &pose->bones[j[i] * 16];
			sum += w[i];
			for (k = 0; k < 3; k++)
				s[k] += w[i] * (b[k] * r[0] + b[4 + k] * r[1] + b[8 + k] * r[2] + b[12 + k]);
		}
		for (k = 0; k < 3 && sum > 1e-6f; k++)
			q[k] = s[k] / sum;
	}
	for (k = 0; k < 3; k++)
		out[k] = m[k] * q[0] + m[4 + k] * q[1] + m[8 + k] * q[2] + m[12 + k];
}

static void
place_point (const LrgSurfaceDrops *self,
             const Pose            *pose,
             guint                  i,
             gfloat                *out)
{
	const Origin *o = &self->origin[i];
	guint         k;
	guint         j;

	if (o->share[0] >= 1.0f)
	{
		place_vertex (self, pose, (guint) o->from[0], out);
		return;
	}
	out[0] = out[1] = out[2] = 0.0f;
	for (k = 0; k < 3; k++)
	{
		gfloat p[3];

		if (o->share[k] <= 0.0f)
			continue;
		place_vertex (self, pose, (guint) o->from[k], p);
		for (j = 0; j < 3; j++)
			out[j] += o->share[k] * p[j];
	}
}

/* What is known of a point goes by three steps: where it is, which way is out, and
 * how it moves.  Each is worked out when it is asked for, once in a pose. */
#define KNOWN(round, much) ((round) * 4 + (much))

static const Now *
where_is (LrgSurfaceDrops *self,
          guint            i)
{
	Now *q = &self->now[i];

	if (self->stamp[i] >= KNOWN (self->pose_round, 0))
		return q;
	if (self->stamp[i] > 0 && self->still < POSES)
	{
		Past *b = &self->past[i];

		memcpy (b->p[1], b->p[0], sizeof b->p[1]);
		memcpy (b->p[0], q->p, sizeof b->p[0]);
		b->round[1] = b->round[0];
		b->round[0] = self->stamp[i] / 4;
	}
	self->stamp[i] = KNOWN (self->pose_round, 0);
	place_point (self, &self->poses[0], i, q->p);
	return q;
}

static const Now *
faces_of (LrgSurfaceDrops *self,
          guint            i)
{
	const Pose *pose = &self->poses[0];
	Now        *q = &self->now[i];
	guint       k;
	guint       t;

	if (self->stamp[i] >= KNOWN (self->pose_round, 1))
		return q;
	(void) where_is (self, i);
	self->stamp[i] = KNOWN (self->pose_round, 1);
	if (!pose->posed)
	{
		/* it turns with the bones of the corner that says most here */
		const Origin *o = &self->origin[i];
		const guint   v = (guint) o->from[o->share[0] >= o->share[1] ? (o->share[0] >= o->share[2] ? 0 : 2) : o->share[1] >= o->share[2] ? 1 : 2];
		const gfloat *n = &self->rest_n[i * 3];
		const gfloat *m = pose->matrix;
		gfloat        s[3] = { n[0], n[1], n[2] };

		if (pose->n_bones > 0 && self->joints != NULL)
		{
			const guint16 *j = &self->joints[v * 4];
			const gfloat  *w = &self->weights[v * 4];
			gfloat         sum[3] = { 0.0f, 0.0f, 0.0f };

			for (t = 0; t < 4; t++)
			{
				const gfloat *b;

				if (w[t] <= 0.0f || j[t] >= pose->n_bones)
					continue;
				b = &pose->bones[j[t] * 16];
				for (k = 0; k < 3; k++)
					sum[k] += w[t] * (b[k] * n[0] + b[4 + k] * n[1] + b[8 + k] * n[2]);
			}
			if (DOT (sum, sum) > 1e-12f)
				memcpy (s, sum, sizeof s);
		}
		for (k = 0; k < 3; k++)
			q->n[k] = m[k] * s[0] + m[4 + k] * s[1] + m[8 + k] * s[2];
	}
	else
	{
		q->n[0] = q->n[1] = q->n[2] = 0.0f;
		for (t = self->tri_first[i]; t < self->tri_first[i + 1]; t++)
		{
			const guint32 *c = &self->tris[self->tri_of[t] * 3];
			const gfloat  *a = where_is (self, c[0])->p;
			const gfloat  *b = where_is (self, c[1])->p;
			const gfloat  *d = where_is (self, c[2])->p;
			const gfloat   d1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
			const gfloat   d2[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
			gfloat         n[3];

			cross (d1, d2, n);
			for (k = 0; k < 3; k++)
				q->n[k] += n[k];
		}
	}
	if (unit (q->n) < 1e-20f)
		q->n[1] = 1.0f;
	return q;
}

/* Where a point was in an older pose: most were asked for then, too. */
static void
was_at (const LrgSurfaceDrops *self,
        guint                  pose,
        guint                  i,
        gfloat                *p)
{
	const Past *b = &self->past[i];
	guint       k;

	for (k = 0; k < 2; k++)
		if (b->round[k] > 0 && b->round[k] == self->pose_at[pose])
		{
			memcpy (p, b->p[k], sizeof b->p[k]);
			return;
		}
	place_point (self, &self->poses[pose], i, p);
}

static const Now *
now_of (LrgSurfaceDrops *self,
        guint            i)
{
	Now    *q = &self->now[i];
	gfloat  p1[3];
	gfloat  p2[3];
	guint   k;

	if (self->stamp[i] >= KNOWN (self->pose_round, 2))
		return q;
	(void) faces_of (self, i);
	self->stamp[i] = KNOWN (self->pose_round, 2);
	memset (q->v, 0, sizeof q->v);
	memset (q->a, 0, sizeof q->a);
	if (self->n_poses < 2 || self->times[0] <= 0.0 || self->still >= POSES)
		return q;
	was_at (self, 1, i, p1);
	for (k = 0; k < 3; k++)
		q->v[k] = (q->p[k] - p1[k]) / (gfloat) self->times[0];
	if (self->n_poses < 3 || self->times[1] <= 0.0)
		return q;
	was_at (self, 2, i, p2);
	for (k = 0; k < 3; k++)
		q->a[k] = (q->v[k] - (p1[k] - p2[k]) / (gfloat) self->times[1]) * 2.0f / (gfloat) (self->times[0] + self->times[1]);
	if (!(DOT (q->a, q->a) < TOP_ACC * TOP_ACC))
	{
		memset (q->a, 0, sizeof q->a);
		memset (q->v, 0, sizeof q->v);
	}
	return q;
}

/* The poses move on: what was now is before. */
static void
pass_pose (LrgSurfaceDrops *self,
           gdouble          dt)
{
	const Pose oldest = self->poses[POSES - 1];
	guint      i;

	for (i = POSES - 1; i > 0; i--)
		self->poses[i] = self->poses[i - 1];
	self->times[1] = self->times[0];
	self->times[0] = dt;
	self->poses[0] = oldest;
	{
		Pose       *to = &self->poses[0];
		const Pose *from = &self->poses[1];

		memcpy (to->matrix, from->matrix, sizeof to->matrix);
		if (from->n_bones > 0)
		{
			to->bones = g_renew (gfloat, to->bones, from->n_bones * 16);
			memcpy (to->bones, from->bones, sizeof (gfloat) * 16 * from->n_bones);
		}
		to->n_bones = from->n_bones;
		if (from->posed)
		{
			if (to->positions == NULL)
				to->positions = g_new (gfloat, self->n_vertices * 3);
			memcpy (to->positions, from->positions, sizeof (gfloat) * 3 * self->n_vertices);
		}
		to->posed = from->posed;
	}
	self->n_poses = MIN (self->n_poses + 1, POSES);
}

/* ==========================================================================
 * The film
 * ========================================================================== */

/* What does not dry and is not drunk stays where the liquid was. */
static void
leave (LrgSurfaceDrops *self,
       guint            i,
       gdouble          stain,
       gdouble          volume)
{
	const gdouble own = volume * self->solids;

	if (!(stain + own > 0.0))
		return;
	self->residue += own;
	self->crust[i] += stain + own;
	self->crusted = TRUE;
}

static void
wet (LrgSurfaceDrops *self,
     guint            i,
     gdouble          volume,
     gdouble          stain,
     gfloat           fog)
{
	const gdouble all = self->film[i] + volume;

	if (!(volume > 0.0))
		return;
	self->fog[i] = (gfloat) ((self->fog[i] * self->film[i] + fog * volume) / all);
	self->film[i] = all;
	self->stain[i] += stain;
	self->naps[i] = 0;
	if (!self->wet[i])
	{
		self->moved[i] = self->film_time;
		self->wet[i] = 1;
		self->wets[self->n_wets++] = i;
	}
}

static void
wet_at (LrgSurfaceDrops *self,
        const Drop      *d,
        gdouble          volume,
        gdouble          stain)
{
	const guint32 *t = &self->tris[d->tri * 3];
	const gdouble  x = d->b[0];
	const gdouble  y = d->b[1];
	const gdouble  z = MAX (1.0 - x - y, 0.0);
	const gdouble  all = x + y + z;

	/* all of it, though the three shares are rounded */
	wet (self, t[0], volume * x / all, stain * x / all, 0.0f);
	wet (self, t[1], volume * y / all, stain * y / all, 0.0f);
	wet (self, t[2], volume * z / all, stain * z / all, 0.0f);
}

static gdouble
angle_at (const LrgSurfaceDrops *self,
          const gfloat          *what,
          gint                   tri,
          const gfloat          *b)
{
	const guint32 *t = &self->tris[tri * 3];
	gdouble        a = b[0] * what[t[0]] + b[1] * what[t[1]] + b[2] * what[t[2]];

	/* what is full of water is wetted by it */
	if (self->capacity > 0.0)
	{
		const gdouble full = (b[0] * self->soaked[t[0]] + b[1] * self->soaked[t[1]] + b[2] * self->soaked[t[2]]) / self->capacity;

		a *= 1.0 - 0.9 * CLAMP (full, 0.0, 1.0);
	}
	return a;
}

/* ==========================================================================
 * Drops
 * ========================================================================== */

static void
frame (LrgSurfaceDrops *self,
       Drop            *d)
{
	const guint32 *t = &self->tris[d->tri * 3];
	const Now     *q[3];
	gfloat         n[3];
	guint          k;
	guint          j;

	d->posed = self->pose_round;
	for (k = 0; k < 3; k++)
		q[k] = faces_of (self, t[k]);
	for (j = 0; j < 3; j++)
	{
		d->r[j] = d->b[0] * self->rest[t[0] * 3 + j] + d->b[1] * self->rest[t[1] * 3 + j] + d->b[2] * self->rest[t[2] * 3 + j];
		d->rn[j] = d->b[0] * self->rest_n[t[0] * 3 + j] + d->b[1] * self->rest_n[t[1] * 3 + j] + d->b[2] * self->rest_n[t[2] * 3 + j];
		d->p[j] = d->b[0] * q[0]->p[j] + d->b[1] * q[1]->p[j] + d->b[2] * q[2]->p[j];
		d->n[j] = d->b[0] * q[0]->n[j] + d->b[1] * q[1]->n[j] + d->b[2] * q[2]->n[j];
		d->e1[j] = q[1]->p[j] - q[0]->p[j];
		d->e2[j] = q[2]->p[j] - q[0]->p[j];
	}
	cross (d->e1, d->e2, n);
	if (unit (n) < 1e-20f)
		memcpy (n, q[0]->n, sizeof n);
	if (unit (d->n) < 1e-6f || DOT (d->n, n) < 0.1f)
		memcpy (d->n, n, sizeof n);
	if (unit (d->e1) < 1e-20f)
	{
		d->e1[0] = 1.0f;
		d->e1[1] = d->e1[2] = 0.0f;
	}
	cross (n, d->e1, d->e2);
	unit (d->e2);
}

/* The same, when it has not been done for this pose. */
static inline void
frame_once (LrgSurfaceDrops *self,
            Drop            *d)
{
	if (d->posed != self->pose_round)
		frame (self, d);
}

/* How the surface under it moves is asked for. */
static inline void
feel (LrgSurfaceDrops *self,
      const Drop      *d)
{
	guint k;

	for (k = 0; k < 3; k++)
		(void) now_of (self, self->tris[d->tri * 3 + k]);
}

static inline gint
cell_of (const gfloat *p)
{
	const gfloat s = 0.5f / COMMON;
	const gint   x = (gint) floorf (CLAMP (p[0] * s, -1e9f, 1e9f));
	const gint   y = (gint) floorf (CLAMP (p[1] * s, -1e9f, 1e9f));
	const gint   z = (gint) floorf (CLAMP (p[2] * s, -1e9f, 1e9f));

	return (gint) (hash ((guint32) x * 73856093u ^ (guint32) y * 19349663u ^ (guint32) z * 83492791u) & (GRID - 1));
}

static void
unlink_drop (LrgSurfaceDrops *self,
             gint             i)
{
	Drop   *d = &self->drops[i];
	gint32 *at;

	if (d->cell < 0)
		return;
	for (at = &self->grid[d->cell]; *at >= 0; at = &self->drops[*at].next)
		if (*at == i)
		{
			*at = d->next;
			break;
		}
	d->cell = -1;
}

static void
link_drop (LrgSurfaceDrops *self,
           gint             i)
{
	Drop      *d = &self->drops[i];
	const gint c = cell_of (d->r);

	if (d->cell == c)
		return;
	unlink_drop (self, i);
	d->cell = c;
	d->next = self->grid[c];
	self->grid[c] = i;
}

static void
kill_drop (LrgSurfaceDrops *self,
           gint             i)
{
	unlink_drop (self, i);
	self->drops[i].dead = 1;
	self->drops[i].volume = 0.0;
	self->n_dead++;
}

/* The capillary length that counts here, below 0 where weight pulls it off. */
static gdouble
length_here (LrgSurfaceDrops *self,
             const Drop      *d)
{
	const gfloat  g[3] = { self->gravity[0] - d->acc[0], self->gravity[1] - d->acc[1], self->gravity[2] - d->acc[2] };
	const gdouble on = -DOT (g, d->n);
	const gdouble l = sqrt (self->sigma / (self->rho * MAX (fabs (on), 1e-4)));

	return on < 0.0 ? -l : l;
}

/* The edge moves on when the drop is too steep there and back when it is too
 * flat; in between it stays. */
static void
settle_shape (LrgSurfaceDrops *self,
              Drop            *d,
              gdouble          l,
              gboolean         force)
{
	const gdouble a = angle_at (self, self->advancing, d->tri, d->b);
	const gdouble r = MIN (angle_at (self, self->receding, d->tri, d->b), a);
	gdouble       narrow;
	gdouble       wide;

	if (!force && fabs (d->volume - d->made_volume) < 0.01 * d->volume && fabs (1.0 / l - 1.0 / d->made_length) * d->radius < 0.02)
		return;
	d->made_volume = (gfloat) d->volume;
	d->made_length = (gfloat) l;
	lrg_sessile_get_shape (d->volume, a, l, &narrow, NULL);
	if (d->radius < narrow)
		d->radius = (gfloat) narrow;
	else
	{
		lrg_sessile_get_shape (d->volume, r, l, &wide, NULL);
		d->radius = (gfloat) MIN (d->radius, wide);
	}
	d->angle = (gfloat) CLAMP (lrg_sessile_get_angle (d->volume, d->radius, l), MIN (r, 2.0), MAX (a, 3.0));
	{
		gdouble h;

		lrg_sessile_get_shape (d->volume, d->angle, l, NULL, &h);
		d->height = (gfloat) h;
	}
}

static gint
find_common (LrgSurfaceDrops *self)
{
	guint i;

	for (i = 0; self->n_dead > 0 && i < self->n; i++)
		if (self->drops[i].dead)
		{
			self->n_dead--;
			return (gint) i;
		}
	return self->n < self->max ? (gint) self->n++ : -1;
}

static gboolean make_room (LrgSurfaceDrops *self);

/* A new drop, or film where there is no room for one.  Returns it, or -1. */
static gint
put (LrgSurfaceDrops *self,
     gint             tri,
     const gfloat    *b,
     gdouble          volume,
     gdouble          stain,
     const gfloat    *velocity)
{
	Drop  d;
	gint  i;
	guint k;

	memset (&d, 0, sizeof d);
	d.tri = tri;
	memcpy (d.b, b, sizeof d.b);
	if (volume < LEAST_DROP && volume > 0.0 && angle_at (self, self->receding, tri, b) > NEAR_ANGLE)
	{
		/* too fine to be kept one by one; on what they do not wet they are as dew */
		for (k = 0; k < 3; k++)
			wet (self, self->tris[tri * 3 + k], volume * b[k] / (b[0] + b[1] + b[2]), stain * b[k] / (b[0] + b[1] + b[2]), 1.0f);
		return -1;
	}
	if (volume < LEAST_DROP || angle_at (self, self->advancing, tri, b) < NEAR_ANGLE)
	{
		wet_at (self, &d, volume, stain);
		return -1;
	}
	i = find_common (self);
	if (i < 0 && !self->moving_on && make_room (self))
		i = find_common (self);
	if (i < 0)
	{
		wet_at (self, &d, volume, stain);
		return -1;
	}
	d.volume = volume;
	d.stain = stain;
	d.stretch = 1.0f;
	d.way[0] = 1.0f;
	d.number = ++self->numbers;
	d.fresh = 1;
	d.cell = -1;
	frame (self, &d);
	feel (self, &d);
	{
		const guint32 *t = &self->tris[tri * 3];

		for (k = 0; k < 3; k++)
			d.acc[k] = d.b[0] * self->now[t[0]].a[k] + d.b[1] * self->now[t[1]].a[k] + d.b[2] * self->now[t[2]].a[k];
		if (velocity != NULL)
		{
			gfloat w[3];

			for (k = 0; k < 3; k++)
				w[k] = velocity[k] - (d.b[0] * self->now[t[0]].v[k] + d.b[1] * self->now[t[1]].v[k] + d.b[2] * self->now[t[2]].v[k]);
			d.v[0] = CLAMP (DOT (w, d.e1), -TOP_SPEED, TOP_SPEED);
			d.v[1] = CLAMP (DOT (w, d.e2), -TOP_SPEED, TOP_SPEED);
			d.moves = d.v[0] != 0.0f || d.v[1] != 0.0f;
		}
	}
	/* it lands as wide as it is where it moves on, and draws back to where
	 * its edge holds */
	settle_shape (self, &d, length_here (self, &d), TRUE);
	self->drops[i] = d;
	link_drop (self, i);
	return i;
}

static void
fall_off (LrgSurfaceDrops *self,
          const gfloat    *p,
          const gfloat    *v,
          gdouble          volume,
          gdouble          stain)
{
	Falling *f;
	guint    i;

	if (!(volume > 0.0))
		return;
	if (self->n_fall >= MOST_AIR)
	{
		/* an old one: it is far away */
		guint oldest = self->numbers % self->n_fall;

		for (i = 1; i < 16; i++)
		{
			const guint j = (self->numbers + i * 257) % self->n_fall;

			if (self->fall[j].age > self->fall[oldest].age)
				oldest = j;
		}
		self->left += self->fall[oldest].volume;
		self->stain_left += self->fall[oldest].stain;
		self->fall[oldest] = self->fall[--self->n_fall];
	}
	f = &self->fall[self->n_fall++];
	f->volume = volume;
	f->stain = stain;
	memcpy (f->p, p, sizeof f->p);
	memcpy (f->v, v, sizeof f->v);
	f->age = 0.0f;
	f->number = ++self->numbers;
}

/* Along the surface by @way, over the sides of triangles.  FALSE when it came to
 * a side with nothing beyond. */
static gboolean
walk (LrgSurfaceDrops *self,
      Drop            *d,
      gfloat           x,
      gfloat           y)
{
	guint round;

	for (round = 0; round < 64; round++)
	{
		const guint32 *t = &self->tris[d->tri * 3];
		const gfloat  *p[3] = { self->now[t[0]].p, self->now[t[1]].p, self->now[t[2]].p };
		const gfloat   s1[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] };
		const gfloat   s2[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
		const gfloat   l = MAX (DOT (s1, d->e1), 1e-9f);
		const gfloat   x2 = DOT (s2, d->e1);
		const gfloat   y2 = MAX (DOT (s2, d->e2), 1e-9f);
		gfloat         c[3];
		gfloat         first = 1.0f;
		gint           out = -1;
		gint32         on;
		guint          k;

		c[2] = y / y2;
		c[1] = (x - c[2] * x2) / l;
		c[0] = -c[1] - c[2];
		for (k = 0; k < 3; k++)
			if (d->b[k] + c[k] < 0.0f && c[k] < 0.0f)
			{
				const gfloat s = MAX (d->b[k], 0.0f) / -c[k];

				if (s < first || out < 0)
				{
					first = MIN (s, 1.0f);
					out = (gint) k;
				}
			}
		for (k = 0; k < 3; k++)
			d->b[k] = MAX (d->b[k] + first * c[k], 0.0f);
		if (out < 0)
		{
			const gfloat sum = d->b[0] + d->b[1] + d->b[2];

			for (k = 0; k < 3; k++)
				d->b[k] /= sum;
			return TRUE;
		}
		on = self->beside[d->tri * 3 + out];
		d->b[out] = 0.0f;
		{
			const guint  ka = ((guint) out + 1) % 3;
			const guint  kb = ((guint) out + 2) % 3;
			const gfloat sum = MAX (d->b[ka] + d->b[kb], 1e-12f);
			gfloat       u[3] = { p[kb][0] - p[ka][0], p[kb][1] - p[ka][1], p[kb][2] - p[ka][2] };
			gfloat       m[3] = { p[out][0] - p[ka][0], p[out][1] - p[ka][1], p[out][2] - p[ka][2] };
			gfloat       up;
			gfloat       in[3][2];        /* along the side and over it: way, speed, direction */
			const gfloat vs[3][2] = { { x * (1.0f - first), y * (1.0f - first) }, { d->v[0], d->v[1] }, { d->way[0], d->way[1] } };

			d->b[ka] /= sum;
			d->b[kb] /= sum;
			unit (u);
			up = DOT (m, u);
			for (k = 0; k < 3; k++)
				m[k] = -(m[k] - up * u[k]);
			unit (m);
			for (k = 0; k < 3; k++)
			{
				const gfloat w[3] = { vs[k][0] * d->e1[0] + vs[k][1] * d->e2[0], vs[k][0] * d->e1[1] + vs[k][1] * d->e2[1],
					                  vs[k][0] * d->e1[2] + vs[k][1] * d->e2[2] };

				in[k][0] = DOT (w, u);
				in[k][1] = DOT (w, m);
			}
			if (on < 0)
			{
				/* along the rim, not over it */
				d->v[0] = in[1][0] * DOT (u, d->e1);
				d->v[1] = in[1][0] * DOT (u, d->e2);
				if (d->edge != 0 || round > 0)
				{
					d->edge = 1;
					return FALSE;
				}
				d->edge = 1;
				x = in[0][0] * DOT (u, d->e1);
				y = in[0][0] * DOT (u, d->e2);
				d->b[out] = 1e-6f;
				continue;
			}
			{
				const guint32  a = t[ka];
				const guint32  b = t[kb];
				const gfloat   ba = d->b[ka];
				const gfloat   bb = d->b[kb];
				const guint32 *s;
				guint          across = (guint) on & 3;
				const gfloat  *q;

				d->tri = on >> 2;
				s = &self->tris[d->tri * 3];
				for (k = 0; k < 3; k++)
					d->b[k] = k == across ? 0.0f : s[k] == a ? ba : s[k] == b ? bb : 0.0f;
				frame (self, d);
				q = self->now[s[across]].p;
				for (k = 0; k < 3; k++)
					m[k] = q[k] - self->now[a].p[k];
				up = DOT (m, u);
				for (k = 0; k < 3; k++)
					m[k] -= up * u[k];
				unit (m);
				for (k = 0; k < 3; k++)
				{
					const gfloat w[3] = { in[k][0] * u[0] + in[k][1] * m[0], in[k][0] * u[1] + in[k][1] * m[1], in[k][0] * u[2] + in[k][1] * m[2] };
					const gfloat a1 = DOT (w, d->e1);
					const gfloat a2 = DOT (w, d->e2);

					if (k == 0)
					{
						x = a1;
						y = a2;
					}
					else if (k == 1)
					{
						d->v[0] = a1;
						d->v[1] = a2;
					}
					else
					{
						d->way[0] = a1;
						d->way[1] = a2;
					}
				}
				d->b[across] = 1e-6f;
			}
		}
	}
	return TRUE;
}

static void
show (LrgSurfaceDrops *self,
      const Drop      *d,
      gboolean         speeds,       /* or that of the last time will do */
      LrgSurfaceDrop  *o)
{
	const guint32 *t = &self->tris[d->tri * 3];
	guint          k;

	if (speeds)
		feel (self, d);
	for (k = 0; k < 3; k++)
	{
		o->position[k] = d->p[k];
		o->normal[k] = d->n[k];
		o->velocity[k] = d->b[0] * self->now[t[0]].v[k] + d->b[1] * self->now[t[1]].v[k] + d->b[2] * self->now[t[2]].v[k] +
		                 d->v[0] * d->e1[k] + d->v[1] * d->e2[k];
		o->direction[k] = d->way[0] * d->e1[k] + d->way[1] * d->e2[k];
	}
	o->volume = (gfloat) d->volume;
	o->radius = d->radius;
	o->height = d->height;
	o->angle = d->angle;
	o->stretch = d->stretch;
	o->lean = d->lean;
	o->stain = (gfloat) (d->stain / MAX (d->volume, 1e-18));
	o->age = d->age;
	o->number = d->number;
}

/* ==========================================================================
 * What acts on drops
 * ========================================================================== */

static gdouble
rule_weight (LrgSurfaceDrops      *self,
             const LrgSurfaceDrop *drop,
             const gfloat         *rest,
             gdouble               dt,
             gfloat               *force,
             gfloat               *grip,
             gfloat               *drag,
             gpointer              user_data)
{
	const Drop  *d = user_data;
	const gfloat m = (gfloat) (self->rho * drop->volume);
	guint        k;

	/* the push of a surface that moves counts as weight does */
	for (k = 0; k < 3; k++)
		force[k] += m * (self->gravity[k] - d->acc[k]);
	return 0.0;
}

/* How hard the edge holds; from spot to spot it is different, always the same at
 * the same spot. */
static gdouble
rule_grip (LrgSurfaceDrops      *self,
           const LrgSurfaceDrop *drop,
           const gfloat         *rest,
           gdouble               dt,
           gfloat               *force,
           gfloat               *grip,
           gfloat               *drag,
           gpointer              user_data)
{
	const Drop   *d = user_data;
	const gdouble a = angle_at (self, self->advancing, d->tri, d->b);
	const gdouble r = MIN (angle_at (self, self->receding, d->tri, d->b), a);
	const gfloat  s = 1.0f / 0.0015f;
	const guint32 spot = hash ((guint32) (gint32) floorf (rest[0] * s) * 73856093u ^ (guint32) (gint32) floorf (rest[1] * s) * 19349663u ^
	                           (guint32) (gint32) floorf (rest[2] * s) * 83492791u);
	const gfloat  much = (gfloat) (spot & 0xffff) / 32768.0f - 1.0f;
	const gfloat  aside = (gfloat) (spot >> 16) / 32768.0f - 1.0f;
	const gfloat  hold = (gfloat) (lrg_sessile_get_grip (self->sigma, 2.0 * drop->radius, r, a) *
                                  (1.0 + self->unevenness * much) * self->law[LAW_GRIP] *
	                               (d->moves ? self->law[LAW_MOVING] : 1.0));
	guint         k;

	*grip += hold;
	/* it holds harder on one side: what runs turns there */
	if (d->moves)
	{
		gfloat side[3];

		cross (d->n, drop->direction, side);
		for (k = 0; k < 3; k++)
			force[k] += side[k] * aside * (gfloat) self->unevenness * hold;
	}
	return 0.0;
}

/* The friction in the wedge along the edge (de Gennes 1985), that of the rest of
 * it over the surface, and that of the edge itself, which does not go by viscosity:
 * of water it is most of all, without it water ran three times as fast as it was
 * measured to. */
static gdouble
rule_friction (LrgSurfaceDrops      *self,
               const LrgSurfaceDrop *drop,
               const gfloat         *rest,
               gdouble               dt,
               gfloat               *force,
               gfloat               *grip,
               gfloat               *drag,
               gpointer              user_data)
{
	const gdouble angle = MIN (drop->angle * G_PI / 180.0, 2.4);
	const gdouble r = drop->radius;

	*drag += (gfloat) (4.0 * r * self->law[LAW_EDGE] / self->law[LAW_RUN]);
	*drag += (gfloat) (3.0 * G_PI * self->eta * r * (SLIP / tan (0.5 * MAX (angle, 0.05)) * 0.5 + r / MAX (drop->height, 1e-6)) / self->law[LAW_RUN]);
	return 0.0;
}

/* Air that passes: its push grows with the square, and a drop holds up to 1.77
 * times as hard against it as against its weight.  Both numbers are those of
 * White and Schmucker 2020, who blew 220 drops off a plate. */
static gdouble
rule_wind (LrgSurfaceDrops      *self,
           const LrgSurfaceDrop *drop,
           const gfloat         *rest,
           gdouble               dt,
           gfloat               *force,
           gfloat               *grip,
           gfloat               *drag,
           gpointer              user_data)
{
	const Drop *d = user_data;
	gfloat      w[3];
	gfloat      n;
	gfloat      speed;
	gdouble     we;
	gdouble     push;
	guint       k;

	for (k = 0; k < 3; k++)
		w[k] = d->wind[k] - drop->velocity[k];
	/* only along the surface: right at it no air goes in or out */
	n = DOT (w, d->n);
	for (k = 0; k < 3; k++)
		w[k] -= n * d->n[k];
	speed = sqrtf (DOT (w, w));
	if (speed < 0.05f)
		return 0.0;
	/* near the surface it is slower; they had it full above a millimetre or so */
	speed *= drop->height / (drop->height + 2e-4f);
	we = AIR * speed * speed * drop->height / self->sigma;
	push = self->law[LAW_WIND] * 0.5 * AIR * speed * speed * 1.4 * drop->radius * drop->height + 6.0 * G_PI * AIR_THICK * 0.5 * drop->radius * speed;
	for (k = 0; k < 3; k++)
		force[k] += (gfloat) push * w[k] / MAX (sqrtf (DOT (w, w)), 1e-6f);
	*grip *= (gfloat) (1.0 + self->law[LAW_WIND_GRIP] * MIN (we / 4.0, 1.0));
	return 0.0;
}

static gdouble
rule_guides (LrgSurfaceDrops      *self,
             const LrgSurfaceDrop *drop,
             const gfloat         *rest,
             gdouble               dt,
             gfloat               *force,
             gfloat               *grip,
             gfloat               *drag,
             gpointer              user_data)
{
	const Drop    *d = user_data;
	const guint32 *t = &self->tris[d->tri * 3];
	gfloat         g[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat         along[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         s;
	gfloat         hold;
	gfloat         over[3];
	gfloat         l;
	guint          k;

	if (self->guides == NULL)
		return 0.0;
	/* they turn with the triangle: by its sides in rest and now */
	for (k = 0; k < 4; k++)
		g[k] = d->b[0] * self->guides[t[0] * 4 + k] + d->b[1] * self->guides[t[1] * 4 + k] + d->b[2] * self->guides[t[2] * 4 + k];
	if (g[3] <= 0.0f)
		return 0.0;
	{
		const gfloat *p = &self->rest[t[0] * 3];
		gfloat        e1[3];
		gfloat        e2[3];
		gfloat        n[3];

		for (k = 0; k < 3; k++)
		{
			e1[k] = self->rest[t[1] * 3 + k] - p[k];
			e2[k] = self->rest[t[2] * 3 + k] - p[k];
		}
		cross (e1, e2, n);
		unit (n);
		unit (e1);
		cross (n, e1, e2);
		for (k = 0; k < 3; k++)
			along[k] = DOT (g, e1) * d->e1[k] + DOT (g, e2) * d->e2[k];
	}
	if (unit (along) < 1e-6f)
		return 0.0;
	/* what pulls across them has to lift the edge over: they bear that much */
	s = DOT (force, along);
	for (k = 0; k < 3; k++)
		over[k] = force[k] - s * along[k];
	l = DOT (over, d->n);
	for (k = 0; k < 3; k++)
		over[k] -= l * d->n[k];
	l = sqrtf (DOT (over, over));
	hold = g[3] * (gfloat) self->sigma * 2.0f * drop->radius;
	for (k = 0; k < 3 && l > 0.0f; k++)
		force[k] -= over[k] * MIN (hold / l, 1.0f);
	return 0.0;
}

static void
rule_clear (gpointer data)
{
	Rule *r = data;

	if (r->destroy != NULL)
		r->destroy (r->data);
	g_free (r->name);
}

/* ==========================================================================
 * Drops together
 * ========================================================================== */

/* Whether two touch. */
static gboolean
touches (const Drop *a,
         const Drop *b)
{
	const gfloat d[3] = { b->r[0] - a->r[0], b->r[1] - a->r[1], b->r[2] - a->r[2] };
	const gfloat reach = a->radius + b->radius;
	const gfloat l2 = DOT (d, d);

	/* not through a finger or a cup */
	return l2 < reach * reach && DOT (a->rn, b->rn) > 0.2f;
}

static gint
find_beside (LrgSurfaceDrops *self,
             gint             i)
{
	const Drop  *d = &self->drops[i];
	const gfloat reach = d->radius + COMMON;
	const gint   r = MIN ((gint) ceilf (reach * 0.5f / COMMON), 4);
	gint         x;
	gint         y;
	gint         z;
	guint        k;

	for (z = -r; z <= r; z++)
		for (y = -r; y <= r; y++)
			for (x = -r; x <= r; x++)
			{
				const gfloat p[3] = { d->r[0] + (gfloat) x * 2.0f * COMMON, d->r[1] + (gfloat) y * 2.0f * COMMON, d->r[2] + (gfloat) z * 2.0f * COMMON };
				gint         j;

				for (j = self->grid[cell_of (p)]; j >= 0; j = self->drops[j].next)
					if (j != i && !self->drops[j].dead && touches (d, &self->drops[j]))
						return j;
			}
	for (k = 0; k < self->large->len; k++)
	{
		const gint j = g_array_index (self->large, gint, k);

		if (j != i && !self->drops[j].dead && touches (d, &self->drops[j]))
			return j;
	}
	return -1;
}

static gint
merge_into (LrgSurfaceDrops *self,
            Drop            *a,
            Drop            *b,
            gdouble          all,
            gfloat           share)
{
	const gfloat  d[3] = { (b->p[0] - a->p[0]) * share, (b->p[1] - a->p[1]) * share, (b->p[2] - a->p[2]) * share };
	const gfloat  v[3] = { b->v[0] * b->e1[0] + b->v[1] * b->e2[0], b->v[0] * b->e1[1] + b->v[1] * b->e2[1],
		                   b->v[0] * b->e1[2] + b->v[1] * b->e2[2] };
	const gfloat  apart = sqrtf (DOT (d, d)) / share;

	a->v[0] += share * (DOT (v, a->e1) - a->v[0]);
	a->v[1] += share * (DOT (v, a->e2) - a->v[1]);
	a->volume = all;
	a->stain += b->stain;
	a->shed += b->shed;
	a->shed_stain += b->shed_stain;
	a->radius = sqrtf (a->radius * a->radius + b->radius * b->radius);
	/* first as long as both, then it draws together */
	if (share > 0.05f)
	{
		const gfloat x = DOT (d, a->e1);
		const gfloat y = DOT (d, a->e2);
		const gfloat l = sqrtf (x * x + y * y);

		a->stretch = CLAMP (0.5f * (apart + a->radius + b->radius) / a->radius, a->stretch, 2.0f);
		if (l > 1e-9f && !a->moves)
		{
			a->way[0] = x / l;
			a->way[1] = y / l;
		}
	}
	/* the edge is on its way when two become one: that is when most begin to run */
	a->moves |= b->moves || share > 0.05f;
	a->fresh = 1;
	kill_drop (self, (gint) (b - self->drops));
	(void) walk (self, a, DOT (d, a->e1), DOT (d, a->e2));
	frame (self, a);
	settle_shape (self, a, length_here (self, a), TRUE);
	link_drop (self, (gint) (a - self->drops));
	return (gint) (a - self->drops);
}

/* The smaller one goes into the larger one; their middle and their way stay. */
static gint
merge (LrgSurfaceDrops *self,
       gint             i,
       gint             j)
{
	Drop         *a = &self->drops[self->drops[i].volume >= self->drops[j].volume ? i : j];
	Drop         *b = &self->drops[self->drops[i].volume >= self->drops[j].volume ? j : i];
	const gdouble all = a->volume + b->volume;
	const gfloat  share = (gfloat) (b->volume / all);

	/* one that rests may not have been looked at in this pose */
	frame_once (self, a);
	frame_once (self, b);
	return merge_into (self, a, b, all, share);
}

/* All places are taken: one of the smallest goes into the drop next to it, as it
 * would when the next rain hits it.  What is new must not lie as a film where
 * nothing but drops can be.  Not while a drop moves on: it may be that one. */
static gboolean
make_room (LrgSurfaceDrops *self)
{
	gint   some[24];
	guint  n = 0;
	gint   least = -1;
	gint   next = -1;
	gfloat best = 1e-4f;      /* m2: no further than a centimetre */
	gint   x;
	gint   y;
	gint   z;
	guint  i;
	guint  k;

	for (i = 0; i < G_N_ELEMENTS (some); i++)
	{
		const gint j = (gint) MIN ((guint) (roll (self) * self->n), self->n - 1);

		if (self->drops[j].dead)
			continue;
		some[n++] = j;
		if (least < 0 || self->drops[j].volume < self->drops[least].volume)
			least = j;
	}
	if (least < 0)
		return FALSE;
	/* so few on so much that none is that near: the two of these that are nearest */
	if (self->max * best < self->cdf[self->n_tris - 1])
	{
		best = 4.0f * (gfloat) self->cdf[self->n_tris - 1] / (gfloat) self->max;
		for (i = 0; i < n; i++)
			for (k = i + 1; k < n; k++)
			{
				const Drop  *d = &self->drops[some[i]];
				const Drop  *o = &self->drops[some[k]];
				const gfloat w[3] = { o->r[0] - d->r[0], o->r[1] - d->r[1], o->r[2] - d->r[2] };

				if (some[i] != some[k] && DOT (w, w) < best && DOT (o->rn, d->rn) > 0.2f)
				{
					best = DOT (w, w);
					least = some[i];
					next = some[k];
				}
			}
	}
	else
	{
		const Drop *d = &self->drops[least];

		for (z = -2; z <= 2; z++)
			for (y = -2; y <= 2; y++)
				for (x = -2; x <= 2; x++)
				{
					const gfloat p[3] = { d->r[0] + (gfloat) x * 2.0f * COMMON, d->r[1] + (gfloat) y * 2.0f * COMMON, d->r[2] + (gfloat) z * 2.0f * COMMON };
					gint         j;

					for (j = self->grid[cell_of (p)]; j >= 0; j = self->drops[j].next)
					{
						const Drop  *o = &self->drops[j];
						const gfloat w[3] = { o->r[0] - d->r[0], o->r[1] - d->r[1], o->r[2] - d->r[2] };

						if (j != least && !o->dead && DOT (w, w) < best && DOT (o->rn, d->rn) > 0.2f)
						{
							best = DOT (w, w);
							next = j;
						}
					}
				}
	}
	if (next < 0)
		return FALSE;
	(void) merge (self, least, next);
	return TRUE;
}

static void
look_around (LrgSurfaceDrops *self,
             gint             i)
{
	guint round;

	for (round = 0; round < 12; round++)
	{
		const gint j = find_beside (self, i);

		if (j < 0)
			break;
		i = merge (self, i, j);
	}
	self->drops[i].fresh = round == 12;
	self->drops[i].seen = self->drops[i].radius;
}

/* What the edge behind a drop cannot hold stays as a thread (the angle there
 * goes to nothing, Cox 1986 and Voinov 1976; as thick as Bretherton 1961 has
 * it), and that breaks into beads. */
static void
leave_trail (LrgSurfaceDrops *self,
             Drop            *d,
             gdouble          dt)
{
	const gdouble u = sqrt (d->v[0] * d->v[0] + d->v[1] * d->v[1]);
	const gdouble ca = self->eta * u / self->sigma;
	const gdouble r = angle_at (self, self->receding, d->tri, d->b) * G_PI / 180.0;
	const gdouble pull = 9.0 * ca * SLIP;
	gdouble       wide;
	gdouble       thick;
	gdouble       much;
	gdouble       s;
	gdouble       every;

	d->ran += (gfloat) (u * dt);
	if (pull <= r * r * r || u < 1e-5)
		return;
	wide = 2.0 * d->radius * sqrt (1.0 - r * r * r / pull);
	thick = MIN (1.34 * d->radius * pow (ca, 2.0 / 3.0), 0.3 * d->height);
	much = MIN (wide * thick * u * dt, 0.2 * d->volume);
	if (d->volume - much < LEAST_DROP)
		return;
	d->shed += (gfloat) much;
	d->shed_stain += (gfloat) (d->stain * much / d->volume);
	d->stain -= d->stain * much / d->volume;
	d->volume -= much;
	s = d->shed / MAX (d->ran, 1e-6f);
	/* Rayleigh and Plateau's length for half a thread of that section */
	every = 9.0 * sqrt (2.0 * s / G_PI);
	if (d->ran > every + 2.0 * d->radius * d->stretch && d->shed > 0.0f)
	{
		Drop         behind = *d;
		const gfloat l = d->radius * d->stretch + 0.5f * (gfloat) every;
		const gfloat film = 0.05f * d->shed;
		gint         i;

		wet_at (self, d, film, 0.05f * d->shed_stain);
		if (walk (self, &behind, -d->way[0] * l, -d->way[1] * l))
		{
			i = put (self, behind.tri, behind.b, d->shed - film, 0.95f * d->shed_stain, NULL);
			if (i >= 0)
			{
				/* a piece of the thread, that draws together */
				Drop        *n = &self->drops[i];
				const gfloat w[3] = { behind.way[0] * behind.e1[0] + behind.way[1] * behind.e2[0], behind.way[0] * behind.e1[1] + behind.way[1] * behind.e2[1],
					                  behind.way[0] * behind.e1[2] + behind.way[1] * behind.e2[2] };

				n->way[0] = DOT (w, n->e1);
				n->way[1] = DOT (w, n->e2);
				n->stretch = CLAMP (0.5f * (gfloat) every / n->radius, 1.0f, 4.0f);
			}
		}
		else
			wet_at (self, d, d->shed - film, 0.95f * d->shed_stain);
		d->shed = d->shed_stain = d->ran = 0.0f;
	}
}

static void
take_shed (Drop *d)
{
	d->volume += d->shed;
	d->stain += d->shed_stain;
	d->shed = d->shed_stain = d->ran = 0.0f;
}

/* Film under a drop and in its way goes into it. */
static void
sweep (LrgSurfaceDrops *self,
       Drop            *d,
       gdouble          travel,
       gdouble          dt)
{
	const guint32 *t = &self->tris[d->tri * 3];
	guint          k;

	for (k = 0; k < 3; k++)
	{
		const guint32 i = t[k];
		gdouble       share;

		if (self->crusted && self->crust[i] > 0.0)
		{
			/* a clean lane through dried mud */
			const gdouble there = MIN ((G_PI * d->radius * d->radius + 2.0 * d->radius * travel) * d->b[k] / self->area[i], 1.0);
			const gdouble up = there * (1.0 - exp (-self->law[LAW_WASH] * dt)) * self->crust[i];

			self->crust[i] -= up;
			d->stain += up;
		}
		if (self->film[i] <= 0.0)
			continue;
		share = MIN ((G_PI * d->radius * d->radius * MIN (dt / 0.1, 1.0) + 2.0 * d->radius * travel) * d->b[k] / self->area[i], 1.0);
		d->volume += share * self->film[i];
		d->stain += share * self->stain[i];
		self->film[i] -= share * self->film[i];
		self->stain[i] -= share * self->stain[i];
	}
}

/* ==========================================================================
 * A step of a drop
 * ========================================================================== */

/* A drop that lies as flat as this is none any more: the thing under it is wetted,
 * as cloth that is full.  It becomes film where it lies. */
static void
melt (LrgSurfaceDrops *self,
      gint             i)
{
	const guint parts = 16;
	const Drop  d = self->drops[i];
	guint       k;

	for (k = 0; k < parts; k++)
	{
		const gfloat r = d.radius * sqrtf (((gfloat) k + 0.5f) / (gfloat) parts);
		const gfloat a = 2.39996f * (gfloat) k;
		Drop         to = d;

		(void) walk (self, &to, r * cosf (a), r * sinf (a));
		wet_at (self, &to, (d.volume + d.shed) / parts, (d.stain + d.shed_stain) / parts);
	}
	kill_drop (self, i);
}

static void
step_drop (LrgSurfaceDrops *self,
           gint             i,
           gdouble          dt)
{
	Drop          *d = &self->drops[i];
	LrgSurfaceDrop view;
	gfloat         rest[3];
	gfloat         force[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         grip = 0.0f;
	gfloat         drag = 0.0f;
	gfloat         f[2];
	gfloat         pull;
	gdouble        gone = 0.0;
	gdouble        l;
	gdouble        m;
	guint          k;

	frame_once (self, d);
	l = length_here (self, d);
	settle_shape (self, d, l, FALSE);
	if (d->radius > COMMON && ((d->angle < NEAR_ANGLE && angle_at (self, self->advancing, d->tri, d->b) < 2.0 * NEAR_ANGLE) ||
	                           (d->moves && d->angle < 3.0 * NEAR_ANGLE && angle_at (self, self->advancing, d->tri, d->b) < 4.0 * NEAR_ANGLE)))
	{
		melt (self, i);
		return;
	}
	/* who grows meets others */
	if (d->radius > 1.005f * d->seen)
		d->fresh = 1;
	show (self, d, TRUE, &view);
	memcpy (rest, d->r, sizeof rest);
	for (k = 0; k < self->rules->len; k++)
	{
		const Rule *r = &g_array_index (self->rules, Rule, k);

		gone += r->func (self, &view, rest, dt, force, &grip, &drag, r->own ? (gpointer) d : r->data);
		d = &self->drops[i];
	}
	if (!is_sane (force, 3) || !isfinite (grip) || !isfinite (drag) || !isfinite (gone))
		return;
	if (gone > 0.0)
	{
		gone = MIN (gone, d->volume);
		self->drunk += gone;
		for (k = 0; k < 3; k++)
			leave (self, self->tris[d->tri * 3 + k], d->b[k] * d->stain * gone / d->volume, d->b[k] * gone);
		d->stain -= d->stain * gone / d->volume;
		d->volume -= gone;
		if (d->volume < LEAST_DROP)
		{
			take_shed (d);
			wet_at (self, d, d->volume, d->stain);
			kill_drop (self, i);
			return;
		}
	}
	m = self->rho * d->volume;

	/* Off the surface: by weight, by a jerk, or because it goes round a bend
	 * too fast.  Under something round the edge has to go further up, and holds
	 * less (the angle to the level is larger by the slope there). */
	{
		const guint32 *t = &self->tris[d->tri * 3];
		const gdouble  bend = MAX (d->b[0] * self->bend[t[0]] + d->b[1] * self->bend[t[1]] + d->b[2] * self->bend[t[2]], 0.0f);
		const gdouble  off = DOT (force, d->n) / m + (d->v[0] * d->v[0] + d->v[1] * d->v[1]) * bend;

		if (off > 0.0)
		{
			const gdouble a = angle_at (self, self->advancing, d->tri, d->b);
			const gdouble slope = asin (MIN (d->radius * bend, 1.0)) * 180.0 / G_PI;
			const gdouble most = lrg_sessile_get_most_hanging (a + slope, sqrt (self->sigma / (self->rho * off)));

			if (d->volume > most)
			{
				const gdouble share = lrg_sessile_get_falling_share (d->radius, d->volume);
				gfloat        p[3];

				for (k = 0; k < 3; k++)
					p[k] = d->p[k] + d->n[k] * d->height;
				fall_off (self, p, view.velocity, d->volume * share, d->stain * share);
				d->volume *= 1.0 - share;
				d->stain *= 1.0 - share;
				/* what stays draws back to where it was thickest */
				if (d->volume < LEAST_DROP)
				{
					take_shed (d);
					wet_at (self, d, d->volume, d->stain);
					kill_drop (self, i);
					return;
				}
				settle_shape (self, d, l, TRUE);
				link_drop (self, i);
				return;
			}
		}
	}

	f[0] = DOT (force, d->e1);
	f[1] = DOT (force, d->e2);
	pull = sqrtf (f[0] * f[0] + f[1] * f[1]);
	d->lean = grip > 0.0f ? MIN (pull / grip, 1.0f) : 1.0f;
	if (d->edge)
	{
		/* at a side it hangs by the edge it still has */
		gfloat step[2] = { 0.0f, 0.0f };
		Drop   there = *d;

		if (pull > 0.0f)
		{
			step[0] = f[0] / pull * 0.05f * d->radius;
			step[1] = f[1] / pull * 0.05f * d->radius;
		}
		there.edge = 0;
		there.v[0] = there.v[1] = 0.0f;
		(void) walk (self, &there, step[0], step[1]);
		if (!there.edge)
			d->edge = 0;
		else if (pull > G_PI * d->radius * self->sigma * lrg_sessile_get_falling_share (d->radius, d->volume))
		{
			const gdouble share = lrg_sessile_get_falling_share (d->radius, d->volume);
			gfloat        p[3];

			for (k = 0; k < 3; k++)
				p[k] = d->p[k] + (f[0] * d->e1[k] + f[1] * d->e2[k]) / pull * d->radius;
			fall_off (self, p, view.velocity, d->volume * share, d->stain * share);
			d->volume *= 1.0 - share;
			d->stain *= 1.0 - share;
			d->v[0] = d->v[1] = 0.0f;
			settle_shape (self, d, l, TRUE);
			return;
		}
	}
	if (!d->moves)
	{
		if (pull > 0.0f)
		{
			/* a drop at rest sags to where it is pulled */
			const gfloat t = MIN ((gfloat) dt * 10.0f, 1.0f) * d->lean;

			if (d->stretch < 1.1f)
			{
				d->way[0] += t * (f[0] / pull - d->way[0]);
				d->way[1] += t * (f[1] / pull - d->way[1]);
			}
		}
		if (pull <= grip)
		{
			sweep (self, d, 0.0, dt);
			d->stretch = 1.0f + (d->stretch - 1.0f) * (gfloat) exp (-dt / (0.01 + 20.0 * self->eta * d->radius / self->sigma));
			if (d->fresh)
				look_around (self, i);
			return;
		}
		d->moves = 1;
	}
	{
		/* m dv/dt = pull - grip against the way - drag v, all of it at once */
		gfloat        speed = sqrtf (d->v[0] * d->v[0] + d->v[1] * d->v[1]);
		const gdouble c = MAX (drag, 1e-9);
		const gdouble keep = exp (-MIN (c * dt / m, 50.0));
		gfloat        dir[2] = { speed > 1e-6f ? d->v[0] / speed : f[0] / MAX (pull, 1e-30f), speed > 1e-6f ? d->v[1] / speed : f[1] / MAX (pull, 1e-30f) };
		gfloat        v[2];
		gdouble       x[2];
		gfloat        way;
		guint         a;

		for (a = 0; a < 2; a++)
		{
			const gdouble to = (f[a] - grip * dir[a]) / c;

			v[a] = (gfloat) (to + (d->v[a] - to) * keep);
			x[a] = to * dt + (d->v[a] - to) * (1.0 - keep) * m / c;
		}
		/* grip stops, it does not turn round */
		if (pull <= grip && v[0] * dir[0] + v[1] * dir[1] <= 0.0f)
		{
			const gdouble slow = (grip - (f[0] * dir[0] + f[1] * dir[1])) / m;
			const gfloat  s = (gfloat) MIN (speed * speed / MAX (2.0 * slow, 1e-9), speed * dt);

			x[0] = dir[0] * s;
			x[1] = dir[1] * s;
			d->v[0] = d->v[1] = 0.0f;
			d->moves = 0;
			take_shed (d);
		}
		else
		{
			speed = sqrtf (v[0] * v[0] + v[1] * v[1]);
			if (speed > TOP_SPEED)
			{
				v[0] *= TOP_SPEED / speed;
				v[1] *= TOP_SPEED / speed;
				speed = TOP_SPEED;
			}
			d->v[0] = v[0];
			d->v[1] = v[1];
			if (speed > 1e-5f)
			{
				/* the drop turns with its way within its own length */
				const gfloat t = MIN (speed * (gfloat) dt / MAX (d->radius, 1e-5f), 1.0f);
				const gfloat s = d->way[0] * v[0] + d->way[1] * v[1] < 0.0f ? -1.0f : 1.0f;

				d->way[0] = s * d->way[0] + t * (v[0] / speed - s * d->way[0]);
				d->way[1] = s * d->way[1] + t * (v[1] / speed - s * d->way[1]);
			}
		}
		way = (gfloat) sqrt (x[0] * x[0] + x[1] * x[1]);
		{
			const gfloat s = sqrtf (d->way[0] * d->way[0] + d->way[1] * d->way[1]);

			if (s > 1e-6f)
			{
				d->way[0] /= s;
				d->way[1] /= s;
			}
			else
			{
				d->way[0] = 1.0f;
				d->way[1] = 0.0f;
			}
		}
		{
			const gdouble ca = self->eta * (way / dt) / self->sigma;
			const gfloat  want = 1.0f + (gfloat) MIN (8.0 * sqrt (ca), 1.2);

			d->stretch += (want - d->stretch) * (gfloat) (1.0 - exp (-dt / (0.01 + 20.0 * self->eta * d->radius / self->sigma)));
		}
		d->edge = 0;
		if (d->moves)
			leave_trail (self, d, dt);
		d = &self->drops[i];
		sweep (self, d, way, dt);
		if (!walk (self, d, (gfloat) x[0], (gfloat) x[1]))
			d->moves = d->v[0] * d->v[0] + d->v[1] * d->v[1] > 1e-8f;
		frame (self, d);
		link_drop (self, i);
		look_around (self, i);
	}
}

/* ==========================================================================
 * A step of the film
 * ========================================================================== */

/* Where liquid goes from a point when the film tears, -1 for nowhere: always the
 * same way, as the speck of dust there is.  Some places draw from far, others from
 * next to nothing, so no two beads are of one size. */
static gint
gathers_at (const LrgSurfaceDrops *self,
            guint                  i)
{
	gfloat  best = self->draws[i];
	gint    to = -1;
	guint   k;

	for (k = self->first[i]; k < self->first[i + 1]; k++)
		if (self->draws[self->near_[k]] > best)
		{
			best = self->draws[self->near_[k]];
			to = (gint) k;
		}
	return to;
}

static void
bead_at (LrgSurfaceDrops *self,
         guint            i)
{
	const guint32 beside = self->tri_first[i + 1] - self->tri_first[i];
	const guint32 tri = beside > 0 ? self->tri_of[self->tri_first[i] + self->chance[i] % beside] : 0;
	const gdouble volume = self->film[i];
	const gdouble stain = self->stain[i];
	const gfloat  x = 0.5f * (gfloat) (self->chance[i] >> 20) / 4096.0f;
	const gfloat  y = 0.5f * (gfloat) (self->chance[i] >> 8 & 4095) / 4096.0f;
	gfloat        b[3];
	guint         k;

	/* the tip of a triangle without area belongs to none: no drop can lie there */
	if (beside == 0)
		return;
	for (k = 0; k < 3; k++)
		b[k] = self->tris[tri * 3 + k] == i ? 1.0f - x - y : self->tris[tri * 3 + (k + 1) % 3] == i ? x : y;
	self->film[i] = self->stain[i] = 0.0;
	(void) put (self, (gint) tri, b, volume, stain, NULL);
}

static void
step_film (LrgSurfaceDrops *self,
           gdouble          step,
           gdouble          whole)       /* of all steps in the first, else 0 */
{
	const guint n = self->n_wets;
	guint       w;

	/* in the order they lie in memory: this goes through all of them */
	if (self->film_steps++ % 64 == 0 && n > 256)
	{
		guint i;

		for (i = w = 0; i < self->n_points; i++)
			if (self->wet[i])
				self->wets[w++] = i;
	}
	self->film_time += step;

	for (w = 0; w < n; w++)
	{
		const guint   i = self->wets[w];
		gdouble       h;
		const Now    *q;
		gfloat        g[3];
		gdouble       on;
		gdouble       out = 0.0;
		gdouble       a;
		gdouble       r;
		gdouble       share[64];
		guint         k;
		gint          to = -1;
		gdouble       back = 0.0;
		gdouble       dt = step;

		if (self->naps[i] > 0)
		{
			self->naps[i]--;
			continue;
		}
		h = self->film[i] / self->area[i];
		/* what is thinner than a wave of light holds on by itself */
		if (h < 4e-7 && self->change[i] <= 0.0)
		{
			self->moved[i] = self->film_time;
			self->naps[i] = 30;
			continue;
		}
		/* A thin film creeps: when it goes less than a twelfth of the way to the
		 * next point in eight steps, in four or in two, one of that length does. */
		if (self->fog[i] < 0.5f)
		{
			const gdouble slides = self->rho * 10.0 * h * h / (3.0 * self->eta);
			const gdouble way = 12.0 * MAX (slides, self->torn[i] ? self->retreat[i] : 0.0) * step / self->gap[i];
			const guint   rest = way * 8.0 < 1.0 ? 8 : way * 4.0 < 1.0 ? 4 : way * 2.0 < 1.0 ? 2 : 1;

			dt = self->film_time - self->moved[i];
			self->moved[i] = self->film_time;
			/* not all in the same step */
			self->naps[i] = (guint8) (rest - 1 - (rest > 1 && self->chance[i] % 4 == (self->film_steps & 3)));
		}
		else
			self->moved[i] = self->film_time;
		/* fine dew stays where it is until its beads touch */
		if (self->fog[i] >= 0.5f && h < 0.5 * TEAR)
		{
			if (whole > 0.0 && h > FOG_FULL * (0.5 + self->chance[i] / 4294967296.0) && roll (self) < 1.0 - exp (-2.0 * whole))
			{
				/* it draws in what is near, not what is all over the place of a point */
				const gdouble stays = 0.3 * self->film[i];
				const gdouble dirt = 0.3 * self->stain[i];

				self->film[i] -= stays;
				self->stain[i] -= dirt;
				bead_at (self, i);
				self->film[i] += stays;
				self->stain[i] += dirt;
			}
			continue;
		}
		/* and so does what is held between two surfaces, as long as it is thin */
		if (self->pressed != NULL && self->pressed[i] && h < 2e-4)
		{
			self->torn[i] = 0;
			continue;
		}
		q = now_of (self, i);
		for (k = 0; k < 3; k++)
			g[k] = self->gravity[k] - q->a[k];
		on = -DOT (g, q->n);
		a = self->advancing[i];
		r = MIN (self->receding[i], a);
		if (self->capacity > 0.0)
		{
			const gdouble full = CLAMP (self->soaked[i] / self->capacity, 0.0, 1.0);

			r *= 1.0 - full;
			a *= 1.0 - 0.9 * full;
		}

		/* A film lower than a puddle would be has holes that grow, from specks
		 * of dust and from where it is dry already, as fast as de Gennes 1985
		 * has it; a thin one has them everywhere. */
		if (r > NEAR_ANGLE && self->fog[i] < 0.5f)
		{
			const gdouble gap = self->gap[i];
			const gdouble wetted = r / MAX (self->receding[i], 1e-3f);
			const gdouble speed = self->retreat[i] * wetted * wetted * wetted;
			const gdouble puddle = self->puddle[i] * wetted;

			if (!self->torn[i] && h < puddle)
			{
				gboolean beside = h < TEAR;

				for (k = self->first[i]; k < self->first[i + 1] && !beside; k++)
					beside = self->torn[self->near_[k]] != 0;
				if (roll (self) < 1.0 - exp (-(SPECKS * self->area[i] + (beside ? speed / gap : 0.0)) * dt))
					self->torn[i] = 1;
			}
			else if (h > 1.5 * puddle)
				self->torn[i] = 0;
			if (self->torn[i])
			{
				to = gathers_at (self, i);
				back = MIN (speed * dt / gap, 0.9);
			}
		}

		/* so thin it does not slide, only draws together */
		if (self->rho * 30.0 * h * h / (3.0 * self->eta) < 1e-4 || self->yield > self->rho * 30.0 * h)
		{
			if (to >= 0 && back > 0.0)
			{
				const guint   j = self->near_[to];
				const gdouble v = back * self->film[i];
				const gdouble c = back * self->stain[i];

				self->change[i] -= v;
				self->change[j] += v;
				self->change_stain[i] -= c;
				self->change_stain[j] += c;
				if (!self->wet[j])
				{
					self->moved[j] = self->film_time;
					self->naps[j] = 0;
					self->wet[j] = 1;
					self->wets[self->n_wets++] = j;
					self->fog[j] = 0.0f;
				}
				continue;
			}
			out = 0.0;
		}
		else
		/* Nusselt: it slides by h3 g / 3 nu */
		for (k = self->first[i]; k < self->first[i + 1] && k - self->first[i] < G_N_ELEMENTS (share); k++)
		{
			const guint j = self->near_[k];
			const Now  *o = where_is (self, j);
			gfloat      d[3] = { o->p[0] - q->p[0], o->p[1] - q->p[1], o->p[2] - q->p[2] };
			gdouble     s;
			gdouble     flow = 0.0;

			(void) unit (d);
			s = self->rho * DOT (g, d);
			if (s > 0.0 && s * h > self->yield && !(self->fog[i] >= 0.5f))
			{
				const gdouble speed = MIN ((s - self->yield / h) * h * h / (3.0 * self->eta), 1.0);

				flow = speed * h * self->open[k] * dt;
			}
			if ((gint) k == to)
				flow += back * self->film[i];
			share[k - self->first[i]] = flow;
			out += flow;
		}
		if (out > 0.0)
		{
			/* it gets slower as it gets thinner: dh/dt = -k h^3, over all of the time */
			const gdouble c = out / self->film[i];
			const gdouble keep = MIN ((1.0 - 1.0 / sqrt (1.0 + 2.0 * c)) / c, 0.9 / c);

			for (k = self->first[i]; k < self->first[i + 1] && k - self->first[i] < G_N_ELEMENTS (share); k++)
			{
				const guint   j = self->near_[k];
				const gdouble v = share[k - self->first[i]] * keep;
				const gdouble c = self->stain[i] / self->film[i] * v;

				if (v <= 0.0)
					continue;
				self->change[i] -= v;
				self->change[j] += v;
				self->change_stain[i] -= c;
				self->change_stain[j] += c;
				if (!self->wet[j])
				{
					self->moved[j] = self->film_time;
					self->naps[j] = 0;
					self->wet[j] = 1;
					self->wets[self->n_wets++] = j;
					self->fog[j] = 0.0f;
				}
			}
		}
		if (a < NEAR_ANGLE)
		{
			/* What wets makes no beads, but it drips where it gathers: from below,
			 * and from a lower edge.  It hangs from a width of twice the capillary
			 * length: Tate 1864, and 0.6 of that falls (Harkins and Brown 1919).  That
			 * much over one point has more round it: a guess for what drips from a
			 * smooth ceiling, where up to 19 lengths cubed can hang. */
			const gdouble pull = sqrt (DOT (g, g));
			const gdouble length = pull > 0.01 ? sqrt (self->sigma / (self->rho * pull)) : 0.0;
			const gdouble most = 2.0 * G_PI * length * length * length;
			const gdouble there = MIN (self->film[i], self->film[i] + self->change[i]);

			if (length > 0.0 && there > most && (on < -0.1 * pull || self->rim[i]))
			{
				const gdouble drips = 0.6 * most;
				const gdouble dirt = self->stain[i] * drips / self->film[i];

				self->change[i] -= drips;
				self->change_stain[i] -= dirt;
				fall_off (self, q->p, q->v, drips, dirt);
			}
			continue;
		}
		if (self->film[i] < LEAST_DROP)
			continue;
		{
			const gdouble gap = self->gap[i];
			gdouble       rate = 0.0;

			if (to < 0 && back > 0.0)
				rate = back / dt;
			/* it hangs: Rayleigh and Taylor's waves, the fastest one */
			if (on < 0.0)
				rate = MAX (rate, 3.0 * self->rho * self->rho * on * on * h * h * h / (12.0 * self->sigma * self->eta));
			/* it stands: more than lies on so small a place is a drop */
			if (h > 0.2 * gap || (h > 3.0 * TEAR && out <= 0.02 * self->film[i]) || (self->rim[i] && h > TEAR))
				rate = MAX (rate, 10.0);
			if (rate > 0.0 && roll (self) < 1.0 - exp (-rate * dt))
			{
				/* only what is there now: what runs in or out is on its way */
				const gdouble left = MIN (self->change[i], 0.0);
				const gdouble left_stain = MIN (self->change_stain[i], 0.0);

				self->film[i] += left;
				self->stain[i] += left_stain;
				self->change[i] -= left;
				self->change_stain[i] -= left_stain;
				if (self->film[i] > LEAST_DROP)
					bead_at (self, i);
			}
		}
	}
	{
		guint kept = 0;

		for (w = 0; w < self->n_wets; w++)
		{
			const guint i = self->wets[w];

			if (self->change[i] == 0.0 && self->film[i] > 1e-18)
			{
				self->wets[kept++] = i;
				continue;
			}
			/* much more has come: it may go on at once */
			if (self->change[i] > 0.5 * self->film[i])
				self->naps[i] = 0;
			self->film[i] = self->film[i] + self->change[i];
			self->stain[i] = MAX (self->stain[i] + self->change_stain[i], 0.0);
			self->change[i] = self->change_stain[i] = 0.0;
			if (self->film[i] <= 1e-18)
			{
				/* rounding, a millionth of a millionth of a drop, stays in the sum */
				self->left += self->film[i];
				leave (self, i, self->stain[i], 0.0);
				self->film[i] = self->stain[i] = 0.0;
				self->fog[i] = 0.0f;
				self->wet[i] = 0;
			}
			else
				self->wets[kept++] = i;
		}
		self->n_wets = kept;
	}
}

/* ==========================================================================
 * Drinking, drying, dew, baths
 * ========================================================================== */

/* m2 grows by S2 a second, S the sorptivity: how much more after @dt, kg/m2. */
static gdouble
thirst (const LrgSurfaceDrops *self,
        guint                  i,
        gdouble                dt)
{
	const gdouble had = self->soaked[i];

	if (self->uptake <= 0.0)
		return 0.0;
	return MAX (MIN (sqrt (had * had + self->uptake * self->uptake * dt), self->capacity > 0.0 ? self->capacity : G_MAXDOUBLE) - had, 0.0);
}

static gdouble
drink_at (LrgSurfaceDrops *self,
          guint            i,
          gdouble          most,
          gdouble          dt)
{
	gdouble want = MIN (thirst (self, i, dt) * self->area[i], most * self->rho);

	if (want <= 0.0)
		return 0.0;
	if (self->drink != NULL)
	{
		const gdouble got = self->drink (&self->rest[i * 3], sqrt (self->area[i] / G_PI), want, self->drink_data);

		want = sane (got, 0.0, want, 0.0);
	}
	self->soaked[i] += (gfloat) (want / self->area[i]);
	return want / self->rho;
}

static void
drink_and_dry (LrgSurfaceDrops *self,
               gdouble          dt)
{
	const gdouble off = MAX (self->difference, 0.0) * self->transfer * dt / self->rho;   /* m3 by m2 */
	guint         w;
	guint         i;

	if (self->uptake <= 0.0 && off <= 0.0)
		return;
	for (w = 0; w < self->n_wets; w++)
	{
		const guint   p = self->wets[w];
		const gdouble drunk = drink_at (self, p, self->film[p], dt);
		const gdouble dried = MIN (off * self->area[p], MAX (self->film[p] - drunk, 0.0));

		/* what it had taken along stays with the rest until that is gone;
		 * what goes into the material takes its part there */
		if (drunk > 0.0)
		{
			const gdouble part = self->stain[p] * MIN (drunk / self->film[p], 1.0);

			self->stain[p] -= part;
			leave (self, p, part, 0.0);
		}
		leave (self, p, 0.0, drunk + dried);
		self->film[p] = MAX (self->film[p] - drunk - dried, 0.0);
		if (self->crusted && self->film[p] > TEAR * self->area[p])
		{
			const gdouble up = (1.0 - exp (-0.2 * self->law[LAW_WASH] * dt)) * self->crust[p];

			self->crust[p] -= up;
			self->stain[p] += up;
		}
		self->drunk += drunk;
		self->dried += dried;
	}
	for (i = 0; i < self->n; i++)
	{
		Drop          *d = &self->drops[i];
		const guint32 *t = &self->tris[d->tri * 3];
		gdouble        gone;
		gdouble        went = 0.0;
		guint          k;

		if (d->dead)
			continue;
		gone = 0.0;
		if (self->uptake > 0.0)
			for (k = 0; k < 3; k++)
			{
				/* as much of the point's ground as it covers */
				const gdouble share = MIN (G_PI * d->radius * d->radius * d->b[k] / self->area[t[k]], 1.0);

				went += drink_at (self, t[k], (d->volume - went) * share, dt) ;
			}
		if (off > 0.0)
			gone = MAX (lrg_sessile_get_drying (d->radius, d->angle, self->difference) * dt / self->rho, off * G_PI * d->radius * d->radius);
		went = MIN (went, d->volume);
		gone = MIN (gone, d->volume - went);
		for (k = 0; k < 3; k++)
			leave (self, t[k], d->b[k] * d->stain * went / d->volume, d->b[k] * (went + gone));
		d->stain -= d->stain * went / d->volume;
		d->volume -= went + gone;
		self->drunk += went;
		self->dried += gone;
		if (d->volume < LEAST_DROP)
		{
			take_shed (d);
			wet_at (self, d, d->volume, d->stain);
			kill_drop (self, (gint) i);
		}
	}
}

/* Dew is worked out four times a second, on all of the surface. */
static void
settle_dew (LrgSurfaceDrops *self,
            gdouble          dt)
{
	guint i;

	if (self->difference >= 0.0)
	{
		self->dew = 0.0;
		return;
	}
	self->dew += dt;
	if (self->dew < 0.25)
		return;
	{
		const gdouble h = -self->difference * self->transfer * self->dew / self->rho;

		self->dew = 0.0;
		for (i = 0; i < self->n_points; i++)
			if (!self->under[i])
			{
				/* what a torn film has left is no film any more */
				if (self->film[i] < 2e-6 * self->area[i])
				{
					self->fog[i] = 1.0f;
					self->torn[i] = 0;
				}
				wet (self, i, h * self->area[i], 0.0, 1.0f);
				self->added += h * self->area[i];
				self->dewed += h * self->area[i];
			}
	}
}

/* The level may go down along a wall as well as a thing come out of it: both
 * leave a film, by how fast one goes past the other. */
static void
bathe (LrgSurfaceDrops *self,
       gdouble          dt)
{
	const gboolean is = self->bath > -1e30f;
	const gboolean was = self->bath_was > -1e30f;
	const gdouble  rise = is && was ? (self->bath - self->bath_was) / dt : 0.0;
	guint          i;

	self->bath_was = self->bath;
	if (!is && !was)
		return;
	for (i = 0; i < self->n_points; i++)
	{
		const gboolean under = is && where_is (self, i)->p[1] < self->bath;

		if (under)
			self->torn[i] = 0;
		if (under && self->film[i] > 0.0)
		{
			self->left += self->film[i];
			self->stain_left += self->stain[i];
			self->film[i] = self->stain[i] = 0.0;
		}
		if (under && self->crusted && self->crust[i] > 0.0)
		{
			const gdouble off = (1.0 - exp (-0.2 * self->law[LAW_WASH] * dt)) * self->crust[i];

			self->crust[i] -= off;
			self->stain_left += off;
		}
		if (!under && self->under[i])
		{
			const Now    *q = now_of (self, i);
			/* one that is gone all at once ran out at a walking pace */
			const gdouble u = CLAMP (is ? fabs (q->v[1] - rise) : 0.1, 1e-4, 10.0);
			const gdouble ca = self->eta * u / self->sigma;
			const gdouble l = sqrt (self->sigma / (self->rho * 9.81));
			/* thin at first, and no thicker than its weight lets it */
			const gdouble h = MIN (0.944 * l * pow (ca, 2.0 / 3.0), sqrt (self->eta * u / (self->rho * 9.81)));

			wet (self, i, h * self->area[i], 0.0, 0.0f);
			self->added += h * self->area[i];
		}
		self->under[i] = under;
	}
	for (i = 0; i < self->n && is; i++)
	{
		Drop *d = &self->drops[i];

		if (d->dead)
			continue;
		frame_once (self, d);
		if (d->p[1] < self->bath)
		{
			take_shed (d);
			self->left += d->volume;
			self->stain_left += d->stain;
			kill_drop (self, (gint) i);
		}
	}
}

/* ==========================================================================
 * In the air, and shots
 * ========================================================================== */

typedef struct
{
	guint32 key;
	guint32 tri;
} Sorted;

static gint
by_key (gconstpointer a,
        gconstpointer b)
{
	const Sorted *x = a;
	const Sorted *y = b;

	return x->key != y->key ? (x->key < y->key ? -1 : 1) : (x->tri > y->tri) - (x->tri < y->tri);
}

/* The triangles along a curve that keeps near what is near (Morton 1966). */
static void
sort_tris (LrgSurfaceDrops *self)
{
	g_autofree Sorted *all = g_new (Sorted, self->n_tris);
	gfloat             lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat             wide = 1e-9f;
	guint              i;
	guint              k;
	guint              bit;

	for (i = 0; i < self->n_points; i++)
		for (k = 0; k < 3; k++)
			lo[k] = MIN (lo[k], self->rest[i * 3 + k]);
	for (i = 0; i < self->n_points; i++)
		for (k = 0; k < 3; k++)
			wide = MAX (wide, self->rest[i * 3 + k] - lo[k]);
	for (i = 0; i < self->n_tris; i++)
	{
		const guint32 *t = &self->tris[i * 3];

		all[i].key = 0;
		all[i].tri = i;
		for (k = 0; k < 3; k++)
		{
			const gfloat  x = (self->rest[t[0] * 3 + k] + self->rest[t[1] * 3 + k] + self->rest[t[2] * 3 + k]) / 3.0f - lo[k];
			const guint32 cell = (guint32) CLAMP (x / wide * 1023.0f, 0.0f, 1023.0f);

			for (bit = 0; bit < 10; bit++)
				all[i].key |= (cell >> bit & 1u) << (3 * bit + k);
		}
	}
	qsort (all, self->n_tris, sizeof *all, by_key);
	self->order = g_new (guint32, self->n_tris);
	for (i = 0; i < self->n_tris; i++)
		self->order[i] = all[i].tri;
}

/* A ball round a box. */
static void
ball_of (const gfloat *lo,
         const gfloat *hi,
         gfloat       *ball)
{
	guint k;

	ball[3] = 0.0f;
	for (k = 0; k < 3; k++)
	{
		const gfloat half = 0.5f * (hi[k] - lo[k]);

		ball[k] = 0.5f * (lo[k] + hi[k]);
		ball[3] += half * half * 1.0001f;
	}
}

static gboolean
passes (const gfloat *ball,
        const gfloat *from,
        const gfloat *d,
        gfloat        l2,
        gfloat        most)
{
	const gfloat m[3] = { ball[0] - from[0], ball[1] - from[1], ball[2] - from[2] };
	const gfloat t = CLAMP (DOT (m, d) / l2, 0.0f, most);
	const gfloat o[3] = { m[0] - t * d[0], m[1] - t * d[1], m[2] - t * d[2] };

	return DOT (o, o) <= ball[3];
}

/* The first triangle on the way, from its front. */
static gint
shoot (LrgSurfaceDrops *self,
       const gfloat    *from,
       const gfloat    *to,
       gfloat          *b,
       gfloat          *out_share)
{
	const gfloat d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat l2 = MAX (DOT (d, d), 1e-20f);
	const guint  n = (self->n_tris + CLUSTER - 1) / CLUSTER;
	const guint  n_groups = (n + GROUP - 1) / GROUP;
	gfloat      *groups;
	gfloat       best = 1.0f;
	gint         found = -1;
	guint        g;
	guint        c;
	guint        j;
	guint        k;

	if (self->balls == NULL)
	{
		sort_tris (self);
		self->balls = g_new (gfloat, (n + n_groups) * 4);
	}
	groups = &self->balls[n * 4];
	if (self->balls_round != self->pose_round)
	{
		self->balls_round = self->pose_round;
		for (k = 0; k < 3; k++)
		{
			self->all_lo[k] = G_MAXFLOAT;
			self->all_hi[k] = -G_MAXFLOAT;
		}
		for (g = 0; g < n_groups; g++)
		{
			gfloat glo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
			gfloat ghi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };

			for (c = g * GROUP; c < MIN ((g + 1) * GROUP, n); c++)
			{
				gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
				gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };

				for (j = c * CLUSTER * 3; j < MIN ((c + 1) * CLUSTER, self->n_tris) * 3; j++)
				{
					const gfloat *p = where_is (self, self->tris[self->order[j / 3] * 3 + j % 3])->p;

					for (k = 0; k < 3; k++)
					{
						lo[k] = MIN (lo[k], p[k]);
						hi[k] = MAX (hi[k], p[k]);
					}
				}
				ball_of (lo, hi, &self->balls[c * 4]);
				for (k = 0; k < 3; k++)
				{
					glo[k] = MIN (glo[k], lo[k]);
					ghi[k] = MAX (ghi[k], hi[k]);
				}
			}
			ball_of (glo, ghi, &groups[g * 4]);
			for (k = 0; k < 3; k++)
			{
				self->all_lo[k] = MIN (self->all_lo[k], glo[k]);
				self->all_hi[k] = MAX (self->all_hi[k], ghi[k]);
			}
		}
	}
	for (k = 0; k < 3; k++)
		if (MAX (from[k], to[k]) < self->all_lo[k] || MIN (from[k], to[k]) > self->all_hi[k])
			return -1;
	for (c = 0; c < n; c++)
	{
		if (c % GROUP == 0 && !passes (&groups[c / GROUP * 4], from, d, l2, best))
		{
			c += GROUP - 1;
			continue;
		}
		if (!passes (&self->balls[c * 4], from, d, l2, best))
			continue;
		for (j = c * CLUSTER; j < MIN ((c + 1) * CLUSTER, self->n_tris); j++)
		{
			const guint32  i = self->order[j];
			const guint32 *s = &self->tris[i * 3];
			const gfloat  *p = self->now[s[0]].p;
			const gfloat   e1[3] = { self->now[s[1]].p[0] - p[0], self->now[s[1]].p[1] - p[1], self->now[s[1]].p[2] - p[2] };
			const gfloat   e2[3] = { self->now[s[2]].p[0] - p[0], self->now[s[2]].p[1] - p[1], self->now[s[2]].p[2] - p[2] };
			const gfloat   r[3] = { from[0] - p[0], from[1] - p[1], from[2] - p[2] };
			gfloat         h[3];
			gfloat         a;
			gfloat         u;
			gfloat         v;
			gfloat         x;

			cross (d, e2, h);
			a = DOT (e1, h);
			if (a < 1e-20f)        /* from behind, or along it */
				continue;
			u = DOT (r, h) / a;
			if (u < 0.0f || u > 1.0f)
				continue;
			cross (r, e1, h);
			v = DOT (d, h) / a;
			if (v < 0.0f || u + v > 1.0f)
				continue;
			x = DOT (e2, h) / a;
			if (x < 0.0f || x > best)
				continue;
			best = x;
			found = (gint) i;
			b[0] = 1.0f - u - v;
			b[1] = u;
			b[2] = v;
		}
	}
	if (out_share != NULL)
		*out_share = best;
	return found;
}

/* A drop arrives.  One that is fast enough splashes, and a part of it flies on:
 * We^1/2 Re^1/4 above 57.7 (Mundo, Sommerfeld and Tropea 1995). */
static void
arrive (LrgSurfaceDrops *self,
        gint             tri,
        const gfloat    *b,
        gdouble          volume,
        gdouble          stain,
        const gfloat    *velocity)
{
	const guint32 *t = &self->tris[tri * 3];
	Drop           at;
	gfloat         v[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         into;
	gdouble        width;
	gdouble        k;
	guint          i;
	guint          j;

	memset (&at, 0, sizeof at);
	at.tri = tri;
	memcpy (at.b, b, sizeof at.b);
	frame (self, &at);
	feel (self, &at);
	for (i = 0; i < 3 && velocity != NULL; i++)
		v[i] = velocity[i] - (b[0] * self->now[t[0]].v[i] + b[1] * self->now[t[1]].v[i] + b[2] * self->now[t[2]].v[i]);
	into = -DOT (v, at.n);
	width = cbrt (6.0 * volume / G_PI);
	k = into > 0.0f ? sqrt (self->rho * into * into * width / self->sigma) * sqrt (sqrt (self->rho * into * width / self->eta)) : 0.0;
	if (k > self->law[LAW_SPLASH])
	{
		const gdouble share = MIN (0.0025 * (k - self->law[LAW_SPLASH]), 0.5);
		const guint   n = 3;

		/* the finest spray is gone with the wind */
		if (volume * share / n < SPRAY)
		{
			self->left += volume * share;
			self->stain_left += stain * share;
		}
		for (j = 0; j < n && volume * share / n >= SPRAY; j++)
		{
			const gfloat x = (gfloat) roll (self) * 2.0f * (gfloat) G_PI;
			const gfloat s = 0.25f * into;
			gfloat       out[3];
			gfloat       p[3];

			for (i = 0; i < 3; i++)
			{
				out[i] = velocity[i] - v[i] + v[i] + into * at.n[i] + s * (0.5f * at.n[i] + cosf (x) * at.e1[i] + sinf (x) * at.e2[i]);
				p[i] = at.p[i] + at.n[i] * (gfloat) width;
			}
			fall_off (self, p, out, volume * share / n, stain * share / n);
		}
		volume *= 1.0 - share;
		stain *= 1.0 - share;
	}
	/* of its way along the surface little is left when it has spread */
	for (i = 0; i < 3; i++)
		v[i] = (velocity != NULL ? velocity[i] - v[i] : 0.0f) + 0.2f * (v[i] + into * at.n[i]);
	(void) put (self, tri, b, volume, stain, v);
}

static void
fly (LrgSurfaceDrops *self,
     gdouble          dt)
{
	const gfloat g2 = DOT (self->gravity, self->gravity);
	gfloat       lowest = G_MAXFLOAT;      /* how far down it may be, times gravity */
	guint        i;

	if (self->balls != NULL && self->balls_round == self->pose_round && g2 > 1e-4f)
	{
		lowest = FAR_BELOW * sqrtf (g2);
		for (i = 0; i < 3; i++)
			lowest += self->gravity[i] * (self->gravity[i] > 0.0f ? self->all_hi[i] : self->all_lo[i]);
	}
	for (i = 0; i < self->n_fall;)
	{
		Falling      *f = &self->fall[i];
		const gdouble r = cbrt (0.75 * f->volume / G_PI);
		gfloat        wind[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        w[3];
		gfloat        to[3];
		gfloat        b[3];
		gdouble       speed;
		gdouble       c;
		gdouble       m = self->rho * f->volume;
		gint          tri;
		guint         k;

		if (self->wind != NULL)
			self->wind (f->p, wind, self->wind_data);
		if (!is_sane (wind, 3))
			memset (wind, 0, sizeof wind);
		for (k = 0; k < 3; k++)
			w[k] = f->v[k] - wind[k];
		speed = MAX (sqrt (DOT (w, w)), 1e-4);
		c = 0.5 * AIR * G_PI * r * r * speed * lrg_liquid_sphere_drag ((gfloat) (AIR * speed * 2.0 * r / AIR_THICK));
		for (k = 0; k < 3; k++)
		{
			const gdouble end = wind[k] + self->gravity[k] * m / c;
			const gdouble keep = exp (-MIN (c * dt / m, 50.0));
			const gdouble v = end + (f->v[k] - end) * keep;

			to[k] = (gfloat) (f->p[k] + end * dt + (f->v[k] - end) * (1.0 - keep) * m / c);
			f->v[k] = (gfloat) v;
		}
		f->age += (gfloat) dt;
		tri = f->age > 0.03f ? shoot (self, f->p, to, b, NULL) : -1;
		if (tri >= 0)
		{
			const Falling g = *f;

			self->fall[i] = self->fall[--self->n_fall];
			arrive (self, tri, b, g.volume, g.stain, g.v);
			continue;
		}
		if (!is_sane (to, 3) || (self->land != NULL && self->land (f->p, to, f->volume, f->v, self->land_data)) ||
		    (self->bath > -1e30f && to[1] < self->bath) || f->age > FAR_FALL || DOT (to, self->gravity) > lowest)
		{
			self->left += self->fall[i].volume;
			self->stain_left += self->fall[i].stain;
			self->fall[i] = self->fall[--self->n_fall];
			continue;
		}
		memcpy (f->p, to, sizeof to);
		i++;
	}
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

static void
new_pose (LrgSurfaceDrops *self)
{
	guint k;

	self->pose_round++;
	if (!self->fresh_pose)
	{
		pass_pose (self, self->times[0]);
		self->fresh_pose = TRUE;
		for (k = POSES - 1; k > 0; k--)
			self->pose_at[k] = self->pose_at[k - 1];
	}
	self->pose_at[0] = self->pose_round;
	self->serial++;
}

static void
drop_dead (LrgSurfaceDrops *self)
{
	guint i;
	guint kept = 0;

	if (self->n_dead == 0)
		return;
	for (i = 0; i < self->n; i++)
		if (!self->drops[i].dead)
			self->drops[kept++] = self->drops[i];
	self->n = kept;
	self->n_dead = 0;
	/* their numbers have changed */
	memset (self->grid, 0xff, sizeof (gint32) * GRID);
	for (i = 0; i < self->n; i++)
	{
		self->drops[i].cell = -1;
		link_drop (self, (gint) i);
	}
}

static gboolean
same_pose (const LrgSurfaceDrops *self,
           const Pose            *a,
           const Pose            *b)
{
	return memcmp (a->matrix, b->matrix, sizeof a->matrix) == 0 && a->n_bones == b->n_bones && a->posed == b->posed &&
	       (a->n_bones == 0 || memcmp (a->bones, b->bones, sizeof (gfloat) * 16 * a->n_bones) == 0) &&
	       (!a->posed || memcmp (a->positions, b->positions, sizeof (gfloat) * 3 * self->n_vertices) == 0);
}

static void
follow (LrgSurfaceDrops *self,
        gdouble          dt)
{
	guint i;

	for (i = 0; i < self->follows->len; i++)
	{
		const Follow f = g_array_index (self->follows, Follow, i);

		f.func (self, dt, f.data);
	}
}

void
lrg_surface_drops_advance (LrgSurfaceDrops *self,
                           gdouble          dt)
{
	guint  steps;
	guint  films;
	gboolean first = TRUE;
	guint  s;
	guint  i;
	gfloat fastest = 0.0f;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	dt = CLAMP (dt, 1e-6, 0.5);
	{
		const guint32 before = self->fresh_pose ? 0 : self->pose_round;

		new_pose (self);
		self->times[0] = dt;
		self->still = same_pose (self, &self->poses[0], &self->poses[1]) ? self->still + 1 : 0;
		/* what stands still is where it was, and without speed */
		if (self->still >= POSES && before > 0 && !self->jumped)
		{
			self->pose_round = before;
			self->pose_at[0] = self->pose_at[1];
		}
		if (self->jumped)
		{
			self->n_poses = 1;
			self->jumped = FALSE;
		}
	}
	bathe (self, dt);
	settle_dew (self, dt);
	if (self->n_dead == self->n && self->n_wets == 0 && self->n_fall == 0)
	{
		self->n = self->n_dead = 0;
		self->fresh_pose = FALSE;
		follow (self, dt);
		return;
	}
	self->calm = self->still >= POSES;
	if (!self->calm && self->n > 64)
	{
		/* some points tell whether any of it is shaken */
		const guint step = MAX (self->n_points / 24, 1);

		self->calm = TRUE;
		for (i = 0; i < self->n_points && self->calm; i += step)
		{
			const Now *q = now_of (self, i);

			self->calm = DOT (q->a, q->a) < 9.0f;
		}
	}
	for (i = 0; i < self->n; i++)
	{
		Drop          *d = &self->drops[i];
		const guint32 *t = &self->tris[d->tri * 3];
		gfloat         keep;
		guint          k;

		if (d->dead)
			continue;
		d->age += (gfloat) dt;
		/* one that rests, and is far from giving way, is looked at now and then */
		d->dozes = self->calm && !d->moves && !d->fresh && !d->edge && d->lean < EASY && d->age > 0.5f && fabsf ((gfloat) d->volume - d->made_volume) < 0.02f * d->made_volume && (d->number + self->frames) % DOZE != 0;
		if (d->dozes)
			continue;
		frame_once (self, d);
		feel (self, d);
		/* a jerk shorter than the drop needs to swing goes unfelt */
		keep = (gfloat) exp (-dt / MAX (sqrt (self->rho * d->volume / self->sigma), 0.002));
		for (k = 0; k < 3; k++)
		{
			const gfloat a = d->b[0] * self->now[t[0]].a[k] + d->b[1] * self->now[t[1]].a[k] + d->b[2] * self->now[t[2]].a[k];

			d->acc[k] = a + (d->acc[k] - a) * keep;
		}
		/* the wind does not change as fast as frames come */
		if (self->wind != NULL && ((d->number + self->frames) % 4 == 0 || d->age <= (gfloat) dt))
		{
			self->wind (d->p, d->wind, self->wind_data);
			if (!is_sane (d->wind, 3))
				memset (d->wind, 0, sizeof d->wind);
		}
		link_drop (self, (gint) i);
		fastest = MAX (fastest, sqrtf (d->v[0] * d->v[0] + d->v[1] * d->v[1]));
	}
	steps = (guint) CLAMP (MAX (ceil (dt / STEP), ceil (fastest * dt / 0.003)), 1.0, (gdouble) MOST_STEPS);
	films = MIN (steps, (guint) ceil (dt / STEP));
	for (s = 0; s < steps; s++)
	{
		const gdouble h = dt / steps;
		guint         n;

		g_array_set_size (self->large, 0);
		for (i = 0; i < self->n; i++)
			if (!self->drops[i].dead && self->drops[i].radius > COMMON)
				g_array_append_vals (self->large, &i, 1);
		n = self->n;
		self->moving_on = TRUE;
		for (i = 0; i < n; i++)
			/* those at rest once a frame */
			if (!self->drops[i].dead && ((s == 0 && !self->drops[i].dozes) || self->drops[i].moves || self->drops[i].fresh))
				step_drop (self, (gint) i, self->drops[i].moves ? h : self->calm ? dt * DOZE : dt);
		self->moving_on = FALSE;
		/* the film has less haste than the fastest drop */
		if (s * films / steps != (s + 1) * films / steps)
		{
			step_film (self, dt / films, first ? dt : 0.0);
			first = FALSE;
		}
	}
	drink_and_dry (self, dt);
	fly (self, dt);
	drop_dead (self);
	self->fresh_pose = FALSE;
	follow (self, dt);
	self->serial++;
	self->frames++;
}

/* ==========================================================================
 * Putting on and taking off
 * ========================================================================== */

static gboolean
nearest (LrgSurfaceDrops *self,
         const gfloat    *point,
         gfloat           reach,
         gint            *out_tri,
         gfloat          *out_b)
{
	gfloat best = reach * reach;
	gint   found = -1;
	guint  i;
	guint  k;

	for (i = 0; i < self->n_tris; i++)
	{
		const guint32 *t = &self->tris[i * 3];
		const gfloat  *p = where_is (self, t[0])->p;
		const gfloat  *q = where_is (self, t[1])->p;
		const gfloat  *r = where_is (self, t[2])->p;
		gfloat         ab[3];
		gfloat         ac[3];
		gfloat         ap[3];
		gfloat         d1;
		gfloat         d2;
		gfloat         b[3];
		gfloat         o[3];
		gboolean       away = FALSE;

		for (k = 0; k < 3; k++)
		{
			away |= MIN (p[k], MIN (q[k], r[k])) > point[k] + reach || MAX (p[k], MAX (q[k], r[k])) < point[k] - reach;
			ab[k] = q[k] - p[k];
			ac[k] = r[k] - p[k];
			ap[k] = point[k] - p[k];
		}
		if (away)
			continue;
		{
			/* the nearest point of a triangle: inside of it, or on a side */
			const gfloat aa = DOT (ab, ab);
			const gfloat bb = DOT (ab, ac);
			const gfloat cc = DOT (ac, ac);
			const gfloat det = aa * cc - bb * bb;

			d1 = DOT (ap, ab);
			d2 = DOT (ap, ac);
			b[1] = det > 0.0f ? (cc * d1 - bb * d2) / det : 0.0f;
			b[2] = det > 0.0f ? (aa * d2 - bb * d1) / det : 0.0f;
			if (b[1] < 0.0f || b[2] < 0.0f || b[1] + b[2] > 1.0f)
			{
				gfloat s[3][2];
				gfloat least = G_MAXFLOAT;
				guint  j;

				s[0][0] = aa > 0.0f ? CLAMP (d1 / aa, 0.0f, 1.0f) : 0.0f;
				s[0][1] = 0.0f;
				s[1][0] = 0.0f;
				s[1][1] = cc > 0.0f ? CLAMP (d2 / cc, 0.0f, 1.0f) : 0.0f;
				s[2][1] = aa + cc - 2.0f * bb > 0.0f ? CLAMP ((aa - bb - d1 + d2) / (aa + cc - 2.0f * bb), 0.0f, 1.0f) : 0.0f;
				s[2][0] = 1.0f - s[2][1];
				for (j = 0; j < 3; j++)
				{
					gfloat l;

					for (k = 0; k < 3; k++)
						o[k] = ap[k] - s[j][0] * ab[k] - s[j][1] * ac[k];
					l = DOT (o, o);
					if (l < least)
					{
						least = l;
						b[1] = s[j][0];
						b[2] = s[j][1];
					}
				}
			}
			b[0] = MAX (1.0f - b[1] - b[2], 0.0f);
		}
		for (k = 0; k < 3; k++)
			o[k] = ap[k] - b[1] * ab[k] - b[2] * ac[k];
		if (DOT (o, o) <= best)
		{
			best = DOT (o, o);
			found = (gint) i;
			memcpy (out_b, b, sizeof b);
		}
	}
	*out_tri = found;
	return found >= 0;
}

gboolean
lrg_surface_drops_add (LrgSurfaceDrops *self,
                       const gfloat    *point,
                       gfloat           reach,
                       gdouble          volume,
                       const gfloat    *velocity,
                       gfloat           stain)
{
	gfloat b[3];
	gint   tri;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);
	volume = sane (volume, 0.0, 1.0, 0.0);
	if (volume <= 0.0 || !is_sane (point, 3) || (velocity != NULL && !is_sane (velocity, 3)) ||
	    !nearest (self, point, (gfloat) sane (reach, 1e-6, 1e6, 0.01), &tri, b))
		return FALSE;
	self->added += volume;
	self->stain_added += volume * sane (stain, 0.0, 1e5, 0.0);
	(void) put (self, tri, b, volume, volume * sane (stain, 0.0, 1e5, 0.0), velocity);
	self->serial++;
	return TRUE;
}

gboolean
lrg_surface_drops_add_shot (LrgSurfaceDrops *self,
                            const gfloat    *from,
                            const gfloat    *to,
                            gdouble          volume,
                            const gfloat    *velocity,
                            gfloat           stain)
{
	gfloat b[3];
	gint   tri;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	g_return_val_if_fail (from != NULL && to != NULL && velocity != NULL, FALSE);
	volume = sane (volume, 0.0, 1.0, 0.0);
	if (volume <= 0.0 || !is_sane (from, 3) || !is_sane (to, 3) || !is_sane (velocity, 3))
		return FALSE;
	tri = shoot (self, from, to, b, NULL);
	if (tri < 0)
		return FALSE;
	self->added += volume;
	self->stain_added += volume * sane (stain, 0.0, 1e5, 0.0);
	arrive (self, tri, b, volume, volume * sane (stain, 0.0, 1e5, 0.0), velocity);
	self->serial++;
	return TRUE;
}

void
lrg_surface_drops_add_falling (LrgSurfaceDrops *self,
                               const gfloat    *position,
                               const gfloat    *velocity,
                               gdouble          volume,
                               gfloat           stain)
{
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (position != NULL);
	volume = sane (volume, 0.0, 1e-6, 0.0);
	stain = (gfloat) sane (stain, 0.0, 1e5, 0.0);
	if (volume <= 0.0 || !is_sane (position, 3) || (velocity != NULL && !is_sane (velocity, 3)))
		return;
	self->added += volume;
	self->stain_added += volume * stain;
	fall_off (self, position, velocity != NULL ? velocity : none, volume, volume * stain);
	self->serial++;
}

gdouble
lrg_surface_drops_add_film (LrgSurfaceDrops *self,
                            const gfloat    *center,
                            gfloat           radius,
                            gdouble          thickness,
                            gfloat           stain)
{
	gdouble all = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	thickness = sane (thickness, 0.0, 0.1, 0.0);
	stain = (gfloat) sane (stain, 0.0, 1e5, 0.0);
	if (thickness <= 0.0)
		return 0.0;
	for (i = 0; i < self->n_points; i++)
	{
		const gfloat *p = &self->rest[i * 3];

		if (center != NULL)
		{
			const gfloat d[3] = { p[0] - center[0], p[1] - center[1], p[2] - center[2] };

			if (!(DOT (d, d) <= radius * radius))
				continue;
		}
		wet (self, i, thickness * self->area[i], thickness * self->area[i] * stain, 0.0f);
		all += thickness * self->area[i];
	}
	self->added += all;
	self->stain_added += all * stain;
	self->serial++;
	return all;
}

/* Whether something stands between a place and where the rain comes from: a part
 * of the thing itself, or what a game knows of. */
static gboolean
is_sheltered (LrgSurfaceDrops *self,
              gint             tri,
              const gfloat    *b,
              const gfloat    *way)
{
	Drop   at;
	gfloat from[3];
	gfloat o[3];
	gfloat share;
	gfloat far;
	guint  k;

	memset (&at, 0, sizeof at);
	at.tri = tri;
	memcpy (at.b, b, sizeof at.b);
	frame (self, &at);
	/* as far as the thing is wide */
	far = 0.0f;
	for (k = 0; k < 3; k++)
		far += self->rest_size[k] * self->rest_size[k];
	far = MIN (sqrtf (far) * 1.5f + 0.1f, 100.0f);
	for (k = 0; k < 3; k++)
		from[k] = at.p[k] - way[k] * far;
	if (shoot (self, from, at.p, o, &share) >= 0 && (1.0f - share) * far > 0.002f)
		return TRUE;
	return self->shelter != NULL && self->shelter (at.p, way, self->shelter_data);
}

/* A place anywhere, each as likely as another. */
static gint
anywhere (LrgSurfaceDrops *self,
          gdouble          u,
          gdouble          v,
          gdouble          w,
          gfloat          *b)
{
	const gdouble want = u * self->cdf[self->n_tris - 1];
	guint         low = 0;
	guint         high = self->n_tris - 1;

	while (low < high)
	{
		const guint mid = (low + high) / 2;

		if (self->cdf[mid] < want)
			low = mid + 1;
		else
			high = mid;
	}
	v = sqrt (v);
	b[0] = (gfloat) (1.0 - v);
	b[1] = (gfloat) (v * (1.0 - w));
	b[2] = (gfloat) (v * w);
	return (gint) low;
}

gdouble
lrg_surface_drops_add_rain (LrgSurfaceDrops *self,
                            const gfloat    *velocity,
                            gdouble          rate,
                            gdouble          dt)
{
	gfloat  way[3];
	gdouble slope;
	gdouble mean;
	gdouble all = 0.0;
	gdouble want;
	gdouble much = 1.0;
	guint   n;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	g_return_val_if_fail (velocity != NULL, 0.0);
	rate = sane (rate, 0.0, 100.0, 0.0);
	dt = sane (dt, 0.0, 10.0, 0.0);
	if (rate <= 0.0 || dt <= 0.0 || !is_sane (velocity, 3))
		return 0.0;
	memcpy (way, velocity, sizeof way);
	if (unit (way) < 1e-6f)
		return 0.0;
	/* Marshall and Palmer: exp (-4.1 R^-0.21 D), D in mm and R in mm/h.  What
	 * arrives has the sizes D^3 exp, so a mean of D^3 of 120 / slope^3 in what
	 * is drawn from D^3 exp: many small ones, most of the water in large. */
	slope = 4.1 * pow (MAX (rate * 3600.0, 0.1), -0.21) * 1e3;
	mean = G_PI / 6.0 * 6.0 / (slope * slope * slope);
	want = rate * self->cdf[self->n_tris - 1] * dt / (self->rho * mean);
	/* no more than there is room for: each stands for several then */
	{
		const gdouble most = CLAMP (self->max / 40.0, 8.0, 4000.0);

		if (want > most)
		{
			much = want / most;
			want = most;
		}
	}
	n = (guint) (want + roll (self));
	for (i = 0; i < n; i++)
	{
		gfloat         b[3];
		const gint     tri = anywhere (self, roll (self), roll (self), roll (self), b);
		const gdouble  d = MIN (-log (1.0 - roll (self)) / slope, 0.007);
		const gdouble  volume = G_PI / 6.0 * d * d * d * much;
		const guint32 *t = &self->tris[tri * 3];
		gfloat         facing = 0.0f;

		for (k = 0; k < 3; k++)
			facing -= DOT (way, now_of (self, t[k])->n) * b[k];
		if (facing <= roll (self) || volume <= 0.0 || is_sheltered (self, tri, b, way))
			continue;
		self->added += volume;
		all += volume;
		arrive (self, tri, b, volume, 0.0, velocity);
	}
	self->serial++;
	return all;
}

gdouble
lrg_surface_drops_add_sweat (LrgSurfaceDrops *self,
                             gdouble          rate,
                             gdouble          pores,
                             gdouble          dt)
{
	gdouble all;
	gdouble volume;
	guint   n_pores;
	guint   n;
	guint   i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	rate = sane (rate, 0.0, 1.0, 0.0);
	dt = sane (dt, 0.0, 10.0, 0.0);
	pores = sane (pores, 1.0, 1e8, 2e5);
	all = rate * self->cdf[self->n_tris - 1] * dt / self->rho;
	if (all <= 0.0)
		return 0.0;
	n_pores = (guint) CLAMP (pores * self->cdf[self->n_tris - 1], 1.0, 4e9);
	/* a few of them at a time, each with what it gave since */
	n = MIN (n_pores, 64);
	volume = all / n;
	for (i = 0; i < n; i++)
	{
		const guint32 pore = (guint32) (roll (self) * n_pores);
		gfloat        b[3];
		const gint    tri = anywhere (self, hash (pore * 3 + 1) / 4294967296.0, hash (pore * 3 + 2) / 4294967296.0,
		                              hash (pore * 3 + 3) / 4294967296.0, b);

		(void) put (self, tri, b, volume, 0.0, NULL);
	}
	self->added += all;
	self->serial++;
	return all;
}

gdouble
lrg_surface_drops_wipe (LrgSurfaceDrops *self,
                        const gfloat    *center,
                        gfloat           radius)
{
	gdouble all = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	for (i = 0; i < self->n; i++)
	{
		Drop  *d = &self->drops[i];
		gfloat o[3];

		if (d->dead)
			continue;
		if (center != NULL)
		{
			frame_once (self, d);
			o[0] = d->p[0] - center[0];
			o[1] = d->p[1] - center[1];
			o[2] = d->p[2] - center[2];
			if (!(DOT (o, o) <= radius * radius))
				continue;
		}
		take_shed (d);
		all += d->volume;
		self->stain_left += d->stain;
		kill_drop (self, (gint) i);
	}
	for (i = 0; i < self->n_wets; i++)
	{
		const guint   w = self->wets[i];
		const gfloat *p = where_is (self, w)->p;

		if (center != NULL)
		{
			const gfloat o[3] = { p[0] - center[0], p[1] - center[1], p[2] - center[2] };

			if (!(DOT (o, o) <= radius * radius))
				continue;
		}
		all += self->film[w];
		self->stain_left += self->stain[w] + self->crust[w];
		self->crust[w] = 0.0;
		self->film[w] = self->stain[w] = 0.0;
	}
	self->left += all;
	self->serial++;
	return all;
}

/* Whether @p is over the triangle @a @b @c, or under it, by no more than @reach. */
static gboolean
is_over (const gfloat *p,
         const gfloat *a,
         const gfloat *b,
         const gfloat *c,
         gfloat        reach)
{
	const gfloat u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gfloat v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
	const gfloat o[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
	const gfloat n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
	const gfloat uu = DOT (u, u), uv = DOT (u, v), vv = DOT (v, v), ou = DOT (o, u), ov = DOT (o, v);
	const gfloat size = uu * vv - uv * uv, off = DOT (o, n);
	gfloat       s, t;

	if (!(size > 1e-20f) || off * off > reach * reach * size)
		return FALSE;
	s = (ou * vv - ov * uv) / size;
	t = (ov * uu - ou * uv) / size;
	return s >= 0.0f && t >= 0.0f && s + t <= 1.0f;
}

gdouble
lrg_surface_drops_wipe_along (LrgSurfaceDrops *self,
                              const gfloat    *from_near,
                              const gfloat    *from_far,
                              const gfloat    *to_near,
                              const gfloat    *to_far,
                              gfloat           reach,
                              gdouble          leaves)
{
	gdouble all = 0.0, stain = 0.0;
	gfloat  b[3];
	gint    tri;
	guint   i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	g_return_val_if_fail (from_near != NULL && from_far != NULL && to_near != NULL && to_far != NULL, 0.0);
	if (!is_sane (from_near, 3) || !is_sane (from_far, 3) || !is_sane (to_near, 3) || !is_sane (to_far, 3))
		return 0.0;
	reach = (gfloat) sane (reach, 1e-6, 1e6, 0.01);
	leaves = sane (leaves, 0.0, 1.0, 0.0);
	for (i = 0; i < self->n; i++)
	{
		Drop *d = &self->drops[i];

		if (d->dead)
			continue;
		frame_once (self, d);
		if (!is_over (d->p, from_near, from_far, to_far, reach) && !is_over (d->p, from_near, to_far, to_near, reach))
			continue;
		if (leaves > 0.0 && roll (self) < leaves)
			continue;
		take_shed (d);
		all += d->volume;
		stain += d->stain;
		kill_drop (self, (gint) i);
	}
	for (i = 0; i < self->n_wets; i++)
	{
		const guint   w = self->wets[i];
		const gfloat *p = where_is (self, w)->p;

		if (!is_over (p, from_near, from_far, to_far, reach) && !is_over (p, from_near, to_far, to_near, reach))
			continue;
		all += (1.0 - leaves) * self->film[w];
		stain += (1.0 - leaves) * self->stain[w];
		self->film[w] *= leaves;
		self->stain[w] *= leaves;
	}
	if (all <= 0.0)
	{
		self->stain_left += stain;
		return 0.0;
	}
	if (nearest (self, to_far, reach, &tri, b))
		(void) put (self, tri, b, all, stain, NULL);
	else
	{
		self->left += all;
		self->stain_left += stain;
	}
	self->serial++;
	return all;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

const LrgLiquid *
lrg_surface_drops_get_liquid (LrgSurfaceDrops *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), NULL);
	return self->liquid;
}

void
lrg_surface_drops_set_matrix (LrgSurfaceDrops *self,
                              const gfloat    *matrix)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (matrix != NULL);
	/* nothing new keeps what is known of the points */
	if (!is_sane (matrix, 16) || memcmp (self->poses[0].matrix, matrix, sizeof self->poses[0].matrix) == 0)
		return;
	new_pose (self);
	memcpy (self->poses[0].matrix, matrix, sizeof self->poses[0].matrix);
}

void
lrg_surface_drops_set_skin (LrgSurfaceDrops *self,
                            const gfloat    *palette,
                            guint            n_bones)
{
	Pose *p;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (palette != NULL && (n_bones > 4096 || !is_sane (palette, n_bones * 16)))
		return;
	p = &self->poses[0];
	if (p->n_bones == (palette != NULL ? n_bones : 0) && (p->n_bones == 0 || memcmp (p->bones, palette, sizeof (gfloat) * 16 * n_bones) == 0))
		return;
	new_pose (self);
	p = &self->poses[0];
	p->n_bones = palette != NULL ? n_bones : 0;
	if (p->n_bones > 0)
	{
		p->bones = g_renew (gfloat, p->bones, n_bones * 16);
		memcpy (p->bones, palette, sizeof (gfloat) * 16 * n_bones);
	}
}

gboolean
lrg_surface_drops_set_positions (LrgSurfaceDrops *self,
                                 const gfloat    *positions,
                                 guint            n_vertices)
{
	Pose *p;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	if (positions != NULL && (n_vertices != self->n_vertices || !is_sane (positions, n_vertices * 3)))
		return FALSE;
	p = &self->poses[0];
	if (p->posed == (positions != NULL) && (positions == NULL || memcmp (p->positions, positions, sizeof (gfloat) * 3 * n_vertices) == 0))
		return TRUE;
	new_pose (self);
	p = &self->poses[0];
	p->posed = positions != NULL;
	if (positions != NULL)
	{
		if (p->positions == NULL)
			p->positions = g_new (gfloat, self->n_vertices * 3);
		memcpy (p->positions, positions, sizeof (gfloat) * 3 * n_vertices);
	}
	return TRUE;
}

void
lrg_surface_drops_jump (LrgSurfaceDrops *self)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	self->jumped = TRUE;
	for (i = 0; i < self->n; i++)
		memset (self->drops[i].acc, 0, sizeof self->drops[i].acc);
}

void
lrg_surface_drops_set_angles (LrgSurfaceDrops *self,
                              gdouble          advancing,
                              gdouble          receding)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	lrg_surface_drops_set_angles_at (self, NULL, 0.0, advancing, receding);
}

/* What a film does at a point, by its receding angle. */
static void
know_film (LrgSurfaceDrops *self,
           guint            i)
{
	const gdouble t = self->receding[i] * G_PI / 180.0;

	self->puddle[i] = (gfloat) (2.0 * sqrt (self->sigma / (self->rho * 9.81)) * sin (0.5 * t));
	self->retreat[i] = (gfloat) (self->sigma / self->eta * t * t * t / (12.0 * G_SQRT2 * SLIP));
}

/* Where it is patchy an angle is a share of what it is on the whole; that before
 * liquid draws back differs twice as much, as it does on skin. */
static void
know_angles (LrgSurfaceDrops *self,
             guint            i)
{
	self->advancing[i] = self->whole[0][i] * self->patch[i];
	self->receding[i] = self->whole[1][i] * MAX (2.0f * self->patch[i] - 1.0f, 0.0f);
	know_film (self, i);
}

void
lrg_surface_drops_set_patches (LrgSurfaceDrops *self,
                               gdouble          size,
                               gdouble          spread)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	size = sane (size, 1e-4, 1e3, 0.02);
	spread = sane (spread, 0.0, 1.0, 0.0);
	for (i = 0; i < self->n_points; i++)
	{
		/* sharper than chance is: greasy here, clean there */
		const gfloat x = CLAMP (0.5f + 2.2f * (0.75f * cloudy (&self->rest[i * 3], (gfloat) size, 3) + 0.25f * cloudy (&self->rest[i * 3], 0.4f * (gfloat) size, 4) - 0.5f), 0.0f, 1.0f);

		self->patch[i] = 1.0f - (gfloat) spread * x;
		know_angles (self, i);
	}
	for (i = 0; i < self->n; i++)
		self->drops[i].made_volume = 0.0f;
}

void
lrg_surface_drops_set_angles_at (LrgSurfaceDrops *self,
                                 const gfloat    *center,
                                 gdouble          radius,
                                 gdouble          advancing,
                                 gdouble          receding)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	advancing = sane (advancing, 0.0, 178.0, 70.0);
	receding = sane (receding, 0.0, advancing, 0.6 * advancing);
	for (i = 0; i < self->n_points; i++)
	{
		const gfloat *p = &self->rest[i * 3];

		if (center != NULL)
		{
			const gfloat d[3] = { p[0] - center[0], p[1] - center[1], p[2] - center[2] };

			if (!(DOT (d, d) <= radius * radius))
				continue;
		}
		self->whole[0][i] = (gfloat) advancing;
		self->whole[1][i] = (gfloat) receding;
		know_angles (self, i);
	}
	for (i = 0; i < self->n; i++)
		self->drops[i].made_volume = 0.0f;
}

void
lrg_surface_drops_set_unevenness (LrgSurfaceDrops *self,
                                  gdouble          unevenness)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	self->unevenness = sane (unevenness, 0.0, 1.0, 0.25);
}

void
lrg_surface_drops_set_soaking (LrgSurfaceDrops *self,
                               gdouble          uptake,
                               gdouble          capacity)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	self->uptake = sane (uptake, 0.0, 100.0, 0.0);
	self->capacity = sane (capacity, 0.0, 1e5, 0.0);
	if (self->capacity <= 0.0)
		self->uptake = 0.0;
}

void
lrg_surface_drops_set_substance (LrgSurfaceDrops     *self,
                                 LrgSubstanceAskFunc  ask,
                                 gpointer             substance,
                                 gdouble              thickness)
{
	const gdouble warm = 293.15;
	gdouble       angle;
	gdouble       spread;
	gdouble       uptake;
	gdouble       holds;
	gdouble       density;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (ask != NULL);
	angle = ask (substance, "water-angle", warm, 0.0, 0.0);
	spread = ask (substance, "water-angle-spread", warm, 0.0, 0.0);
	uptake = ask (substance, "water-uptake", warm, 0.0, 0.0);
	holds = ask (substance, "water-capacity", warm, 0.0, 0.0);
	density = ask (substance, "density", warm, 0.0, 0.0);
	if (isfinite (angle))
	{
		/* "water-angle" is that before water moves on, and by the spread
		 * smaller is that before it draws back.  What is not known is taken as
		 * three tenths of it. */
		const gdouble back = MAX (angle - (isfinite (spread) ? MAX (spread, 0.0) : 0.3 * angle), 0.0);

		lrg_surface_drops_set_angles (self, lrg_sessile_get_angle_of (self->liquid, angle), lrg_sessile_get_angle_of (self->liquid, back));
	}
	if (isfinite (uptake) && isfinite (holds) && isfinite (density) && isfinite (thickness))
	{
		/* Washburn: liquids go in as sqrt (sigma / eta); 72.8 and 1.0 for water */
		const gdouble as_water = sqrt (self->sigma / 0.0728 * 0.001002 / self->eta);

		lrg_surface_drops_set_soaking (self, uptake * as_water, holds * density * MAX (thickness, 0.0));
	}
}

void
lrg_surface_drops_set_drink (LrgSurfaceDrops          *self,
                             LrgSurfaceDropsDrinkFunc  func,
                             gpointer                  user_data,
                             GDestroyNotify            destroy)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (self->drink_destroy != NULL)
		self->drink_destroy (self->drink_data);
	self->drink = func;
	self->drink_data = user_data;
	self->drink_destroy = destroy;
}

void
lrg_surface_drops_set_solids (LrgSurfaceDrops *self,
                              gdouble          solids)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	self->solids = sane (solids, 0.0, self->rho, 0.0);
}

gdouble
lrg_surface_drops_get_solids (LrgSurfaceDrops *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	return self->solids;
}

gboolean
lrg_surface_drops_set_constant (LrgSurfaceDrops *self,
                                const gchar     *name,
                                gdouble          value)
{
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	for (i = 0; i < N_LAWS; i++)
	{
		if (strcmp (laws[i].name, name) != 0)
			continue;
		value = sane (value, laws[i].least, laws[i].most, laws[i].real);
		if (value == self->law[i])
			return TRUE;
		self->law[i] = value;
		for (k = 0; k < self->n_points; k++)
			know_film (self, k);
		return TRUE;
	}
	return FALSE;
}

gdouble
lrg_surface_drops_get_constant (LrgSurfaceDrops *self,
                                const gchar     *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), NAN);
	g_return_val_if_fail (name != NULL, NAN);
	for (i = 0; i < N_LAWS; i++)
		if (strcmp (laws[i].name, name) == 0)
			return self->law[i];
	return NAN;
}

const SurfaceDropsLaw *
_lrg_surface_drops_list_laws (guint *out_n)
{
	*out_n = N_LAWS;
	return laws;
}

void
lrg_surface_drops_set_shelter (LrgSurfaceDrops            *self,
                               LrgSurfaceDropsShelterFunc  func,
                               gpointer                    user_data,
                               GDestroyNotify              destroy)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (self->shelter_destroy != NULL)
		self->shelter_destroy (self->shelter_data);
	self->shelter = func;
	self->shelter_data = user_data;
	self->shelter_destroy = destroy;
}

void
_lrg_surface_drops_set_follow (LrgSurfaceDrops        *self,
                               SurfaceDropsFollowFunc  func,
                               gpointer                data,
                               GDestroyNotify          destroy)
{
	guint i;

	for (i = 0; i < self->follows->len; i++)
	{
		const Follow old = g_array_index (self->follows, Follow, i);

		if (old.func != func)
			continue;
		g_array_remove_index (self->follows, i);
		if (old.destroy != NULL)
			old.destroy (old.data);
		break;
	}
	if (data != NULL)
	{
		const Follow f = { func, data, destroy };

		g_array_append_val (self->follows, f);
	}
}

gpointer
_lrg_surface_drops_get_follow (LrgSurfaceDrops        *self,
                               SurfaceDropsFollowFunc  func)
{
	guint i;

	for (i = 0; i < self->follows->len; i++)
		if (g_array_index (self->follows, Follow, i).func == func)
			return g_array_index (self->follows, Follow, i).data;
	return NULL;
}

gboolean
lrg_surface_drops_set_guides (LrgSurfaceDrops *self,
                              const gfloat    *guides,
                              guint            n_vertices)
{
	guint i;
	guint k;
	guint j;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	if (guides != NULL && (n_vertices != self->n_vertices || !is_sane (guides, n_vertices * 4)))
		return FALSE;
	g_clear_pointer (&self->guides, g_free);
	if (guides == NULL)
		return TRUE;
	self->guides = g_new0 (gfloat, self->n_points * 4);
	for (i = 0; i < self->n_points; i++)
		for (k = 0; k < 3; k++)
			for (j = 0; j < 4; j++)
				self->guides[i * 4 + j] += self->origin[i].share[k] * guides[self->origin[i].from[k] * 4 + (gint) j];
	return TRUE;
}

static void
add_rule (LrgSurfaceDrops         *self,
          const gchar             *name,
          LrgSurfaceDropsRuleFunc  func,
          gpointer                 user_data,
          GDestroyNotify           destroy,
          gboolean                 own)
{
	Rule  rule = { g_strdup (name), func, user_data, destroy, own };
	guint i;

	for (i = 0; i < self->rules->len; i++)
		if (g_strcmp0 (g_array_index (self->rules, Rule, i).name, name) == 0)
		{
			if (func == NULL)
			{
				g_free (rule.name);
				g_array_remove_index (self->rules, i);
				return;
			}
			rule_clear (&g_array_index (self->rules, Rule, i));
			g_array_index (self->rules, Rule, i) = rule;
			return;
		}
	if (func == NULL)
		g_free (rule.name);
	else
		g_array_append_val (self->rules, rule);
}

void
lrg_surface_drops_add_rule (LrgSurfaceDrops         *self,
                            const gchar             *name,
                            LrgSurfaceDropsRuleFunc  func,
                            gpointer                 user_data,
                            GDestroyNotify           destroy)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (name != NULL);
	add_rule (self, name, func, user_data, destroy, FALSE);
}

typedef struct
{
	LrgSurfaceDropsPullFunc func;
	gpointer                data;
	GDestroyNotify          destroy;
} Puller;

static void
puller_free (gpointer data)
{
	Puller *p = data;

	if (p->destroy != NULL)
		p->destroy (p->data);
	g_free (p);
}

static gdouble
rule_pull (LrgSurfaceDrops      *self,
           const LrgSurfaceDrop *drop,
           const gfloat         *rest,
           gdouble               dt,
           gfloat               *force,
           gfloat               *grip,
           gfloat               *drag,
           gpointer              user_data)
{
	Puller             *p = user_data;
	LrgSurfaceDropsPull pull = { force[0], force[1], force[2], *grip, *drag, 0.0 };

	p->func (self, drop, rest[0], rest[1], rest[2], dt, &pull, p->data);
	force[0] = pull.x;
	force[1] = pull.y;
	force[2] = pull.z;
	*grip = pull.grip;
	*drag = pull.drag;
	return pull.drunk;
}

void
lrg_surface_drops_add_pull (LrgSurfaceDrops         *self,
                            const gchar             *name,
                            LrgSurfaceDropsPullFunc  func,
                            gpointer                 user_data,
                            GDestroyNotify           destroy)
{
	Puller *p;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (name != NULL && func != NULL);
	p = g_new0 (Puller, 1);
	p->func = func;
	p->data = user_data;
	p->destroy = destroy;
	add_rule (self, name, rule_pull, p, puller_free, FALSE);
}

void
lrg_surface_drops_set_gravity (LrgSurfaceDrops *self,
                               const gfloat    *gravity)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (gravity != NULL);
	if (is_sane (gravity, 3))
		memcpy (self->gravity, gravity, sizeof self->gravity);
}

void
lrg_surface_drops_set_wind (LrgSurfaceDrops    *self,
                            LrgAirVelocityFunc  func,
                            gpointer            user_data,
                            GDestroyNotify      destroy)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	self->wind = func;
	self->wind_data = user_data;
	self->wind_destroy = destroy;
	for (i = 0; i < self->n; i++)
		memset (self->drops[i].wind, 0, sizeof self->drops[i].wind);
}

void
lrg_surface_drops_set_air (LrgSurfaceDrops *self,
                           gdouble          difference,
                           gdouble          transfer)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	self->difference = sane (difference, -10.0, 10.0, 0.0);
	self->transfer = sane (transfer, 0.0, 10.0, 0.0);
}

gdouble
lrg_surface_drops_get_vapour_difference (gdouble surface_temperature,
                                         gdouble air_temperature,
                                         gdouble humidity)
{
	const gdouble t[2] = { sane (surface_temperature, 200.0, 640.0, 293.15), sane (air_temperature, 200.0, 640.0, 293.15) };
	gdouble       c[2];
	guint         i;

	/* Magnus, with the numbers of Alduchov and Eskridge 1996, and the law of
	 * gases: 461.5 J/(kg K) for steam */
	for (i = 0; i < 2; i++)
		c[i] = 610.94 * exp (17.625 * (t[i] - 273.15) / (t[i] - 273.15 + 243.04)) / (461.5 * t[i]);
	return c[0] - sane (humidity, 0.0, 1.5, 0.5) * c[1];
}

void
lrg_surface_drops_set_bath (LrgSurfaceDrops *self,
                            gfloat           level)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (isnan (level))
		return;
	self->bath = level;
}

void
lrg_surface_drops_set_land (LrgSurfaceDrops         *self,
                            LrgSurfaceDropsLandFunc  func,
                            gpointer                 user_data,
                            GDestroyNotify           destroy)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	if (self->land_destroy != NULL)
		self->land_destroy (self->land_data);
	self->land = func;
	self->land_data = user_data;
	self->land_destroy = destroy;
}

static const LrgSurfaceDrop *
list_drops (LrgSurfaceDrops *self,
            gboolean         speeds,
            guint           *out_n)
{
	guint i;

	g_array_set_size (self->out, 0);
	for (i = 0; i < self->n; i++)
	{
		Drop          *d = &self->drops[i];
		LrgSurfaceDrop o;

		if (d->dead)
			continue;
		frame_once (self, d);
		show (self, d, speeds, &o);
		g_array_append_val (self->out, o);
	}
	*out_n = self->out->len;
	return self->out->len > 0 ? (const LrgSurfaceDrop *) (gpointer) self->out->data : NULL;
}

const LrgSurfaceDrop *
lrg_surface_drops_get_drops (LrgSurfaceDrops *self,
                             guint           *out_n)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), NULL);
	g_return_val_if_fail (out_n != NULL, NULL);
	return list_drops (self, TRUE, out_n);
}

const LrgSurfaceDrop *
_lrg_surface_drops_get_shapes (LrgSurfaceDrops *self,
                               guint           *out_n)
{
	return list_drops (self, FALSE, out_n);
}

const LrgSurfaceDrop *
lrg_surface_drops_get_falling (LrgSurfaceDrops *self,
                               guint           *out_n)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), NULL);
	g_return_val_if_fail (out_n != NULL, NULL);
	g_array_set_size (self->out_fall, 0);
	for (i = 0; i < self->n_fall; i++)
	{
		const Falling *f = &self->fall[i];
		LrgSurfaceDrop o;

		memset (&o, 0, sizeof o);
		memcpy (o.position, f->p, sizeof o.position);
		memcpy (o.velocity, f->v, sizeof o.velocity);
		o.normal[1] = o.direction[0] = o.stretch = 1.0f;
		o.volume = (gfloat) f->volume;
		o.radius = cbrtf (0.75f * o.volume / (gfloat) G_PI);
		o.height = 2.0f * o.radius;
		o.angle = 180.0f;
		o.stain = (gfloat) (f->stain / f->volume);
		o.age = f->age;
		o.number = f->number;
		g_array_append_val (self->out_fall, o);
	}
	*out_n = self->n_fall;
	return self->n_fall > 0 ? (const LrgSurfaceDrop *) (gpointer) self->out_fall->data : NULL;
}

void
lrg_surface_drops_get_totals (LrgSurfaceDrops       *self,
                              LrgSurfaceDropsTotals *out)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (out != NULL);
	memset (out, 0, sizeof *out);
	out->added = self->added;
	out->dew = self->dewed;
	out->drunk = self->drunk;
	out->dried = self->dried;
	out->left = self->left;
	out->stain_added = self->stain_added;
	out->stain_left = self->stain_left;
	out->residue = self->residue;
	for (i = 0; i < self->n; i++)
		if (!self->drops[i].dead)
		{
			out->drops += self->drops[i].volume + self->drops[i].shed;
			out->stain += self->drops[i].stain + self->drops[i].shed_stain;
		}
	for (i = 0; i < self->n_wets; i++)
	{
		out->film += self->film[self->wets[i]];
		out->stain += self->stain[self->wets[i]];
	}
	for (i = 0; i < self->n_fall; i++)
	{
		out->falling += self->fall[i].volume;
		out->stain += self->fall[i].stain;
	}
	for (i = 0; i < self->n_points && self->crusted; i++)
		out->crust += self->crust[i];
}

gdouble
lrg_surface_drops_get_film_at (LrgSurfaceDrops *self,
                               const gfloat    *rest,
                               gdouble         *out_soaked)
{
	gfloat best = G_MAXFLOAT;
	guint  at = 0;
	guint  i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	g_return_val_if_fail (rest != NULL, 0.0);
	for (i = 0; i < self->n_points; i++)
	{
		const gfloat *p = &self->rest[i * 3];
		const gfloat  d[3] = { p[0] - rest[0], p[1] - rest[1], p[2] - rest[2] };

		if (DOT (d, d) < best)
		{
			best = DOT (d, d);
			at = i;
		}
	}
	if (out_soaked != NULL)
		*out_soaked = self->soaked[at];
	return self->film[at] / self->area[at];
}

gdouble
lrg_surface_drops_get_area (LrgSurfaceDrops *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	return self->cdf[self->n_tris - 1];
}

/* ==========================================================================
 * For what draws it, and what it is joined to
 * ========================================================================== */

void
_lrg_surface_drops_get_points (LrgSurfaceDrops *self,
                               SurfacePoints   *out)
{
	out->n = self->n_points;
	out->rest = self->rest;
	out->area = self->area;
	out->film = self->film;
	out->stain = self->stain;
	out->soaked = self->soaked;
	out->crust = self->crust;
	out->capacity = self->capacity;
	out->uptake = self->uptake;
	out->density = self->rho;
	out->solids = self->solids;
	out->pose = self->pose_round;
}

const gfloat *
_lrg_surface_drops_get_place (LrgSurfaceDrops *self,
                              guint            i)
{
	return where_is (self, i)->p;
}

const gfloat *
_lrg_surface_drops_get_normal (LrgSurfaceDrops *self,
                               guint            i)
{
	return now_of (self, i)->n;
}

void
_lrg_surface_drops_wet_point (LrgSurfaceDrops *self,
                              guint            i,
                              gdouble          volume,
                              gdouble          stain)
{
	wet (self, i, volume, stain, 0.0f);
	self->serial++;
}

/* Dry matter that comes to a point: @stain kg, and that of so much of the liquid. */
void
_lrg_surface_drops_leave (LrgSurfaceDrops *self,
                          guint            i,
                          gdouble          stain,
                          gdouble          volume)
{
	leave (self, i, stain, volume);
}

void
_lrg_surface_drops_book (LrgSurfaceDrops *self,
                         gdouble          added,
                         gdouble          drunk,
                         gdouble          left,
                         gdouble          stain_added,
                         gdouble          stain_left)
{
	self->added += added;
	self->drunk += drunk;
	self->left += left;
	self->stain_added += stain_added;
	self->stain_left += stain_left;
}

/* Something lies on the points for which @which is set, %NULL for on none. */
void
_lrg_surface_drops_press (LrgSurfaceDrops *self,
                          const guint8    *which)
{
	if (which == NULL)
	{
		g_clear_pointer (&self->pressed, g_free);
		return;
	}
	if (self->pressed == NULL)
		self->pressed = g_new (guint8, self->n_points);
	memcpy (self->pressed, which, self->n_points);
}

/* Drops on points for which @which is set, all for NULL, become film there. */
void
_lrg_surface_drops_flatten (LrgSurfaceDrops *self,
                            const guint8    *which)
{
	guint i;

	for (i = 0; i < self->n; i++)
	{
		Drop          *d = &self->drops[i];
		const guint32 *t = &self->tris[d->tri * 3];

		if (d->dead || (which != NULL && !which[t[0]] && !which[t[1]] && !which[t[2]]))
			continue;
		take_shed (d);
		wet_at (self, d, d->volume, d->stain);
		kill_drop (self, (gint) i);
		self->serial++;
	}
}

guint
_lrg_surface_drops_get_serial (LrgSurfaceDrops *self)
{
	return self->serial;
}

void
_lrg_surface_drops_set_soaked_shown (LrgSurfaceDrops *self,
                                     gboolean         shown)
{
	self->soaked_shown = shown;
}

guint
_lrg_surface_drops_collect_film (LrgSurfaceDrops *self,
                                 GArray          *out)
{
	g_autofree gfloat *cover = NULL;
	g_autofree gfloat *bead = NULL;
	g_autofree gfloat *thick = NULL;
	g_autofree gfloat *fog = NULL;
	g_autofree gfloat *shine = NULL;       /* cover and bead, their mean round it */
	const gboolean     dewed = self->dewed > 0.0;
	const guint        before = out->len;
	guint              i;
	guint              k;

	/* who has drunk stays dark when the film is gone */
	if (self->n_wets == 0 && self->drunk <= 0.0 && !self->crusted)
		return 0;
	cover = g_new0 (gfloat, self->n_points);
	bead = g_new0 (gfloat, self->n_points);
	for (i = 0; i < self->n; i++)
	{
		const Drop    *d = &self->drops[i];
		const guint32 *t = &self->tris[d->tri * 3];

		for (k = 0; k < 3 && !d->dead; k++)
		{
			const gfloat a = (gfloat) G_PI * d->radius * d->radius * d->b[k] / self->area[t[k]];

			cover[t[k]] += a;
			bead[t[k]] += a * d->radius;
		}
	}
	/* Each point's dew stands for many beads too fine to be kept one by one, and
	 * is gone at once when they become one: the eye sees their mean. */
	thick = g_new0 (gfloat, self->n_points);
	fog = g_new0 (gfloat, self->n_points);
	shine = g_new0 (gfloat, self->n_points * 2);
	for (i = 0; i < self->n_points; i++)
	{
		shine[i * 2] = cover[i];
		shine[i * 2 + 1] = bead[i];
	}
	for (i = 0; i < (dewed ? self->n_points : self->n_wets); i++)
	{
		const guint    p = dewed ? i : self->wets[i];
		const gfloat   h = (gfloat) (self->film[p] / self->area[p]);
		/* where it has just gone the dew round it shows, too */
		const gboolean mean = dewed && (self->fog[p] > 0.5f || h < 1e-5f);
		gfloat         sum = h;
		gfloat         fine = h * self->fog[p];
		gfloat         all = 1.0f;
		gfloat         under = cover[p];
		gfloat         size = bead[p];

		for (k = self->first[p]; k < self->first[p + 1] && mean; k++)
		{
			const guint j = self->near_[k];
			guint       l;

			for (l = self->first[j]; l < self->first[j + 1]; l++)
			{
				const guint  n = self->near_[l];
				const gfloat there = (gfloat) (self->film[n] / self->area[n]);

				sum += there;
				fine += there * self->fog[n];
				under += cover[n];
				size += bead[n];
				all += 1.0f;
			}
		}
		thick[p] = sum / all;
		fog[p] = sum > 0.0f ? fine / sum : 0.0f;
		shine[p * 2] = under / all;
		shine[p * 2 + 1] = size / all;
	}
	for (i = 0; i < self->n_tris; i++)
	{
		const guint32 *t = &self->tris[i * 3];

		/* a hundredth of a micron is not seen */
		if (self->film[t[0]] + self->film[t[1]] + self->film[t[2]] < 1e-8 * (self->area[t[0]] + self->area[t[1]] + self->area[t[2]]) &&
		    (!dewed || thick[t[0]] + thick[t[1]] + thick[t[2]] < 1e-7f) &&
		    shine[t[0] * 2] + shine[t[1] * 2] + shine[t[2] * 2] <= 0.0f && (self->soaked_shown || self->soaked[t[0]] + self->soaked[t[1]] + self->soaked[t[2]] <= 0.0f) &&
		    self->crust[t[0]] + self->crust[t[1]] + self->crust[t[2]] <= 0.0)
			continue;
		for (k = 0; k < 3; k++)
		{
			const guint32 p = t[k];
			const Now    *q = now_of (self, p);
			FilmVertex    v;

			memcpy (v.position, q->p, sizeof v.position);
			memcpy (v.normal, q->n, sizeof v.normal);
			v.thick = thick[p];
			v.fog = fog[p];
			v.stain = (gfloat) ((self->stain[p] + self->crust[p]) / self->area[p]);
			v.soaked = self->capacity > 0.0 && !self->soaked_shown ? MIN (self->soaked[p] / (gfloat) self->capacity, 1.0f) : 0.0f;
			v.cover = MIN (shine[p * 2], 1.0f);
			v.bead = shine[p * 2] > 0.0f ? shine[p * 2 + 1] / shine[p * 2] : 0.0f;
			g_array_append_val (out, v);
		}
	}
	return out->len - before;
}

guint
_lrg_surface_drops_get_places (LrgSurfaceDrops *self,
                               gfloat         (*out)[3])
{
	guint i;

	for (i = 0; i < 8; i++)
		memcpy (out[i], where_is (self, (guint) ((guint64) i * (self->n_points - 1) / 7))->p, sizeof out[i]);
	return 8;
}

void
_lrg_surface_drops_get_extent (LrgSurfaceDrops *self,
                               gfloat          *min,
                               gfloat          *max)
{
	const guint step = MAX (self->n_points / 256, 1);
	const gfloat more = step > 1 ? 0.1f * MAX (self->rest_size[0], MAX (self->rest_size[1], self->rest_size[2])) : 0.0f;
	guint       i;
	guint       k;

	for (k = 0; k < 3; k++)
	{
		min[k] = G_MAXFLOAT;
		max[k] = -G_MAXFLOAT;
	}
	for (i = 0; i < self->n_points; i += step)
	{
		const gfloat *p = where_is (self, i)->p;

		for (k = 0; k < 3; k++)
		{
			min[k] = MIN (min[k], p[k] - more - 0.01f);
			max[k] = MAX (max[k], p[k] + more + 0.01f);
		}
	}
}

gboolean
_lrg_surface_drops_get_bounds (LrgSurfaceDrops *self,
                               gfloat          *min,
                               gfloat          *max)
{
	gboolean any = FALSE;
	guint    i;
	guint    k;

	for (k = 0; k < 3; k++)
	{
		min[k] = G_MAXFLOAT;
		max[k] = -G_MAXFLOAT;
	}
#define TAKE(p, r) \
	for (k = 0; k < 3; k++) \
	{ \
		min[k] = MIN (min[k], (p)[k] - (r)); \
		max[k] = MAX (max[k], (p)[k] + (r)); \
		any = TRUE; \
	}
	for (i = 0; i < self->n; i++)
		if (!self->drops[i].dead)
			TAKE (self->drops[i].p, 0.02f);
	for (i = 0; i < self->n_fall; i++)
		TAKE (self->fall[i].p, 0.02f);
	for (i = 0; i < self->n_wets; i++)
		TAKE (where_is (self, self->wets[i])->p, 0.02f);
	if (self->drunk > 0.0 || self->crusted)
		for (i = 0; i < self->n_points; i++)
			if (self->soaked[i] > 0.0f || self->crust[i] > 0.0)
				TAKE (where_is (self, i)->p, 0.02f);
#undef TAKE
	return any;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

#define STATE_VERSION (3)

static const gchar *
lrg_surface_drops_get_state_id (LrgSimStateful *stateful)
{
	return "surface-drops";
}

/* Everything that is not made anew from the mesh, one after the other: written
 * and read by the same list. */
typedef gboolean (*PassFunc) (gpointer at, gsize size, gpointer data);

static gboolean
pass_state (LrgSurfaceDrops *self,
            PassFunc         pass,
            gpointer         data)
{
	guint i;

#define PASS(x) if (!pass (&(x), sizeof (x), data)) return FALSE
	PASS (self->n);
	PASS (self->n_fall);
	PASS (self->n_wets);
	PASS (self->n_poses);
	if (self->n > self->max || self->n_fall > MOST_AIR || self->n_wets > self->n_points || self->n_poses > POSES)
		return FALSE;
	PASS (self->times);
	PASS (self->numbers);
	PASS (self->gravity);
	PASS (self->unevenness);
	PASS (self->uptake);
	PASS (self->capacity);
	PASS (self->difference);
	PASS (self->transfer);
	PASS (self->dew);
	PASS (self->bath);
	PASS (self->bath_was);
	PASS (self->solids);
	PASS (self->law);
	PASS (self->crusted);
	PASS (self->stain_added);
	PASS (self->stain_left);
	PASS (self->residue);
	PASS (self->added);
	PASS (self->dewed);
	PASS (self->drunk);
	PASS (self->dried);
	PASS (self->left);
	PASS (self->dice);
	PASS (self->serial);
	PASS (self->frames);
	PASS (self->film_steps);
	PASS (self->film_time);
	if (!isfinite (self->film_time))
		return FALSE;
	for (i = 0; i < self->n; i++)
		if (!pass (&self->drops[i], DROP_SAVED, data))
			return FALSE;
	for (i = 0; i < self->n_fall; i++)
		PASS (self->fall[i]);
	if (!pass (self->wets, sizeof (guint32) * self->n_wets, data) || !pass (self->soaked, sizeof (gfloat) * self->n_points, data) ||
	    !pass (self->advancing, sizeof (gfloat) * self->n_points, data) || !pass (self->receding, sizeof (gfloat) * self->n_points, data) ||
	    !pass (self->under, self->n_points, data) || !pass (self->torn, self->n_points, data) ||
	    (self->crusted && !pass (self->crust, sizeof (gdouble) * self->n_points, data)))
		return FALSE;
	for (i = 0; i < self->n_wets; i++)
	{
		const guint p = self->wets[i];

		if (p >= self->n_points)
			return FALSE;
		PASS (self->film[p]);
		PASS (self->stain[p]);
		PASS (self->fog[p]);
		PASS (self->moved[p]);
		PASS (self->naps[p]);
		if (!(self->moved[p] >= self->film_time - 10.0 && self->moved[p] <= self->film_time))
			self->moved[p] = self->film_time;
	}
	for (i = 0; i < POSES; i++)
	{
		Pose *p = &self->poses[i];

		PASS (p->matrix);
		PASS (p->n_bones);
		PASS (p->posed);
		if (p->n_bones > 4096)
			return FALSE;
		if (p->n_bones > 0)
			p->bones = g_renew (gfloat, p->bones, p->n_bones * 16);
		if (p->n_bones > 0 && !pass (p->bones, sizeof (gfloat) * 16 * p->n_bones, data))
			return FALSE;
		if (p->posed && p->positions == NULL)
			p->positions = g_new (gfloat, self->n_vertices * 3);
		if (p->posed && !pass (p->positions, sizeof (gfloat) * 3 * self->n_vertices, data))
			return FALSE;
	}
#undef PASS
	return TRUE;
}

static gboolean
pass_out (gpointer at,
          gsize    size,
          gpointer data)
{
	g_byte_array_append (data, at, (guint) size);
	return TRUE;
}

typedef struct
{
	const guint8 *at;
	gsize         left;
} Input;

static gboolean
pass_in (gpointer at,
         gsize    size,
         gpointer data)
{
	Input *in = data;

	if (in->left < size)
		return FALSE;
	memcpy (at, in->at, size);
	in->at += size;
	in->left -= size;
	return TRUE;
}

static void
lrg_surface_drops_save_state (LrgSimStateful *stateful,
                              LrgStateBuffer *buffer)
{
	LrgSurfaceDrops       *self = LRG_SURFACE_DROPS (stateful);
	g_autoptr(GByteArray)  bytes = g_byte_array_new ();

	drop_dead (self);
	(void) pass_state (self, pass_out, bytes);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n_points);
	lrg_state_buffer_write_uint32 (buffer, self->n_tris);
	lrg_state_buffer_write_data (buffer, bytes->data, bytes->len);
}

static void
dry_off (LrgSurfaceDrops *self)
{
	self->n = self->n_dead = self->n_fall = self->n_wets = 0;
	memset (self->film, 0, sizeof (gdouble) * self->n_points);
	memset (self->stain, 0, sizeof (gdouble) * self->n_points);
	memset (self->fog, 0, sizeof (gfloat) * self->n_points);
	memset (self->moved, 0, sizeof (gdouble) * self->n_points);
	memset (self->naps, 0, self->n_points);
	self->film_time = 0.0;
	memset (self->wet, 0, self->n_points);
	memset (self->grid, 0xff, sizeof (gint32) * GRID);
	memset (self->crust, 0, sizeof (gdouble) * self->n_points);
	self->crusted = FALSE;
	self->added = self->dewed = self->drunk = self->dried = self->left = 0.0;
	self->stain_added = self->stain_left = self->residue = 0.0;
}

static gboolean
is_state_sane (const LrgSurfaceDrops *self)
{
	const gdouble numbers[] = {
		self->unevenness, self->uptake, self->capacity, self->difference, self->transfer, self->dew, self->stain_added, self->stain_left,
		self->residue, self->added, self->dewed, self->drunk, self->dried, self->left
	};
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!isfinite (numbers[i]))
			return FALSE;
	/* dice that are 0 fall on 0 for ever */
	if (self->dice == 0 || self->n_poses == 0 || !is_sane (self->gravity, 3) || isnan (self->bath) || isnan (self->bath_was))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (self->times); i++)
		if (!(self->times[i] >= 0.0) || !isfinite (self->times[i]))
			return FALSE;
	for (i = 0; i < POSES; i++)
	{
		const Pose *p = &self->poses[i];

		if (!is_sane (p->matrix, 16) || (p->n_bones > 0 && !is_sane (p->bones, p->n_bones * 16)) || (p->posed && !is_sane (p->positions, self->n_vertices * 3)))
			return FALSE;
	}
	for (i = 0; i < self->n; i++)
	{
		const Drop *d = &self->drops[i];

		if (d->tri < 0 || (guint) d->tri >= self->n_tris || !(d->volume > 0.0) || !isfinite (d->volume) || !isfinite (d->stain) || !is_sane (d->b, 3) || !is_sane (d->v, 2) ||
		    !is_sane (d->way, 2) || !is_sane (d->acc, 3) || !is_sane (d->wind, 3) || !isfinite (d->radius) || !isfinite (d->height))
			return FALSE;
		if (!(d->b[0] + d->b[1] + d->b[2] > 0.0f) || !isfinite (d->stretch) || !isfinite (d->lean) || !isfinite (d->angle) || !isfinite (d->age) || !isfinite (d->shed) ||
		    !isfinite (d->shed_stain) || !isfinite (d->ran) || !isfinite (d->made_volume) || !isfinite (d->made_length) || !isfinite (d->seen))
			return FALSE;
	}
	for (i = 0; i < self->n_fall; i++)
		if (!(self->fall[i].volume > 0.0) || !isfinite (self->fall[i].volume) || !isfinite (self->fall[i].stain) || !isfinite (self->fall[i].age) || !is_sane (self->fall[i].p, 3) || !is_sane (self->fall[i].v, 3))
			return FALSE;
	for (i = 0; i < self->n_wets; i++)
		if (!(self->film[self->wets[i]] >= 0.0) || !isfinite (self->film[self->wets[i]]) || !isfinite (self->stain[self->wets[i]]) || !isfinite (self->fog[self->wets[i]]))
			return FALSE;
	for (i = 0; i < self->n_points; i++)
		if (!(self->crust[i] >= 0.0) || !isfinite (self->crust[i]) || !isfinite (self->soaked[i]) || !(self->advancing[i] >= 0.0f && self->advancing[i] <= 180.0f) ||
		    !(self->receding[i] >= 0.0f && self->receding[i] <= 180.0f))
			return FALSE;
	for (i = 0; i < N_LAWS; i++)
		if (!(self->law[i] >= laws[i].least && self->law[i] <= laws[i].most))
			return FALSE;
	if (!(self->solids >= 0.0 && self->solids <= self->rho))
		return FALSE;
	return TRUE;
}

/* Marks the points of the list that was read.  One that is in it twice would leave
 * another without its mark, and the list then grows beyond its room. */
static gboolean
mark_wets (LrgSurfaceDrops *self)
{
	guint i;

	for (i = 0; i < self->n_wets; i++)
	{
		if (self->wet[self->wets[i]])
			return FALSE;
		self->wet[self->wets[i]] = 1;
	}
	return TRUE;
}

static gboolean
lrg_surface_drops_load_state (LrgSimStateful  *stateful,
                              LrgStateBuffer  *buffer,
                              GError         **error)
{
	LrgSurfaceDrops *self = LRG_SURFACE_DROPS (stateful);
	const guint32    version = lrg_state_buffer_read_uint32 (buffer);
	const guint32    points = lrg_state_buffer_read_uint32 (buffer);
	const guint32    tris = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GBytes) bytes = lrg_state_buffer_read_data (buffer);
	const LrgSurfaceDrops was = *self;
	Input            in = { NULL, 0 };
	guint            i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || points != self->n_points || tris != self->n_tris)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "drops saved on another surface: %u points and %u triangles, here are %u and %u",
		             points, tris, self->n_points, self->n_tris);
		return FALSE;
	}
	if (bytes != NULL)
		in.at = g_bytes_get_data (bytes, &in.left);
	dry_off (self);
	if (!pass_state (self, pass_in, &in) || in.left != 0 || !is_state_sane (self) || !mark_wets (self))
	{
		dry_off (self);
		memset (self->soaked, 0, sizeof (gfloat) * self->n_points);
		memset (self->torn, 0, self->n_points);
		memset (self->under, 0, self->n_points);
		/* what was read of these may be anything: they are as they were */
		memcpy (self->gravity, was.gravity, sizeof self->gravity);
		memcpy (self->times, was.times, sizeof self->times);
		self->unevenness = was.unevenness;
		self->uptake = was.uptake;
		self->capacity = was.capacity;
		self->difference = was.difference;
		self->transfer = was.transfer;
		self->dice = was.dice;
		self->dew = 0.0;
		self->n_poses = 1;
		self->pose_round++;
		memset (self->pose_at, 0, sizeof self->pose_at);
		for (i = 0; i < POSES; i++)
		{
			self->poses[i].n_bones = 0;
			self->poses[i].posed = FALSE;
			lrg_math3d_identity (self->poses[i].matrix);
		}
		for (i = 0; i < N_LAWS; i++)
			self->law[i] = laws[i].real;
		self->solids = 0.0;
		self->bath = self->bath_was = -G_MAXFLOAT;
		lrg_surface_drops_set_angles (self, 70.0, 40.0);
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "the drops are cut short or make no sense; the surface is dry now");
		return FALSE;
	}
	self->fresh_pose = FALSE;
	self->pose_round++;
	memset (self->pose_at, 0, sizeof self->pose_at);
	for (i = 0; i < self->n_points; i++)
	{
		/* patches are not saved: what is there now is the whole */
		self->patch[i] = 1.0f;
		self->whole[0][i] = self->advancing[i];
		self->whole[1][i] = self->receding[i];
		know_film (self, i);
	}
	for (i = 0; i < self->n; i++)
	{
		self->drops[i].cell = -1;
		self->drops[i].dead = 0;
		frame (self, &self->drops[i]);
		link_drop (self, (gint) i);
	}
	return TRUE;
}

static void
lrg_surface_drops_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_surface_drops_get_state_id;
	iface->save_state = lrg_surface_drops_save_state;
	iface->load_state = lrg_surface_drops_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_surface_drops_finalize (GObject *object)
{
	LrgSurfaceDrops *self = LRG_SURFACE_DROPS (object);
	guint            i;

	lrg_surface_drops_set_wind (self, NULL, NULL, NULL);
	lrg_surface_drops_set_drink (self, NULL, NULL, NULL);
	lrg_surface_drops_set_land (self, NULL, NULL, NULL);
	lrg_surface_drops_set_shelter (self, NULL, NULL, NULL);
	while (self->follows->len > 0)
		_lrg_surface_drops_set_follow (self, g_array_index (self->follows, Follow, 0).func, NULL, NULL);
	g_array_unref (self->follows);
	lrg_liquid_free (self->liquid);
	g_free (self->rest_v);
	g_free (self->joints);
	g_free (self->weights);
	g_free (self->guides);
	g_free (self->tris);
	g_free (self->beside);
	g_free (self->origin);
	g_free (self->rest);
	g_free (self->rest_n);
	g_free (self->area);
	g_free (self->bend);
	g_free (self->first);
	g_free (self->near_);
	g_free (self->open);
	g_free (self->tri_first);
	g_free (self->tri_of);
	g_free (self->rim);
	g_free (self->cdf);
	g_free (self->advancing);
	g_free (self->receding);
	g_free (self->chance);
	g_free (self->draws);
	g_free (self->patch);
	g_free (self->whole[0]);
	g_free (self->whole[1]);
	g_free (self->gap);
	g_free (self->puddle);
	g_free (self->retreat);
	g_free (self->film);
	g_free (self->stain);
	g_free (self->fog);
	g_free (self->soaked);
	g_free (self->crust);
	g_free (self->wet);
	g_free (self->torn);
	g_free (self->under);
	g_free (self->pressed);
	g_free (self->wets);
	g_free (self->change);
	g_free (self->change_stain);
	for (i = 0; i < POSES; i++)
	{
		g_free (self->poses[i].bones);
		g_free (self->poses[i].positions);
	}
	g_free (self->now);
	g_free (self->stamp);
	g_free (self->past);
	g_free (self->moved);
	g_free (self->naps);
	g_free (self->drops);
	g_free (self->grid);
	g_free (self->fall);
	g_free (self->balls);
	g_free (self->order);
	g_array_unref (self->large);
	g_array_unref (self->rules);
	g_array_unref (self->out);
	g_array_unref (self->out_fall);
	G_OBJECT_CLASS (lrg_surface_drops_parent_class)->finalize (object);
}

static void
lrg_surface_drops_class_init (LrgSurfaceDropsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_surface_drops_finalize;
}

static void
lrg_surface_drops_init (LrgSurfaceDrops *self)
{
	guint i;

	self->gravity[1] = -9.81f;
	self->unevenness = 0.25;
	self->bath = self->bath_was = -G_MAXFLOAT;
	for (i = 0; i < N_LAWS; i++)
		self->law[i] = laws[i].real;
	self->dice = G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
	self->pose_round = 1;
	self->pose_at[0] = 1;
	self->n_poses = 1;
	self->times[0] = self->times[1] = 1.0 / 60.0;
	for (i = 0; i < POSES; i++)
		lrg_math3d_identity (self->poses[i].matrix);
	self->large = g_array_new (FALSE, FALSE, sizeof (gint));
	self->out = g_array_new (FALSE, FALSE, sizeof (LrgSurfaceDrop));
	self->out_fall = g_array_new (FALSE, FALSE, sizeof (LrgSurfaceDrop));
	self->follows = g_array_new (FALSE, FALSE, sizeof (Follow));
	self->rules = g_array_new (FALSE, FALSE, sizeof (Rule));
	g_array_set_clear_func (self->rules, rule_clear);
	add_rule (self, "weight", rule_weight, NULL, NULL, TRUE);
	add_rule (self, "grip", rule_grip, NULL, NULL, TRUE);
	add_rule (self, "wind", rule_wind, NULL, NULL, TRUE);
	add_rule (self, "guides", rule_guides, NULL, NULL, TRUE);
	add_rule (self, "friction", rule_friction, NULL, NULL, TRUE);
}

LrgSurfaceDrops *
lrg_surface_drops_new (const LrgMeshData  *mesh,
                       const LrgLiquid    *liquid,
                       gfloat              spacing,
                       guint               max_drops,
                       GError            **error)
{
	LrgSurfaceDrops *self;
	const gfloat    *positions;
	const guint32   *indices;
	const guint16   *joints;
	const gfloat    *weights;
	guint            n;
	guint            n_indices;
	guint            i;

	g_return_val_if_fail (mesh != NULL, NULL);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	n = lrg_mesh_data_get_n_vertices (mesh);
	indices = lrg_mesh_data_get_indices (mesh, NULL);
	n_indices = lrg_mesh_data_get_n_triangles (mesh) * 3;
	if (positions == NULL || n_indices == 0 || !is_sane (positions, n * 3))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "drops need a mesh with triangles to lie on");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_SURFACE_DROPS, NULL);
	self->liquid = liquid != NULL ? lrg_liquid_copy (liquid) : lrg_liquid_new_preset ("water");
	self->sigma = sane (self->liquid->surface_tension, 1e-5, 10.0, 0.0728);
	self->rho = sane (self->liquid->density, 1.0, 1e5, 998.0);
	self->eta = sane (self->liquid->viscosity, 1e-6, 1e9, 0.001);
	self->yield = sane (self->liquid->yield_stress, 0.0, 1e9, 0.0);
	self->n_vertices = n;
	self->rest_v = g_memdup2 (positions, sizeof (gfloat) * 3 * n);
	joints = lrg_mesh_data_get_joints (mesh, NULL);
	weights = lrg_mesh_data_get_weights (mesh, NULL);
	if (joints != NULL && weights != NULL)
	{
		self->joints = g_memdup2 (joints, sizeof (guint16) * 4 * n);
		self->weights = g_memdup2 (weights, sizeof (gfloat) * 4 * n);
	}
	divide (self, indices, n_indices / 3, (gfloat) sane (spacing, 0.0, 1e6, 0.0));
	if (self->n_tris == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "the triangles of the mesh have no area");
		g_object_unref (self);
		return NULL;
	}
	join_up (self);
	self->advancing = g_new (gfloat, self->n_points);
	self->receding = g_new (gfloat, self->n_points);
	self->chance = g_new (guint32, self->n_points);
	self->draws = g_new (gfloat, self->n_points);
	self->patch = g_new (gfloat, self->n_points);
	self->whole[0] = g_new0 (gfloat, self->n_points);
	self->whole[1] = g_new0 (gfloat, self->n_points);
	spacing = (gfloat) sane (spacing, 0.0, 1e6, 0.0);
	self->film = g_new0 (gdouble, self->n_points);
	self->stain = g_new0 (gdouble, self->n_points);
	self->fog = g_new0 (gfloat, self->n_points);
	self->soaked = g_new0 (gfloat, self->n_points);
	self->crust = g_new0 (gdouble, self->n_points);
	self->wet = g_new0 (guint8, self->n_points);
	self->torn = g_new0 (guint8, self->n_points);
	self->under = g_new0 (guint8, self->n_points);
	self->wets = g_new (guint32, self->n_points);
	self->change = g_new0 (gdouble, self->n_points);
	self->change_stain = g_new0 (gdouble, self->n_points);
	self->now = g_new0 (Now, self->n_points);
	self->stamp = g_new0 (guint32, self->n_points);
	self->past = g_new0 (Past, self->n_points);
	self->moved = g_new0 (gdouble, self->n_points);
	self->naps = g_new0 (guint8, self->n_points);
	self->gap = g_new (gfloat, self->n_points);
	self->puddle = g_new0 (gfloat, self->n_points);
	self->retreat = g_new0 (gfloat, self->n_points);
	for (i = 0; i < self->n_points; i++)
	{
		const gfloat *p = &self->rest[i * 3];

		self->chance[i] = hash (i + 1);
		self->draws[i] = 0.45f * cloudy (p, MAX (0.022f, 3.5f * (gfloat) spacing), 1) + 0.35f * cloudy (p, MAX (0.009f, 1.5f * (gfloat) spacing), 2) +
		                 0.2f * (gfloat) (self->chance[i] >> 8) / 16777216.0f;
		self->patch[i] = 1.0f;
		self->gap[i] = sqrtf (self->area[i]);
	}
	self->max = CLAMP (max_drops, 1, LRG_SURFACE_DROPS_MAX);
	self->drops = g_new0 (Drop, self->max);
	self->fall = g_new0 (Falling, MOST_AIR);
	self->grid = g_new (gint32, GRID);
	memset (self->grid, 0xff, sizeof (gint32) * GRID);
	/* some skin; lrg_surface_drops_set_substance() knows better */
	lrg_surface_drops_set_angles (self, 70.0, 40.0);
	return self;
}
