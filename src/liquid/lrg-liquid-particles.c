/* lrg-liquid-particles.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidParticles: particles carry mass, velocity and its gradient (APIC);
 * every step they give them to the faces of a grid, where gravity, viscosity,
 * surface tension and pressure act, and take the new velocity from there.
 * Pressure is solved by red-black over-relaxation from the last step's, with
 * the surface where the cells are half full, and a term that keeps cells from
 * holding more or less than they can, so that no volume is lost over time.
 * The programs for the graphics card do the same, in
 * lrg-liquid-particles-glsl.h.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-liquid-particles.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-component-private.h"
#include "lrg-liquid-flow-private.h"
#include "lrg-liquid-box-private.h"
#include "lrg-liquid-particles-glsl.h"
#include "lrg-liquid-viscous-private.h"
#include "lrg-liquid-mix-private.h"
#include "../air/lrg-air-grid-private.h"
#include "../core/lrg-math3d.h"
#include "../core/lrg-worker-team-private.h"
#include "../modelling/lrg-mesh-modify.h"
#include "../modelling/lrg-sdf-mesher.h"

#define MAX_PARTS   (64)
#define COURANT     (1.5)
#define PER_CELL    (LRG_LIQUID_PARTICLES_PER_CELL)
#define SHUT(a)     (8 << (a))
#define VALID(a)    (1 << (a))
#define DEEP(a)     (64 << (a))   /* between two closed cells */
#define COPIED(a)   (512 << (a))  /* such a one that has the speed of those beside it */
#define PARTED      (0.25f)        /* of the time in which a cell falls its own height */
#define EDDIES      (8.0f)         /* 1/s: whirls smaller than a cell die away */
#define WET         (0.5f)         /* how full walls count for the pull of the liquid: they neither draw nor repel it */
#define LEAST_SHEAR (1e-2f)        /* 1/s: what does not flow is as thick as at this */
#define RIPPLES     (0.5f)         /* and those that ripples make, by how fast the shortest swing */
#define SWING       (0.8f)         /* of a ripple, omega dt, in a step; 2 is where they grow */
#define MOST_NODES  (1 << 24)      /* of the grid: 1.7 GB on the processor */
#define TOP_SPEED   (1000.0f)      /* m/s, a jet that cuts steel */
#define TOP_SHOVE   (100.0f)       /* m/s: a thing that was further away has jumped */
#define LONGEST     (0.05f)        /* s in one step */
#define IDLE        (60)           /* advances of the flow without one here */
#define MAX_MOUTHS  (8)            /* jets of thick liquid that hold on to it */
#define WAY_POINTS  (16)           /* where the way of a particle is held against a thing */
#define NOZZLE      (1.5f)         /* cells it goes through before the mouth */
#define KEEP_SPEED  (4)            /* advances until the card's news has what was thrown in */

typedef struct
{
	gfloat a[4];      /* position, number of the liquid or -1 */
	gfloat b[4];      /* velocity, filling around it */
	gfloat c[3][4];   /* gradient of each component */
} Particle;

typedef struct
{
	gint32 slot[4];
	gfloat a[4];
	gfloat b[4];
} Fresh;

/* A sphere or capsule (0), a box (1), a cylinder (2), with its motion. */
typedef struct
{
	gfloat r0[4];     /* rows from the world to itself, and the kind */
	gfloat r1[4];     /* ... radius or half x */
	gfloat r2[4];     /* ... half height or half y */
	gfloat c[4];      /* middle ... half z */
	gfloat v[4];      /* ... cosine of the advancing angle */
	gfloat w[4];      /* ... and of the receding one */
	gfloat o[4];      /* the point @v is of */
} Part;

typedef struct
{
	guint  kind;
	gfloat size[3];
	gfloat matrix[16];     /* in the collider */
} Piece;

typedef struct
{
	GArray *pieces;
	gfloat  from[7];       /* position and rotation: at the start ... */
	gfloat  to[7];         /* ... and at the end of the next advance */
	guint   number;        /* no other ever has it */
	gdouble push[6];       /* what the liquid gave it: Ns, and Nms round its origin */
	gfloat  wets[2];       /* cosines of its advancing and receding angle */
} Collider;

/* What the card was asked for, and which collider each part was then. */
typedef struct
{
	LrgGpuReadback *readback;
	guint           owner[MAX_PARTS];
} Report;

typedef struct
{
	guint   liquid;
	gfloat  point[3];
	gfloat  velocity[3];
	gfloat  radius;
	gdouble owed;          /* particles */
	gfloat  temperature;
	gfloat  matter[LIQUID_MIX_MATTERS];
} Jet;

/* What a column of cells holds, for lrg_liquid_field_sample(). */
typedef struct
{
	gfloat surface;
	gfloat velocity[3];
	gfloat floor;
	gfloat weight;       /* density by that of the first liquid */
	gfloat cells;        /* of liquid */
	gfloat state;        /* 0 dry, 1 wet, 2 a thing is in the way, 3 beside one */
} Column;

struct _LrgLiquidParticles
{
	GObject         parent_instance;

	LrgLiquid      *liquids[LRG_LIQUID_PARTICLES_MAX_LIQUIDS];
	guint           n_liquids;
	gint            n[3];
	gfloat          origin[3];
	gfloat          dx;
	gint            nodes;
	gfloat          gravity[3];
	guint           iterations;
	guint           max_steps;
	LrgAirBackend   backend;

	guint8         *solid;         /* 1: cell, 2 4 8: its lower faces */
	gint            hollow;        /* how many cells are not */
	GPtrArray      *colliders;
	Part            parts[MAX_PARTS];
	gint            busy[6];       /* nodes with liquid near them, end not included */
	gint            last_busy[6];
	guint           owner[MAX_PARTS];     /* the collider's number */
	guint           next_number;
	gdouble        *shoves;        /* processor: 6 a part and worker, in particles at 1 m/s and cells */
	guint           n_parts;
	gboolean        watched;       /* somebody asks what pushes the things */
	LrgAirSides     open;
	gint            reach[6];      /* the cells they are in */
	GArray         *jets;
	GRand          *rand;
	gfloat          mouths[MAX_MOUTHS][8];  /* point and radius, velocity and one over the speed */
	guint           n_mouths;

	guint           max;
	guint           slots;         /* used so far */
	GArray         *empty;         /* slots given back */
	guint           count;
	gfloat          fastest;
	gfloat          faster;        /* than the frame before */
	gfloat          last_dt;
	gfloat          speed;         /* the most in this advance */
	gfloat          thrown;        /* the fastest that came in lately */
	guint           thrown_for;    /* advances for which that counts */

	LrgLiquidFlow  *flow;
	guint32         flow_round;    /* of it, when this was last advanced */
	gdouble         owed;          /* part of a particle the flow gave */
	guint           flow_kind[LIQUID_MIX_MATTERS];      /* our number of each matter of the flow, and one */
	gdouble         flow_matter[LIQUID_MIX_MATTERS];    /* kg of it that are here, */
	gdouble         flow_warmth;   /* and m3 K */
	gfloat         *ground;        /* 4 a column: height that swallows, 1, surface and floor of what stands there;
	                                * then the wind at 4 x 4 x 4 places */

	LrgAirVelocityFunc wind;
	gpointer        wind_data;
	GDestroyNotify  wind_destroy;

	/* processor */
	LrgWorkerTeam  *team;
	Particle       *p;
	gfloat         *sum;           /* 9 a node */
	gfloat         *u;             /* 4 a node, each of these */
	gfloat         *cell;
	gfloat         *blend;
	gfloat         *spare;
	guint32        *order;
	guint32        *layer;         /* first particle of each layer in @order */

	/* more than one liquid, or one that carries something */
	LiquidMix      *mix;
	gboolean        warm;          /* somebody gave a temperature: else it is the liquid's own */
	gfloat          temperature;   /* of what is added */
	gfloat          matter[LIQUID_MIX_MATTERS];
	gfloat          coldest;       /* that it can get, by all that was said, */
	gfloat          hottest;

	/* thick liquid, once there is some */
	LiquidViscous  *viscous;
	LiquidBox      *box;           /* where on the card particles are */
	gfloat          tolerance;
	gboolean        unpressed;     /* nothing is known of the pressure */
	gboolean        thick;         /* the last step had friction to solve */
	gboolean        told;          /* that the card cannot do it */

	/* how liquid wets what is solid, once somebody has said so */
	gboolean        clings;
	gfloat          wall_wets[2];  /* cosines, of the advancing and the receding angle, of the walls */
	gfloat         *holds;         /* a node: of a solid one the cosine there now, else 0 */
	guint8         *at_edge;       /* a node: whether an edge of the liquid said so in this step */
	guint           turn;          /* which half of them passes on what it has */

	/* graphics card */
	LrgGpuCompute  *compute;
	LrgGpuProgram  *programs[15];
	LrgGpuBuffer   *buffers[12];
	LrgGpuBuffer   *held;          /* @holds */
	LrgGpuBuffer   *news;
	GArray         *fresh;
	GQueue          reports;       /* Report */
	GArray         *readout;
	GArray         *loadout;

	/* as a field; only once somebody has asked */
	gboolean        asked;
	Column         *columns;       /* n0 * n2 */
	Column         *work;
	LrgGpuProgram  *look;
	LrgGpuBuffer   *seen;
	GQueue          sights;        /* LrgGpuReadback */
	gboolean        offline;       /* waits for them */
	gboolean        paced;         /* a game's: may never wait */
	gboolean        live;          /* and does not, for this advance comes a frame after the last */
	guint           strain;        /* live, how far it saves because the card is behind */
	guint           easy;          /* advances in which the card kept up */
	guint           strained;      /* advances since it saved more */
	gfloat          late;          /* s that were not worked on yet */
	gdouble         takes;         /* ms of the caller's thread an advance takes, lately */
	gint64          ended;         /* when the last advance was over */
};

static void lrg_liquid_particles_field_init (LrgLiquidFieldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidParticles, lrg_liquid_particles, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_LIQUID_FIELD, lrg_liquid_particles_field_init))

enum
{
	PROGRAM_EMIT,
	PROGRAM_SCATTER,
	PROGRAM_FACES,
	PROGRAM_TYPES,
	PROGRAM_BLUR,
	PROGRAM_COHERE,
	PROGRAM_SOURCE,
	PROGRAM_PREPARE,
	PROGRAM_PRESSURE,
	PROGRAM_PROJECT,
	PROGRAM_SPREAD,
	PROGRAM_THICK,
	PROGRAM_GATHER,
	PROGRAM_GATHER_MIX,      /* once liquids part */
	PROGRAM_CLING,           /* once something is wetted */
	N_PROGRAMS
};

enum
{
	BUFFER_PARTICLES,
	BUFFER_SUM,
	BUFFER_U,
	BUFFER_CELL,
	BUFFER_SOLID,
	BUFFER_PARTS,
	BUFFER_BLEND,
	BUFFER_SPARE,
	BUFFER_GONE,
	BUFFER_GROUND,
	BUFFER_FACTS,
	BUFFER_PRESSURE,
	N_BUFFERS
};

/* The card may be this many advances behind before it is waited for: news that
 * are older are of no use, and they must not pile up. */
#define MOST_BEHIND (3)
#define MOST_STRAIN (3)
#define MOST_LATE   (0.05f)        /* s that are made up for; the rest is lost, and time goes slower in the liquid */
#define LEAST_ROUNDS (10u)         /* of the pressure, when it saves */
#define HURRY       (3000)         /* us between advances: whoever comes back sooner draws no frames, and waits */
#define MOST_TAKEN  (2.0)          /* ms: a thousand calls to the card take the thread of a game longer */

/* how many particles one step may give back */
#define GONE_ROOM (16384)
#define GONE_HEAD (16 + 64 * MAX_PARTS)     /* bytes before the list */
#define PLACES    (4)                       /* where the wind is asked for, along each side */
#define AIR       (1.2f)                    /* kg/m3 */

static inline gint
at (const LrgLiquidParticles *self,
    gint                      x,
    gint                      y,
    gint                      z)
{
	return x + (self->n[0] + 1) * (y + (self->n[1] + 1) * z);
}

/* ==========================================================================
 * Things in the way
 * ========================================================================== */

static void
collider_free (gpointer data)
{
	Collider *c = data;

	g_array_unref (c->pieces);
	g_free (c);
}

static gboolean
add_pieces (GArray          *pieces,
            LrgPhysicsShape *shape,
            const gfloat    *matrix)
{
	Piece piece;
	guint i;

	memset (&piece, 0, sizeof piece);
	memcpy (piece.matrix, matrix, sizeof piece.matrix);
	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		piece.size[0] = lrg_physics_shape_get_radius (shape);
		break;
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
		piece.size[0] = lrg_physics_shape_get_radius (shape);
		piece.size[1] = lrg_physics_shape_get_half_height (shape);
		break;
	case LRG_PHYSICS_SHAPE_KIND_BOX:
		piece.kind = 1;
		lrg_physics_shape_get_half_extents (shape, piece.size);
		break;
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		piece.kind = 2;
		piece.size[0] = lrg_physics_shape_get_radius (shape);
		piece.size[1] = lrg_physics_shape_get_half_height (shape);
		break;
	case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			const gfloat     one[3] = { 1.0f, 1.0f, 1.0f };
			gfloat           p[3];
			gfloat           q[4];
			gfloat           local[16];
			gfloat           m[16];
			LrgPhysicsShape *child = lrg_physics_shape_get_child (shape, i, p, q);

			lrg_math3d_compose_quat (p, q, one, local);
			lrg_math3d_multiply (matrix, local, m);
			if (!add_pieces (pieces, child, m))
				return FALSE;
		}
		return TRUE;
	case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
	case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
	case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	default:
		return FALSE;
	}
	g_array_append_val (pieces, piece);
	return TRUE;
}

/* Where all parts are, @share of the way, and how fast over @seconds. */
static void
place_parts (LrgLiquidParticles *self,
             gfloat              share,
             gfloat              seconds)
{
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	guint        i;
	guint        j;
	guint        k;

	self->n_parts = 0;
	for (k = 0; k < 3; k++)
	{
		self->reach[k] = G_MAXINT;
		self->reach[3 + k] = G_MININT;
	}
	for (i = 0; i < self->colliders->len; i++)
	{
		const Collider *c = g_ptr_array_index (self->colliders, i);
		gfloat          position[3];
		gfloat          rotation[4];
		gfloat          matrix[16];
		gfloat          v[3];
		gfloat          w[3];
		gfloat          back[4];
		gfloat          turn[4];
		gfloat          sine;

		for (k = 0; k < 3; k++)
		{
			position[k] = c->from[k] + share * (c->to[k] - c->from[k]);
			v[k] = (c->to[k] - c->from[k]) / seconds;
		}
		lrg_math3d_quat_slerp (&c->from[3], &c->to[3], share, rotation);
		lrg_math3d_compose_quat (position, rotation, one, matrix);
		lrg_math3d_quat_invert (&c->from[3], back);
		lrg_math3d_quat_multiply (&c->to[3], back, turn);
		if (turn[3] < 0.0f)
			for (k = 0; k < 4; k++)
				turn[k] = -turn[k];
		sine = sqrtf (turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2]);
		for (k = 0; k < 3; k++)
			w[k] = sine > 1e-7f ? turn[k] / sine * 2.0f * atan2f (sine, turn[3]) / seconds : 0.0f;
		for (j = 0; j < c->pieces->len && self->n_parts < MAX_PARTS; j++)
		{

			const Piece *piece = &g_array_index (c->pieces, Piece, j);
			Part        *part = &self->parts[self->n_parts];
			gfloat       m[16];

			self->owner[self->n_parts++] = c->number;
			lrg_math3d_multiply (matrix, piece->matrix, m);
			memset (part, 0, sizeof *part);
			for (k = 0; k < 3; k++)
			{
				part->r0[k] = m[k];
				part->r1[k] = m[4 + k];
				part->r2[k] = m[8 + k];
				part->c[k] = m[12 + k];
				part->v[k] = v[k];
				part->w[k] = w[k];
				part->o[k] = position[k];
			}
			{
				/* no part is further from its middle than this */
				const gfloat r = piece->kind == 1 ? sqrtf (piece->size[0] * piece->size[0] + piece->size[1] * piece->size[1] +
				                                           piece->size[2] * piece->size[2])
				                                  : piece->size[0] + piece->size[1];

				for (k = 0; k < 3; k++)
				{
					self->reach[k] = MIN (self->reach[k], (gint) floorf ((part->c[k] - r - self->origin[k]) / self->dx) - 1);
					self->reach[3 + k] = MAX (self->reach[3 + k], (gint) ceilf ((part->c[k] + r - self->origin[k]) / self->dx) + 1);
				}
			}
			part->v[3] = c->wets[0];
			part->w[3] = c->wets[1];
			part->r0[3] = (gfloat) piece->kind;
			part->r1[3] = piece->size[0];
			part->r2[3] = piece->size[1];
			part->c[3] = piece->size[2];
		}
	}
}

static gfloat
part_distance (const Part   *q,
               const gfloat *x,
               gfloat       *normal)
{
	const gfloat d[3] = { x[0] - q->c[0], x[1] - q->c[1], x[2] - q->c[2] };
	const gfloat l[3] = { q->r0[0] * d[0] + q->r0[1] * d[1] + q->r0[2] * d[2],
		                  q->r1[0] * d[0] + q->r1[1] * d[1] + q->r1[2] * d[2],
		                  q->r2[0] * d[0] + q->r2[1] * d[1] + q->r2[2] * d[2] };
	const gint   kind = (gint) q->r0[3];
	gfloat       m[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       s;
	guint        k;

	if (kind == 0)
	{
		gfloat e[3];
		gfloat len;

		e[0] = l[0];
		e[1] = l[1] - CLAMP (l[1], -q->r2[3], q->r2[3]);
		e[2] = l[2];
		len = sqrtf (e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
		s = len - q->r1[3];
		for (k = 0; k < 3 && len > 1e-9f; k++)
			m[k] = e[k] / len;
	}
	else
	{
		gfloat h[3] = { q->r1[3], q->r2[3], q->c[3] };
		gfloat g[3] = { l[0], l[1], l[2] };
		gfloat radial[2] = { 1.0f, 0.0f };
		gfloat e[3];
		gfloat o[3];
		gfloat len;

		if (kind == 2)
		{
			gfloat r = sqrtf (l[0] * l[0] + l[2] * l[2]);

			if (r > 1e-9f)
			{
				radial[0] = l[0] / r;
				radial[1] = l[2] / r;
			}
			g[0] = r;
			g[2] = 0.0f;
			h[2] = 1e9f;
		}
		for (k = 0; k < 3; k++)
		{
			e[k] = fabsf (g[k]) - h[k];
			o[k] = MAX (e[k], 0.0f);
		}
		len = sqrtf (o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
		m[0] = m[1] = m[2] = 0.0f;
		if (len > 0.0f)
		{
			s = len;
			for (k = 0; k < 3; k++)
				m[k] = (g[k] < 0.0f ? -1.0f : 1.0f) * o[k] / len;
		}
		else
		{
			k = e[0] > e[1] && e[0] > e[2] ? 0 : e[1] > e[2] ? 1 : 2;
			s = e[k];
			m[k] = g[k] < 0.0f ? -1.0f : 1.0f;
		}
		if (kind == 2)
		{
			m[2] = radial[1] * m[0];
			m[0] *= radial[0];
		}
	}
	for (k = 0; k < 3; k++)
		normal[k] = q->r0[k] * m[0] + q->r1[k] * m[1] + q->r2[k] * m[2];
	return s;
}

static void
part_velocity (const Part   *q,
               const gfloat *x,
               gfloat       *v)
{
	const gfloat r[3] = { x[0] - q->o[0], x[1] - q->o[1], x[2] - q->o[2] };

	v[0] = q->v[0] + q->w[1] * r[2] - q->w[2] * r[1];
	v[1] = q->v[1] + q->w[2] * r[0] - q->w[0] * r[2];
	v[2] = q->v[2] + q->w[0] * r[1] - q->w[1] * r[0];
}

/* Whether what is at a point is above the liquid that stands around a part, or
 * lies on it: for the rest there is LrgBuoyancy, by the same rule as in
 * lrg_liquid_particles_sample(). */
static gboolean
is_above (const LrgLiquidParticles *self,
          const gfloat             *w,
          guint                     part)
{
	const gint    x = CLAMP ((gint) ((w[0] - self->origin[0]) / self->dx), 0, self->n[0] - 1);
	const gint    z = CLAMP ((gint) ((w[2] - self->origin[2]) / self->dx), 0, self->n[2] - 1);
	const gfloat *g = &self->ground[(x + self->n[0] * z) * 4];

	return self->parts[part].c[1] < g[3] - 1.5f * self->dx || w[1] > g[2] + 0.5f * self->dx;
}

/* Gives a part momentum @j (particles at 1 m/s) at a point. */
static void
shove (LrgLiquidParticles *self,
       guint               worker,
       guint               part,
       const gfloat       *w,
       const gfloat       *j)
{
	const Part  *q = &self->parts[part];
	const gfloat r[3] = { (w[0] - q->o[0]) / self->dx, (w[1] - q->o[1]) / self->dx, (w[2] - q->o[2]) / self->dx };
	gdouble     *s = &self->shoves[(worker * MAX_PARTS + part) * 6];

	s[0] += j[0];
	s[1] += j[1];
	s[2] += j[2];
	s[3] += r[1] * j[2] - r[2] * j[1];
	s[4] += r[2] * j[0] - r[0] * j[2];
	s[5] += r[0] * j[1] - r[1] * j[0];
}

/* The part the middle of a cell is in, or -1. */
static gint
part_at (const LrgLiquidParticles *self,
         gint                      x,
         gint                      y,
         gint                      z)
{
	const gfloat w[3] = { self->origin[0] + ((gfloat) x + 0.5f) * self->dx, self->origin[1] + ((gfloat) y + 0.5f) * self->dx,
		                  self->origin[2] + ((gfloat) z + 0.5f) * self->dx };
	gfloat       m[3];
	guint        k;

	for (k = 0; k < self->n_parts; k++)
	{
		if (part_distance (&self->parts[k], w, m) < 0.0f)
			return (gint) k;
	}
	return -1;
}

/* Whether a cell can be near any part. */
static inline gboolean
is_near (const LrgLiquidParticles *self,
         const gint               *c)
{
	return self->n_parts > 0 && c[0] >= self->reach[0] && c[1] >= self->reach[1] && c[2] >= self->reach[2] &&
	       c[0] <= self->reach[3] && c[1] <= self->reach[4] && c[2] <= self->reach[5];
}

static gboolean
is_hard (LrgLiquidParticles *self,
         const gfloat       *x)
{
	gint   c[3];
	gfloat m[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		c[k] = (gint) floorf ((x[k] - self->origin[k]) / self->dx);
		if (c[k] < 0 || c[k] >= self->n[k])
			return TRUE;
	}
	if (self->solid[at (self, c[0], c[1], c[2])] & 1)
		return TRUE;
	for (k = 0; k < self->n_parts; k++)
	{
		if (part_distance (&self->parts[k], x, m) < 0.0f)
			return TRUE;
	}
	return FALSE;
}

/* ==========================================================================
 * On the processor
 * ========================================================================== */

typedef struct
{
	LrgLiquidParticles *self;
	gfloat              dt;
	gfloat              weight[LRG_LIQUID_PARTICLES_MAX_LIQUIDS];
	gfloat              thick[LRG_LIQUID_PARTICLES_MAX_LIQUIDS];     /* logarithm of viscosity dt / (density of the first dx2) */
	gfloat              yield[LRG_LIQUID_PARTICLES_MAX_LIQUIDS];     /* like @thick, but of the yield stress, and not its logarithm */
	gfloat              tension;
	gfloat              eddies;       /* 1/s: how fast whirls within a cell die away */
	gfloat              grain;        /* of the card's whole numbers for momentum */
	gfloat              again;        /* this step by the last: so much more must pressure push */
	gfloat              most;         /* pressure to begin with */
	gfloat              push[3];      /* the speed that weight gives in a step */
	gfloat              weighs;       /* the most pressure that depth and speed make */
	gfloat              hurry;        /* how fast room is made: all of it, or as slow liquid goes */
	gfloat              room;         /* how much of what is too full is parted in this step */
	gboolean            slip;         /* thin liquid slides along walls */
	gboolean            exact;        /* pressure to a tolerance, from the last one on */
	gboolean            loaded;       /* particles have numbers of their own */
	const gfloat       *drift;        /* of those that part */
	const gfloat       *skin;         /* tension at each node, else that of the first liquid */
	guint               along;        /* the axis cohere() goes along */
	gfloat              thick_from;   /* added to a particle's own */
	gint                color;
	gfloat             *from;
	gfloat             *to;
	gfloat              fastest[64];
	guint               first_layer;
	gboolean            second;       /* what cells hold too much, apart from velocities */
	gboolean            rest;         /* the pressure that is still missing, after friction */
	gboolean            early;        /* ... and before it */
} Job;

/* Casson: the roots of viscosity and of yield stress over shear add up.  @c: the
 * gradient of the velocity, of which @kept is left.  All as logarithms. */
static inline gfloat
thicken (gfloat       thick,
         gfloat       yield,
         gfloat       kept,
         const gfloat (*c)[4])
{
	const gfloat xy = c[0][1] + c[1][0];
	const gfloat xz = c[0][2] + c[2][0];
	const gfloat yz = c[1][2] + c[2][1];
	const gfloat shear = sqrtf (2.0f * (c[0][0] * c[0][0] + c[1][1] * c[1][1] + c[2][2] * c[2][2]) + xy * xy + xz * xz + yz * yz);

	return MIN (2.0f * logf (expf (0.5f * thick) + sqrtf (yield / (shear / kept + LEAST_SHEAR))), LIQUID_LOG_HARD);
}

static void
scatter_layers (guint    first,
                guint    last,
                guint    worker,
                gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gfloat        inv = 1.0f / self->dx;
	const gfloat        kept = expf (-job->eddies * job->dt);
	guint               g;

	/* groups of four layers, every second one at a time */
	for (g = first; g < last; g++)
	{
		const guint l0 = (g * 2 + job->first_layer) * 4;
		const guint l1 = MIN (l0 + 4, (guint) self->n[2]);
		guint       i;

		if (l0 >= (guint) self->n[2])
			continue;
		for (i = self->layer[l0]; i < self->layer[l1]; i++)
		{
			const Particle *q = &self->p[self->order[i]];
			const gint      kind = (gint) q->a[3];
			const gfloat    weight = job->loaded ? q->c[0][3] : job->weight[kind];
			const gfloat    thick = job->loaded ? q->c[1][3] + job->thick_from : job->yield[kind] > 0.0f ?
			                        thicken (job->thick[kind], job->yield[kind], kept, q->c) : job->thick[kind];
			gfloat          x[3];
			gint            a;
			guint           k;

			for (k = 0; k < 3; k++)
				x[k] = (q->a[k] - self->origin[k]) * inv;
			for (a = 0; a < 4; a++)
			{
				gint   b[3];
				gfloat f[3];

				for (k = 0; k < 3; k++)
				{
					gfloat y = x[k] - ((gint) k == a ? 0.0f : 0.5f);

					b[k] = (gint) floorf (y);
					f[k] = y - (gfloat) b[k];
				}
				for (k = 0; k < 8; k++)
				{
					const gint ox = (gint) (k & 1);
					const gint oy = (gint) (k >> 1 & 1);
					const gint oz = (gint) (k >> 2);
					gfloat     w;
					gfloat    *s;

					if (b[0] + ox < 0 || b[1] + oy < 0 || b[2] + oz < 0 || b[0] + ox > self->n[0] || b[1] + oy > self->n[1] ||
					    b[2] + oz > self->n[2])
						continue;
					w = (ox ? f[0] : 1.0f - f[0]) * (oy ? f[1] : 1.0f - f[1]) * (oz ? f[2] : 1.0f - f[2]);
					s = &self->sum[at (self, b[0] + ox, b[1] + oy, b[2] + oz) * 9];
					if (a < 3)
					{
						const gfloat m = w * weight;
						const gfloat v = q->b[a] + ((gfloat) ox - f[0]) * self->dx * q->c[a][0] +
						                 ((gfloat) oy - f[1]) * self->dx * q->c[a][1] +
						                 ((gfloat) oz - f[2]) * self->dx * q->c[a][2];

						s[a] += m * v;
						s[a + 3] += m;
					}
					else
					{
						s[6] += w;
						s[7] += w * weight;
						s[8] += w * thick;
					}
				}
			}
		}
	}
}

/* The bell of cohere(), binomial: a variance of 2 cells squared. */
#define REACH (4)
static const gfloat bell[REACH + 1] = { 70.0f / 256.0f, 56.0f / 256.0f, 28.0f / 256.0f, 8.0f / 256.0f, 1.0f / 256.0f };

/* Whether a place is inside, by its blurred filling: a cell that a flat surface
 * goes through, by how much of it is.  1 however crowded it is within, or liquid
 * would run to where there is more of it. */
#define EDGE (2.05f)

/* A dx / sigma: root (2 pi) by the width of the bell and that edge, and 3 %
 * for what particles in a ball lose to it. */
#define PULL (1.79f)

/* What thin liquid counts for, less than that surface has: where liquid clings, a
 * layer half a cell thick has to know of itself, or it stays where it was
 * splashed and nothing draws it together. */
#define THIN (0.8f)

static inline gfloat
inside_of (gfloat   filled,
           gboolean clings)
{
	const gfloat f = CLAMP (0.5f + EDGE * (filled - 0.5f), 0.0f, 1.0f);

	return clings ? MAX (f, MIN (THIN * filled, 1.0f)) : f;
}

/* Particles in cells emptier than this are not held by the pressure of the
 * liquid beside them, and are drawn to it. */
#define LOOSE (0.3f)

static inline gfloat
loose_of (gfloat   filled,
          gboolean clings)
{
	return clings ? CLAMP ((0.5f - filled) / 0.1f, 0.0f, 1.0f) : MAX (1.0f - filled / LOOSE, 0.0f);
}

/* The mouth a point is in, or before: there thick liquid goes as fast as it is
 * pushed, and holds what hangs from it. */
static gint
mouth_at (const LrgLiquidParticles *self,
          const gfloat             *w)
{
	guint k;

	for (k = 0; k < self->n_mouths; k++)
	{
		const gfloat *m = self->mouths[k];
		const gfloat  d[3] = { w[0] - m[0], w[1] - m[1], w[2] - m[2] };
		const gfloat  s = (d[0] * m[4] + d[1] * m[5] + d[2] * m[6]) * m[7];
		const gfloat  r2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - s * s;

		if (s > -(NOZZLE + 0.6f) * self->dx && s < 0.25f * self->dx && r2 < m[3] * m[3])
			return (gint) k;
	}
	return -1;
}

/* Only the part of the grid with liquid, now or a step ago, is looked at. */
#define NODE_LOOP(limit_x, limit_y) \
	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++) \
		for (y = self->busy[1]; y < MIN ((limit_y), self->busy[4]); y++) \
			for (x = self->busy[0]; x < MIN ((limit_x), self->busy[3]); x++)

static void
faces (guint    first,
       guint    last,
       guint    worker,
       gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	NODE_LOOP (self->n[0] + 1, self->n[1] + 1)
	{
		const gint   i = at (self, x, y, z);
		gfloat      *s = &self->sum[i * 9];
		gfloat      *u = &self->u[i * 4];
		gfloat      *blend = &self->blend[i * 4];
		const guint8 solid = self->solid[i];
		const gint   c[3] = { x, y, z };
		gint         bits = 0;
		gboolean     hard = (solid & 1) || x == self->n[0] || y == self->n[1] || z == self->n[2];
		gint         a;
		guint        k;

		gint         mine = -1;       /* the part this cell's middle is in */
		gboolean     near;

		near = is_near (self, c);
		if (near && !hard)
		{
			mine = part_at (self, x, y, z);
			hard = mine >= 0;
		}
		for (a = 0; a < 3; a++)
		{
			gboolean shut = (solid & (2 << a)) != 0;
			gboolean deep = FALSE;
			gfloat   vs = 0.0f;

			u[a] = 0.0f;
			if (s[a + 3] > 0.005f)
			{
				u[a] = s[a] / s[a + 3] + self->gravity[a] * job->dt;
				bits |= VALID (a);
			}
			if (hard && job->slip)
				deep = c[a] == 0 || (self->solid[i - step[a]] & 1) != 0 ||
				       (near && part_at (self, x - (a == 0), y - (a == 1), z - (a == 2)) >= 0);
			if (near)
			{
				/* closed when a cell on either side is, or its own middle */
				gfloat w[3];
				gint   part = mine;

				for (k = 0; k < 3; k++)
					w[k] = self->origin[k] + ((gfloat) c[k] + ((gint) k == a ? 0.0f : 0.5f)) * self->dx;
				if (part < 0 && c[a] > 0)
					part = part_at (self, x - (a == 0), y - (a == 1), z - (a == 2));
				for (k = 0; k < self->n_parts && part < 0; k++)
				{
					gfloat m[3];

					if (part_distance (&self->parts[k], w, m) < 0.0f)
						part = (gint) k;
				}
				if (part >= 0)
				{
					gfloat v[3];

					shut = TRUE;
					part_velocity (&self->parts[part], w, v);
					vs = v[a];
					/* what flew at it stops there; what slides along in its skin
					 * does not */
					if (self->watched && !deep && s[a + 3] > 0.005f && is_above (self, w, (guint) part))
					{
						gfloat j[3] = { 0.0f, 0.0f, 0.0f };

						j[a] = s[a + 3] * (u[a] - vs);
						shove (self, worker, (guint) part, w, j);
					}
				}
			}
			if (self->n_mouths > 0 && !shut && !hard)
			{
				const gfloat w[3] = { self->origin[0] + ((gfloat) x + (a == 0 ? 0.0f : 0.5f)) * self->dx,
					                  self->origin[1] + ((gfloat) y + (a == 1 ? 0.0f : 0.5f)) * self->dx,
					                  self->origin[2] + ((gfloat) z + (a == 2 ? 0.0f : 0.5f)) * self->dx };
				const gint   mouth = mouth_at (self, w);

				if (mouth >= 0)
				{
					shut = TRUE;
					vs = self->mouths[mouth][4 + a];
				}
			}
			if (shut)
			{
				u[a] = vs;
				bits |= VALID (a) | SHUT (a) | (deep ? DEEP (a) : 0);
			}
		}
		u[3] = (gfloat) bits;
		blend[0] = s[6] / PER_CELL;
		blend[1] = s[6] > 0.0f ? s[7] / s[6] : 1.0f;
		blend[2] = s[6] > 0.0f && !job->slip ? expf (s[8] / s[6]) : 0.0f;
		blend[3] = hard ? 1.0f : 0.0f;
		if (self->clings)
		{
			const gfloat wets[2] = { mine >= 0 ? self->parts[mine].v[3] : self->wall_wets[0], mine >= 0 ? self->parts[mine].w[3] : self->wall_wets[1] };

			/* between the two it is what keeps the edge where it is */
			if (hard || x == 0 || y == 0 || z == 0 || x == self->n[0] - 1 || y == self->n[1] - 1 || z == self->n[2] - 1)
				self->holds[i] = CLAMP (self->holds[i] != 0.0f ? self->holds[i] : 0.5f * (wets[0] + wets[1]), wets[0], wets[1]);
			else
				self->holds[i] = 0.0f;
		}
	}
}

static inline gboolean
shut (const LrgLiquidParticles *self,
      gint                      i,
      gint                      a)
{
	return ((gint) self->u[i * 4 + 3] & SHUT (a)) != 0;
}

static void
types (guint    first,
       guint    last,
       guint    worker,
       gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	NODE_LOOP (self->n[0] + 1, self->n[1] + 1)
	{
		const gint i = at (self, x, y, z);
		gfloat    *c = &self->cell[i * 4];
		gfloat     full = self->blend[i * 4];
		gint       closed = 0;
		gint       a;

		if (x == self->n[0] || y == self->n[1] || z == self->n[2])
		{
			c[0] = c[1] = c[2] = c[3] = 0.0f;
			continue;
		}
		for (a = 0; a < 3; a++)
		{
			gint k = (shut (self, i, a) ? 1 : 0) + (shut (self, i + step[a], a) ? 1 : 0);

			full /= 1.0f - 0.125f * (gfloat) k;
			closed += k;
		}
		c[1] = 0.0f;
		c[2] = self->blend[i * 4 + 3] > 0.5f || closed == 6 ? 0.0f : 1.0f;
		c[3] = full;
	}
}

static void
blur (guint    first,
      guint    last,
      guint    worker,
      gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		gfloat s = 0.0f;
		gfloat w = 0.0f;
		gint   i;
		gint   j;
		gint   k;

		for (k = MAX (z - 1, 0); k <= MIN (z + 1, self->n[2] - 1); k++)
			for (j = MAX (y - 1, 0); j <= MIN (y + 1, self->n[1] - 1); j++)
				for (i = MAX (x - 1, 0); i <= MIN (x + 1, self->n[0] - 1); i++)
				{
					const gfloat *c = &self->cell[at (self, i, j, k) * 4];
					gfloat        f = (gfloat) ((2 - ABS (i - x)) * (2 - ABS (j - y)) * (2 - ABS (k - z)));

					if (c[2] < 0.5f)
						continue;
					s += f * MIN (c[3], 2.0f);
					w += f;
				}
		self->spare[at (self, x, y, z) * 4] = w > 0.0f ? s / w : 0.0f;
	}
}

/* A cell is liquid when its middle is, by the blurred fillings; those also say
 * where between two cells the surface lies. */
static void
settle (guint    first,
        guint    last,
        guint    worker,
        gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		const gint i = at (self, x, y, z);
		gfloat    *c = &self->cell[i * 4];

		self->blend[i * 4 + 2] = self->spare[i * 4];
		if (c[2] > 0.5f)
			c[2] = MAX (self->spare[i * 4], job->tension > 0.0f ? 0.0f : 0.9f * c[3]) >= 0.5f ? 2.0f : 1.0f;
		c[0] = c[2] == 2.0f ? CLAMP (c[0] * job->again, -job->most, job->most) : 0.0f;
	}
}

/* Liquid pulls at liquid.  The energy of a surface is what its two sides miss
 * of each other: sigma times the area is A times the sum of (1 - f) G * f, where
 * f is 1 inside and G a bell some cells wide (Esedoglu and Otto 2015).  What a
 * piece of liquid gains or loses in it by moving is A (1 - 2 G * f).  On the
 * surface that is sigma times the curvature, without a derivative taken of the
 * count of particles, and beside it a slope that draws in what is loose.  Three
 * runs along the axes, over the second and third number of @spare into the first
 * of @blend, there as the speed it gives in a step. */
static void
cohere (guint    first,
        guint    last,
        guint    worker,
        gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gint          a = (gint) job->along;
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		const gint i = at (self, x, y, z);
		const gint pos[3] = { x, y, z };
		gfloat     s = 0.0f;
		gint       k;

		for (k = -REACH; k <= REACH; k++)
		{
			const gfloat w = bell[ABS (k)];
			const gint   j = (i + k * step[a]) * 4;

			if (pos[a] + k < 0 || pos[a] + k >= self->n[a])
				/* beyond a side of the box it is as in the last cell before */
				s += w * (self->clings ? 0.5f + 0.5f * self->holds[i + ((pos[a] + k < 0 ? 0 : self->n[a] - 1) - pos[a]) * step[a]] : WET);
			else if (pos[a] + k < self->busy[a] || pos[a] + k >= self->busy[3 + a])
				continue;
			else if (a > 0)
				s += w * self->spare[j + a];
			else
				s += w * (self->cell[j + 2] < 0.5f ? (self->clings ? 0.5f + 0.5f * self->holds[j / 4] : WET) :
				          inside_of (self->spare[j], self->clings));
		}
		if (a < 2)
			self->spare[i * 4 + a + 1] = s;
		else
		{
			/* where there is nothing yet there is no tension of its own */
			const gfloat own = job->skin != NULL && job->skin[i] > 0.0f ? job->skin[i] : self->liquids[0]->surface_tension;

			self->blend[i * 4] = job->tension * own * PULL / self->dx * (1.0f - 2.0f * s);
		}
	}
}

/* The pressure on the surface between a cell of liquid and one of air. */
static inline gfloat
skin_at (const LrgLiquidParticles *self,
         gint                      i,
         gint                      j)
{
	const gfloat here = self->blend[i * 4 + 2] - 0.5f;
	const gfloat drop = self->blend[i * 4 + 2] - self->blend[j * 4 + 2];
	const gfloat share = drop > 1e-3f ? CLAMP (here / drop, 0.0f, 1.0f) : 1.0f;

	return self->blend[i * 4] + share * (self->blend[j * 4] - self->blend[i * 4]);
}

/* An edge that is held: where the liquid comes on over a solid cell the angle
 * there gets larger, where it goes back smaller, until it is that at which the
 * edge moves.  What a third of a cell of way makes of it holds against as much
 * as the difference of the two angles bears.
 *
 * The pull reaches four cells, into the wall and along it.  So what one cell at the
 * edge has learnt goes on to those round it that touch no edge, a little less from
 * each to the next: with only the first layer of the wall held, a third of the hold
 * was missing, and at each new cell the edge came to it had to be made again, which
 * let drops creep.
 *
 * Two rounds: first the cells at an edge, each for itself, then those that ask their
 * neighbours.  In one, what they were told would hang on which thread was faster. */
#define STIFF (3.0f)
#define PASS_ON (0.95f)
#define EDGE_STEEP (0.12f)
#define ROUND   (3)          /* cells round there whose mean is the speed of an edge */
#define FULL  (0.8f)       /* where the speed at an edge is taken: further out it is that of loose particles */

static void
hold (guint    first,
      guint    last,
      guint    worker,
      gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		const gint     i = at (self, x, y, z);
		const gint     c[3] = { x, y, z };
		const gboolean open = self->cell[i * 4 + 2] >= 0.5f;
		gfloat         wets[2] = { self->wall_wets[0], self->wall_wets[1] };
		gint           part = -1;
		gfloat         rate = 0.0f;
		gfloat         weight = 0.0f;
		gfloat         v[3] = { 0.0f, 0.0f, 0.0f };
		gint           k;
		gint           a;

		if (open && x > 0 && y > 0 && z > 0 && x < self->n[0] - 1 && y < self->n[1] - 1 && z < self->n[2] - 1)
			continue;
		if (!open && is_near (self, c))
			part = part_at (self, x, y, z);
		if (part >= 0)
		{
			const gfloat w[3] = { self->origin[0] + ((gfloat) x + 0.5f) * self->dx, self->origin[1] + ((gfloat) y + 0.5f) * self->dx,
				                  self->origin[2] + ((gfloat) z + 0.5f) * self->dx };

			wets[0] = self->parts[part].v[3];
			wets[1] = self->parts[part].w[3];
			part_velocity (&self->parts[part], w, v);
		}
		if (!job->second)
			self->at_edge[i] = FALSE;
		if (wets[1] - wets[0] < 1e-4f || (job->second && self->at_edge[i]))
			continue;
		for (k = 0; k < 6 && !job->second; k++)
		{
			const gint b = k >> 1;
			gint       j = open ? i : k & 1 ? i + step[b] : i - step[b];
			gint       p[3] = { x, y, z };
			gfloat     slope[3] = { 0.0f, 0.0f, 0.0f };
			gfloat     steep;
			gint       round;

			/* a cell of liquid at a side of the box, or one beside a solid one */
			if ((k & 1 ? c[b] + 1 >= self->n[b] : c[b] == 0) != open || self->cell[j * 4 + 2] < 0.5f)
				continue;
			p[b] += open ? 0 : k & 1 ? 1 : -1;
			/* how the liquid thins out along the wall, over as many cells as
			 * the pull reaches */
			for (a = 0; a < 3; a++)
			{
				gfloat low = self->blend[j * 4 + 2];
				gfloat high = low;
				gint   m;

				for (m = 1; m <= 2 && a != b && p[a] - m >= 0 && self->cell[(j - m * step[a]) * 4 + 2] > 0.5f; m++)
					low = self->blend[(j - m * step[a]) * 4 + 2];
				for (m = 1; m <= 2 && a != b && p[a] + m < self->n[a] && self->cell[(j + m * step[a]) * 4 + 2] > 0.5f; m++)
					high = self->blend[(j + m * step[a]) * 4 + 2];
				slope[a] = 0.25f * (MIN (high, 1.0f) - MIN (low, 1.0f));
			}
			steep = sqrtf (slope[0] * slope[0] + slope[1] * slope[1] + slope[2] * slope[2]);
			/* less is no edge but chance: how full cells are inside a drop differs
			 * by a fifth from one to the next */
			if (steep < EDGE_STEEP)
				continue;
			/* inwards, to where it is liquid */
			for (round = 0; round < 4 && self->blend[j * 4 + 2] < FULL; round++)
			{
				gint best = -1;
				gint up = 0;

				for (a = 0; a < 3; a++)
					if (a != b && (best < 0 || fabsf (slope[a]) > fabsf (slope[best])))
						best = a;
				for (a = 0; a < 3; a++)
					if (a != b && a != best && fabsf (slope[a]) > 0.5f * fabsf (slope[best]) && round % 2 == 1)
						best = a;
				up = slope[best] > 0.0f ? 1 : -1;
				if (p[best] + up < 0 || p[best] + up >= self->n[best] || self->cell[(j + up * step[best]) * 4 + 2] < 0.5f)
					break;
				p[best] += up;
				j += up * step[best];
			}
			if (self->blend[j * 4 + 2] < 0.5f)
				continue;
			{
				/* the liquid there as a whole: one cell trembles a hundred times
				 * faster than a drop creeps */
				gfloat mean[3] = { 0.0f, 0.0f, 0.0f };
				gfloat full = 0.0f;
				gint   q[3];

				for (q[2] = MAX (p[2] - ROUND, 0); q[2] <= MIN (p[2] + ROUND, self->n[2] - 1); q[2]++)
					for (q[1] = MAX (p[1] - ROUND, 0); q[1] <= MIN (p[1] + ROUND, self->n[1] - 1); q[1]++)
						for (q[0] = MAX (p[0] - ROUND, 0); q[0] <= MIN (p[0] + ROUND, self->n[0] - 1); q[0]++)
						{
							const gint   o = at (self, q[0], q[1], q[2]);
							const gfloat w = MIN (self->blend[o * 4 + 2], 1.0f);

							if (self->cell[o * 4 + 2] < 0.5f || w < 0.5f)
								continue;
							full += w;
							for (a = 0; a < 3; a++)
								mean[a] += w * 0.5f * (self->u[o * 4 + a] + self->u[(o + step[a]) * 4 + a]);
						}
				for (a = 0; a < 3; a++)
					rate -= slope[a] / steep * (mean[a] / full - v[a]);
			}
			weight += 1.0f;
		}
		if (!job->second)
		{
			if (weight <= 0.0f)
				continue;
			self->at_edge[i] = TRUE;
			self->holds[i] -= STIFF * (wets[1] - wets[0]) * rate / weight * job->dt / self->dx;
		}
		else
		{
			const gfloat mean = 0.5f * (wets[0] + wets[1]);
			gfloat       most = 0.0f;

			/* every second cell, so that nobody reads what another writes */
			if (((x + y + z) & 1) != job->color)
				continue;
			for (k = 0; k < 6; k++)
			{
				const gint b = k >> 1;
				const gint o = c[b] + (k & 1 ? 1 : -1);
				gfloat     there;

				if (o < 0 || o >= self->n[b])
					continue;
				there = self->holds[k & 1 ? i + step[b] : i - step[b]];
				if (there != 0.0f && fabsf (there - mean) > fabsf (most))
					most = there - mean;
			}
			self->holds[i] = mean + PASS_ON * most;
		}
		self->holds[i] = CLAMP (self->holds[i], wets[0], wets[1]);
	}
}

/* The friction in the wedge there, 3 eta l / theta for each metre of edge and
 * m/s (de Gennes 1985), l being 11.  No more than that: particles at an edge are
 * never quite at rest, and four times as much friction carried a fifth of the water
 * that should have climbed between two plates. */
static gfloat
edge_drag (const LrgLiquidParticles *self,
           gfloat                    dt)
{
	const LrgLiquid *l = self->liquids[0];

	return 3.0f * 11.0f * l->viscosity / (l->density * self->dx * self->dx) * dt;
}

/* How much of its speed along the wall a cell at an edge loses in a step, 0 to
 * 1. */
static gfloat
edge_at (const LrgLiquidParticles *self,
         const gint               *c,
         gint                      i,
         gint                      along,
         gfloat                    drag,
         gfloat                   *out_speed)
{
	const gint   step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat here = self->blend[i * 4 + 2];
	gint         k;

	if (self->cell[i * 4 + 2] < 0.5f || here < 0.02f)
		return 0.0f;
	for (k = 0; k < 6; k++)
	{
		const gint b = k >> 1;
		gfloat     thin = 0.0f;
		gint       a;

		if (b == along || !shut (self, k & 1 ? i + step[b] : i, b))
			continue;
		for (a = 0; a < 3; a++)
		{
			if (a == b)
				continue;
			if (c[a] > 0 && self->cell[(i - step[a]) * 4 + 2] > 0.5f)
				thin = MAX (thin, fabsf (MIN (self->blend[(i - step[a]) * 4 + 2], 1.0f) - MIN (here, 1.0f)));
			if (c[a] + 1 < self->n[a] && self->cell[(i + step[a]) * 4 + 2] > 0.5f)
				thin = MAX (thin, fabsf (MIN (self->blend[(i + step[a]) * 4 + 2], 1.0f) - MIN (here, 1.0f)));
		}
		if (thin < 0.12f)
			continue;
		*out_speed = 0.0f;
		{
			const gint o[3] = { c[0] + (b == 0 ? (k & 1 ? 1 : -1) : 0), c[1] + (b == 1 ? (k & 1 ? 1 : -1) : 0),
				                c[2] + (b == 2 ? (k & 1 ? 1 : -1) : 0) };

			if (is_near (self, o))
			{
				const gint part = part_at (self, o[0], o[1], o[2]);

				if (part >= 0)
				{
					const gfloat w[3] = { self->origin[0] + ((gfloat) o[0] + 0.5f) * self->dx, self->origin[1] + ((gfloat) o[1] + 0.5f) * self->dx,
						                  self->origin[2] + ((gfloat) o[2] + 0.5f) * self->dx };
					gfloat       v[3];

					part_velocity (&self->parts[part], w, v);
					*out_speed = v[along];
				}
			}
		}
		return 1.0f - expf (-drag);
	}
	return 0.0f;
}

static void
rub_edges (guint    first,
           guint    last,
           guint    worker,
           gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat        drag = edge_drag (self, job->dt);
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		const gint c[3] = { x, y, z };
		const gint i = at (self, x, y, z);
		gint       a;

		for (a = 0; a < 3; a++)
		{
			gint   o[3] = { x, y, z };
			gfloat to = 0.0f;
			gfloat other = 0.0f;
			gfloat lose;
			gfloat more;

			if (shut (self, i, a) || c[a] == 0)
				continue;
			o[a]--;
			lose = edge_at (self, c, i, a, drag, &to);
			more = edge_at (self, o, i - step[a], a, drag, &other);
			if (more > lose)
			{
				lose = more;
				to = other;
			}
			self->u[i * 4 + a] += lose * (to - self->u[i * 4 + a]);
		}
	}
}

static void
source (guint    first,
        guint    last,
        guint    worker,
        gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	last = MIN (last, (guint) MAX (self->n[2] - self->busy[2], 0));
	NODE_LOOP (self->n[0], self->n[1])
	{
		const gint i = at (self, x, y, z);
		const gint pos[3] = { x, y, z };
		gfloat    *c = &self->cell[i * 4];
		gfloat     out = 0.0f;
		gfloat     t = 0.0f;
		gboolean   air = FALSE;
		gint       a;

		if (c[2] < 0.5f)
			continue;
		if (c[2] < 1.5f)
			continue;
		for (a = 0; a < 3; a++)
		{
			const gint j = i + step[a];

			out += self->u[j * 4 + a] - self->u[i * 4 + a];
			if (pos[a] + 1 < self->n[a] && !shut (self, j, a) && self->cell[j * 4 + 2] == 1.0f)
				air = TRUE;
			if (pos[a] > 0 && !shut (self, i, a) && self->cell[(i - step[a]) * 4 + 2] == 1.0f)
				air = TRUE;
		}
		/* All of it within a sixtieth of a second: room made later than it
		 * was lost lifts the liquid out of step with its waves, which then
		 * grow by themselves. */
		t = self->blend[i * 4 + 2] - 1.0f;
		if (t < 0.0f && air)
			t = 0.0f;
		t *= job->room * job->hurry;
		c[1] = job->second ? t * self->dx / job->dt : -out;
		if (job->second || job->rest)
			self->blend[i * 4 + 3] = 0.0f;
	}
}

static void
pressure (guint    first,
          guint    last,
          guint    worker,
          gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gboolean      apart = job->second || job->rest;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	for (z = (gint) first + self->busy[2]; z < MIN ((gint) last + self->busy[2], self->n[2]); z++)
		for (y = self->busy[1]; y < MIN (self->n[1], self->busy[4]); y++)
			for (x = self->busy[0] + ((self->busy[0] + y + z + job->color) & 1); x < MIN (self->n[0], self->busy[3]); x += 2)
			{
				const gint i = at (self, x, y, z);
				gfloat    *c = &self->cell[i * 4];
				gfloat    *q = apart ? &self->blend[i * 4 + 3] : c;
				gfloat     sum;
				gfloat     diag = 0.0f;
				gfloat     rho;
				gint       k;

				if (c[2] != 2.0f)
					continue;
				sum = c[1];
				rho = self->blend[i * 4 + 1];
				for (k = 0; k < 6; k++)
				{
					const gint    a = k >> 1;
					const gint    j = k & 1 ? i + step[a] : i - step[a];
					const gfloat *o;
					gfloat        b;

					if (shut (self, k & 1 ? j : i, a))
						continue;
					o = &self->cell[j * 4];
					if (o[2] == 2.0f)
					{
						b = 2.0f / (rho + self->blend[j * 4 + 1]);
						sum += b * (apart ? self->blend[j * 4 + 3] : o[0]);
						diag += b;
					}
					else if (o[2] == 1.0f)
					{
						b = 1.0f / (rho * _lrg_liquid_share_of (self->blend[i * 4 + 2], self->blend[j * 4 + 2]));
						if (!apart && job->tension > 0.0f)
							sum += b * skin_at (self, i, j);
						diag += b;
					}
				}
				if (diag > 0.0f)
					*q += 1.7f * (sum / diag - *q);
			}
}

/* The pressure of a cell of liquid on the part beside it.  A cell holds 8
 * particles, and pressure is kept as the speed it gives them. */
static void
lean (LrgLiquidParticles *self,
      guint               worker,
      const gint         *c,
      gint                i,
      gint                j,
      gint                a)
{
	const gboolean up = self->cell[i * 4 + 2] == 2.0f && self->cell[j * 4 + 2] == 0.0f;
	const gboolean down = self->cell[i * 4 + 2] == 0.0f && self->cell[j * 4 + 2] == 2.0f;
	gfloat         push[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         m[3];
	gfloat         w[3];
	gint           part;
	guint          k;

	if (!up && !down)
		return;
	for (k = 0; k < 3; k++)
		w[k] = self->origin[k] + ((gfloat) c[k] + ((gint) k == a ? 0.0f : 0.5f)) * self->dx;
	part = up ? part_at (self, c[0] - (a == 0), c[1] - (a == 1), c[2] - (a == 2)) : part_at (self, c[0], c[1], c[2]);
	for (k = 0; k < self->n_parts && part < 0; k++)
		if (part_distance (&self->parts[k], w, m) < 0.0f)
			part = (gint) k;
	if (part < 0 || !is_above (self, w, (guint) part))
		return;
	push[a] = up ? -PER_CELL * self->cell[i * 4] : PER_CELL * self->cell[j * 4];
	shove (self, worker, (guint) part, w, push);
}

static void
project (guint    first,
         guint    last,
         guint    worker,
         gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gboolean      apart = job->second || job->rest;
	const gboolean      pull = !apart && job->tension > 0.0f;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	NODE_LOOP (self->n[0] + 1, self->n[1] + 1)
	{
		const gint    i = at (self, x, y, z);
		const gint    pos[3] = { x, y, z };
		const gfloat *c = &self->cell[i * 4];
		gfloat       *v = &self->spare[i * 4];
		gint          a;

		memcpy (v, &self->u[i * 4], 4 * sizeof (gfloat));
		if (x == self->n[0] || y == self->n[1] || z == self->n[2])
			continue;
		for (a = 0; a < 3; a++)
		{
			const gint    j = i - step[a];
			const gfloat *o;
			gfloat        here;
			gfloat        there;

			if (pos[a] > 0 && self->watched && !apart && shut (self, i, a) && is_near (self, pos))
				lean (self, worker, pos, i, j, a);
			if (pos[a] == 0 || shut (self, i, a))
				continue;
			o = &self->cell[j * 4];
			here = c[2] != 2.0f ? 0.0f : apart ? self->blend[i * 4 + 3] : c[0];
			there = o[2] != 2.0f ? 0.0f : apart ? self->blend[j * 4 + 3] : o[0];
			if (c[2] == 2.0f && o[2] == 2.0f)
				v[a] -= 2.0f / (self->blend[i * 4 + 1] + self->blend[j * 4 + 1]) * (here - there);
			else if (c[2] == 2.0f && o[2] == 1.0f)
				v[a] -= (here - (pull ? skin_at (self, i, j) : 0.0f)) /
				        (self->blend[i * 4 + 1] * _lrg_liquid_share_of (self->blend[i * 4 + 2], self->blend[j * 4 + 2]));
			else if (c[2] == 1.0f && o[2] == 2.0f)
				v[a] -= ((pull ? skin_at (self, j, i) : 0.0f) - there) /
				        (self->blend[j * 4 + 1] * _lrg_liquid_share_of (self->blend[j * 4 + 2], self->blend[i * 4 + 2]));
			else if (pull && c[2] == 1.0f && o[2] == 1.0f && ((gint) v[3] & VALID (a)))
				v[a] -= loose_of (0.5f * (self->blend[i * 4 + 2] + self->blend[j * 4 + 2]), self->clings) * 2.0f /
				        (self->blend[i * 4 + 1] + self->blend[j * 4 + 1]) * (self->blend[i * 4] - self->blend[j * 4]);
		}
	}
}

/* Velocities one face further out.  Those inside of walls become what flows
 * beside them, or water would stick to a wall for the width of a cell. */
static void
spread (guint    first,
        guint    last,
        guint    worker,
        gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint                x;
	gint                y;
	gint                z;

	NODE_LOOP (self->n[0] + 1, self->n[1] + 1)
	{
		const gint i = at (self, x, y, z);
		const gint pos[3] = { x, y, z };
		gfloat    *v = &job->to[i * 4];
		gint       bits;
		gint       a;

		memcpy (v, &job->from[i * 4], 4 * sizeof (gfloat));
		bits = (gint) v[3];
		if ((bits & 7) == 7 && (bits & (DEEP (0) | DEEP (1) | DEEP (2))) == 0)
			continue;
		for (a = 0; a < 3; a++)
		{
			gfloat s = 0.0f;
			gfloat w = 0.0f;
			gint   k;

			if ((bits & (VALID (a) | DEEP (a))) == VALID (a))
				continue;
			for (k = 0; k < 6; k++)
			{
				const gint    d = k >> 1;
				const gfloat *o;

				if (k & 1 ? pos[d] == self->n[d] : pos[d] == 0)
					continue;
				o = &job->from[(k & 1 ? i + step[d] : i - step[d]) * 4];
				if (((gint) o[3] & (VALID (a) | SHUT (a))) != VALID (a))
					continue;
				s += o[a];
				w += 1.0f;
			}
			if (w > 0.0f)
			{
				v[a] = s / w;
				if (bits & DEEP (a))
					bits |= COPIED (a);
				bits = (bits | VALID (a)) & ~(SHUT (a) | DEEP (a));
			}
		}
		v[3] = (gfloat) bits;
	}
}

/* The pressure so far and what was missing in it.  Where friction left liquid
 * running together the stress of that belongs to it too (Timmermans, Minev and
 * van de Vosse 1996), or thick liquid would creep for want of pressure. */
static void
join (guint    first,
      guint    last,
      guint    worker,
      gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gint          step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const gfloat       *hold = _lrg_liquid_viscous_get_hold (self->viscous);
	gint                x;
	gint                y;
	gint                z;

	NODE_LOOP (self->n[0] + 1, self->n[1] + 1)
	{
		const gint i = at (self, x, y, z) * 4;

		if (self->cell[i + 2] == 2.0f)
		{
			gfloat thick = hold[i];
			gint   k;

			/* Hard liquid beside thin has no such pressure: the thin gives
			 * way, and what is missing in the hard would throw it. */
			for (k = 0; k < 6 && !job->early; k++)
			{
				const gint j = i + (k & 1 ? 4 : -4) * step[k >> 1];
				const gint c = k < 2 ? x : k < 4 ? y : z;

				if ((k & 1 ? c + 1 < self->n[k >> 1] : c > 0) && self->cell[j + 2] == 2.0f)
					thick = MIN (thick, 30.0f * hold[j]);
			}
			self->cell[i] += self->blend[i + 3] + (job->early ? 0.0f : thick * self->cell[i + 1]);
		}
	}
}

/* How much of the gradient a particle may keep, if the speeds it gives the faces
 * around it are to stay among those it found there, @s.  Where some of these are
 * copies of others a straight line through them can be steeper than they are:
 * the face that was copied gets more than it had, is copied again, and what lies
 * in the corner of a wall is as fast as sound within a few steps. */
static gfloat
hold_back (const gfloat *s,
           gfloat        v,
           const gfloat *f,
           const gfloat *slope)
{
	gfloat least = s[0];
	gfloat most = s[0];
	gfloat up = 0.0f;
	gfloat down = 0.0f;
	gfloat keep = 1.0f;
	guint  k;

	for (k = 1; k < 8; k++)
	{
		least = MIN (least, s[k]);
		most = MAX (most, s[k]);
	}
	for (k = 0; k < 3; k++)
	{
		up += MAX (slope[k] * (1.0f - f[k]), -slope[k] * f[k]);
		down += MAX (-slope[k] * (1.0f - f[k]), slope[k] * f[k]);
	}
	if (up > most - v)
		keep = MIN (keep, MAX (most - v, 0.0f) / up);
	if (down > v - least)
		keep = MIN (keep, MAX (v - least, 0.0f) / down);
	return keep;
}

/* Velocity at a point given in cells, and its gradient when @grad is there. */
static void
sample_u (const LrgLiquidParticles *self,
          const gfloat             *u,
          const gfloat             *x,
          gfloat                   *v,
          gfloat                    (*grad)[4])
{
	gint a;

	for (a = 0; a < 3; a++)
	{
		gint   b[3];
		gfloat f[3];
		gfloat s[8];
		gint   bits = 0;
		gint   k;
		gint   i;

		for (k = 0; k < 3; k++)
		{
			/* along a wall the last face inside counts up to it: those
			 * beyond the box know no pressure and only fall */
			gfloat y = CLAMP (x[k] - (k == a ? 0.0f : 0.5f), 0.0f, (gfloat) self->n[k] - (k == a ? 0.001f : 1.001f));

			b[k] = (gint) y;
			f[k] = y - (gfloat) b[k];
		}
		i = at (self, b[0], b[1], b[2]);
		for (k = 0; k < 8; k++)
		{
			const gfloat *o = &u[(i + (k & 1) + (k >> 1 & 1) * (self->n[0] + 1) + (k >> 2) * (self->n[0] + 1) * (self->n[1] + 1)) * 4];

			s[k] = o[a];
			bits |= (gint) o[3];
		}
		{
			const gfloat x00 = s[0] + f[0] * (s[1] - s[0]);
			const gfloat x10 = s[2] + f[0] * (s[3] - s[2]);
			const gfloat x01 = s[4] + f[0] * (s[5] - s[4]);
			const gfloat x11 = s[6] + f[0] * (s[7] - s[6]);
			const gfloat y0 = x00 + f[1] * (x10 - x00);
			const gfloat y1 = x01 + f[1] * (x11 - x01);

			v[a] = y0 + f[2] * (y1 - y0);
			if (grad != NULL)
			{
				const gfloat inv = 1.0f / self->dx;

				grad[a][0] = ((1.0f - f[2]) * ((1.0f - f[1]) * (s[1] - s[0]) + f[1] * (s[3] - s[2])) +
				              f[2] * ((1.0f - f[1]) * (s[5] - s[4]) + f[1] * (s[7] - s[6]))) * inv;
				grad[a][1] = ((1.0f - f[2]) * (x10 - x00) + f[2] * (x11 - x01)) * inv;
				grad[a][2] = (y1 - y0) * inv;
				if (bits & COPIED (a))
				{
					const gfloat slope[3] = { grad[a][0] * self->dx, grad[a][1] * self->dx, grad[a][2] * self->dx };
					const gfloat keep = hold_back (s, v[a], f, slope);

					for (k = 0; k < 3; k++)
						grad[a][k] *= keep;
				}
			}
		}
	}
}

/* Where too many particles share a cell they make room, as velocities, which
 * are nothing at a wall, cannot part them. */
static void
uncrowd (const LrgLiquidParticles *self,
         gfloat                    most,
         const gfloat             *x,
         gfloat                   *out)
{
	const gint step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint       c[3];
	gint       i;
	gint       a;
	gfloat     f;

	for (a = 0; a < 3; a++)
	{
		c[a] = CLAMP ((gint) x[a], 0, self->n[a] - 1);
		out[a] = 0.0f;
	}
	i = at (self, c[0], c[1], c[2]);
	f = self->cell[i * 4 + 3];
	if (f < 1.5f || self->cell[i * 4 + 2] != 2.0f)
		return;
	for (a = 0; a < 3; a++)
	{
		gfloat below = c[a] > 0 && !shut (self, i, a) ? self->cell[(i - step[a]) * 4 + 3] : f;
		gfloat above = !shut (self, i + step[a], a) ? self->cell[(i + step[a]) * 4 + 3] : f;

		out[a] = most * CLAMP (below - above, -1.0f, 1.0f);
	}
}

/* Drops on their own fly as drops do: the drag of a ball as large as there can
 * be (Pilch and Erdman 1987: a Weber number of 12 breaks it, and none is wider
 * than some 2.2 capillary lengths), or as a particle is.  Over liquid that
 * hangs together the wind drags at the surface (Large and Pond). */
static void
feel_air (const LrgLiquidParticles *self,
          gfloat                    dt,
          const gfloat             *x,
          guint                     kind,
          gfloat                   *v)
{
	const gint      step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const LrgLiquid *l = self->liquids[kind];
	const gfloat   *wind = &self->ground[self->n[0] * self->n[2] * 4];
	gfloat          w[3] = { 0.0f, 0.0f, 0.0f };
	gfloat          g[3];
	gint            b[3];
	gint            c[3];
	gfloat          sum;
	gfloat          alone;
	gfloat          speed;
	gint            i;
	gint            a;
	guint           k;

	for (a = 0; a < 3; a++)
	{
		c[a] = CLAMP ((gint) x[a], 0, self->n[a] - 1);
		g[a] = CLAMP (x[a] / (gfloat) self->n[a] * PLACES - 0.5f, 0.0f, PLACES - 1.001f);
		b[a] = (gint) g[a];
		g[a] -= (gfloat) b[a];
	}
	for (k = 0; k < 8; k++)
	{
		const gfloat  t = (k & 1 ? g[0] : 1.0f - g[0]) * (k & 2 ? g[1] : 1.0f - g[1]) * (k & 4 ? g[2] : 1.0f - g[2]);
		const gfloat *o = &wind[(b[0] + (gint) (k & 1) + PLACES * (b[1] + (gint) (k >> 1 & 1) + PLACES * (b[2] + (gint) (k >> 2)))) * 4];

		for (a = 0; a < 3; a++)
			w[a] += t * o[a];
	}
	i = at (self, c[0], c[1], c[2]);
	sum = MIN (self->cell[i * 4 + 3], 1.0f);
	for (a = 0; a < 3; a++)
	{
		sum += MIN (self->cell[(c[a] > 0 ? i - step[a] : i) * 4 + 3], 1.0f);
		sum += MIN (self->cell[(c[a] + 1 < self->n[a] ? i + step[a] : i) * 4 + 3], 1.0f);
	}
	alone = CLAMP ((sum / 7.0f - 0.08f) / 0.22f, 0.0f, 1.0f);
	alone = 1.0f - alone * alone * (3.0f - 2.0f * alone);
	speed = sqrtf ((v[0] - w[0]) * (v[0] - w[0]) + (v[1] - w[1]) * (v[1] - w[1]) + (v[2] - w[2]) * (v[2] - w[2]));
	if (alone > 0.0f && speed > 0.01f)
	{
		const gfloat most = 2.2f * sqrtf (l->surface_tension / (l->density * 9.81f)) + 1e-5f;
		const gfloat d = MAX (MIN (MIN (0.62f * self->dx, most), 12.0f * l->surface_tension / (AIR * speed * speed)), 1e-4f);
		const gfloat re = speed * d / 1.5e-5f;
		const gfloat flat = d * d / (most * most);
		/* White's ball; the largest drops are flat below, which adds a quarter
		 * (from the speeds of Gunn and Kinzer 1949) */
		const gfloat drag = 0.75f * (24.0f / re + 6.0f / (1.0f + sqrtf (re)) + 0.4f + 0.25f * flat * flat) * AIR / l->density *
		                    speed / d * dt;

		for (a = 0; a < 3; a++)
			v[a] += alone * (w[a] - v[a]) * drag / (1.0f + drag);
	}
	if (alone < 1.0f && !shut (self, i + step[1], 1) && (c[1] + 1 >= self->n[1] || self->cell[(i + step[1]) * 4 + 2] == 1.0f))
	{
		const gfloat dx = w[0] - v[0];
		const gfloat dz = w[2] - v[2];
		const gfloat pull = (1.0f - alone) * dt * AIR * 0.0013f * sqrtf (dx * dx + dz * dz) /
		                    (l->density * self->dx * CLAMP (self->cell[i * 4 + 3], 0.3f, 1.0f));

		v[0] += pull * dx;
		v[2] += pull * dz;
	}
}

/* A particle goes from @from to @to while a part moves as well.  In a step it can
 * go further than a wall is thick, and would come out behind it: here it stops
 * where it meets the wall, and goes on along it.  Parts are convex, so that is
 * all of the way.  Returns whether it met it, and there @m, the way out. */
static gboolean
stop_at (const LrgLiquidParticles *self,
         const Part               *part,
         gfloat                    dt,
         const gfloat             *from,
         gfloat                   *to,
         gfloat                   *m)
{
	const gfloat margin = 0.1f * self->dx;
	const gfloat d = part_distance (part, to, m);
	gfloat       x[3];
	gfloat       way[3];
	gfloat       length;
	gfloat       gone = 0.0f;
	guint        i;
	guint        k;

	/* where it would have been, had the part always been where it is now */
	part_velocity (part, from, x);
	for (k = 0; k < 3; k++)
	{
		x[k] = from[k] + x[k] * dt;
		way[k] = to[k] - x[k];
	}
	length = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	if (d - margin >= length || length < 1e-3f * self->dx)
		return FALSE;
	for (i = 0; i < WAY_POINTS; i++)
	{
		gfloat p[3];
		gfloat s;

		for (k = 0; k < 3; k++)
			p[k] = x[k] + way[k] * gone / length;
		s = part_distance (part, p, m) - margin;
		if (i == 0 && s < -margin)
			return FALSE;
		if (s < 0.01f * self->dx)
		{
			const gfloat left = 1.0f - gone / length;
			const gfloat into = left * (way[0] * m[0] + way[1] * m[1] + way[2] * m[2]);

			if (into >= 0.0f)
				return FALSE;
			for (k = 0; k < 3; k++)
				to[k] = p[k] + left * way[k] - into * m[k];
			return TRUE;
		}
		gone += s;
		if (gone >= length)
			return FALSE;
	}
	return FALSE;
}

/* What moves into a part gives it that much of its speed. */
static void
touch (Job            *job,
       guint           worker,
       guint           part,
       const Particle *q,
       const gfloat   *w,
       const gfloat   *m,
       gfloat         *v)
{
	LrgLiquidParticles *self = job->self;
	gfloat              vs[3];
	gfloat              into = 0.0f;
	guint               k;

	part_velocity (&self->parts[part], w, vs);
	for (k = 0; k < 3; k++)
		into += (v[k] - vs[k]) * m[k];
	if (into >= 0.0f)
		return;
	if (self->watched && is_above (self, w, part))
	{
		const gfloat weight = job->loaded ? q->c[0][3] : job->weight[(gint) q->a[3]];
		const gfloat j[3] = { m[0] * into * weight, m[1] * into * weight, m[2] * into * weight };

		shove (self, worker, part, w, j);
	}
	for (k = 0; k < 3; k++)
		v[k] -= m[k] * into;
}

static void
gather (guint    first,
        guint    last,
        guint    worker,
        gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	const gfloat        inv = 1.0f / self->dx;
	const gfloat        keep = expf (-job->eddies * job->dt);
	gfloat              fastest = job->fastest[worker];
	guint               i;

	for (i = first; i < last; i++)
	{
		Particle *q = &self->p[i];
		gfloat    x[3];
		gfloat    mid[3];
		gfloat    v[3];
		gfloat    move[3];
		gfloat    crowd[3];
		gfloat    w[3];
		gfloat    far;
		gint      pieces;
		gint      s;
		guint     k;

		if (q->a[3] < 0.0f)
			continue;
		for (k = 0; k < 3; k++)
			x[k] = (q->a[k] - self->origin[k]) * inv;
		sample_u (self, self->u, x, v, q->c);
		for (k = 0; k < 9; k++)
			q->c[k / 3][k % 3] *= keep;
		for (k = 0; k < 3; k++)
			mid[k] = x[k] + 0.5f * job->dt * inv * v[k];
		sample_u (self, self->spare, mid, move, NULL);
		if (self->wind != NULL)
			feel_air (self, job->dt, x, (guint) q->a[3], v);
		far = 0.0f;
		uncrowd (self, MIN (8.0f * job->dt, 0.06f) * job->hurry, x, crowd);
		for (k = 0; k < 3; k++)
		{
			move[k] *= job->dt * inv;
			move[k] += crowd[k];
			if (job->drift != NULL)
				move[k] += CLAMP (job->drift[i * 3 + k] * inv, -0.5f, 0.5f);
			far = MAX (far, fabsf (move[k]));
		}
		pieces = CLAMP ((gint) ceilf (far), 1, 6);
		for (s = 0; s < pieces; s++)
		{
			for (k = 0; k < 3; k++)
			{
				gint   c[3];
				gfloat y;
				gint   d;
				gint   face = 0;
				guint  a;

				for (a = 0; a < 3; a++)
					c[a] = CLAMP ((gint) floorf (x[a]), 0, self->n[a] - 1);
				y = x[k] + CLAMP (move[k] / (gfloat) pieces, -1.0f, 1.0f);
				d = c[k];
				if (y >= (gfloat) (c[k] + 1))
				{
					d++;
					face = at (self, c[0] + (k == 0), c[1] + (k == 1), c[2] + (k == 2));
				}
				else if (y < (gfloat) c[k])
				{
					d--;
					face = at (self, c[0], c[1], c[2]);
				}
				if (d != c[k] && (d < 0 || d >= self->n[k] || (self->solid[face] & (2 << k))))
				{
					y = d > c[k] ? (gfloat) (c[k] + 1) - 0.01f : (gfloat) c[k] + 0.01f;
					v[k] = 0.0f;
				}
				x[k] = y;
			}
		}
		for (k = 0; k < 3; k++)
			w[k] = self->origin[k] + x[k] * self->dx;
		{
			const gint c[3] = { (gint) x[0], (gint) x[1], (gint) x[2] };
			const gint b[3] = { (gint) ((q->a[0] - self->origin[0]) * inv), (gint) ((q->a[1] - self->origin[1]) * inv),
				                (gint) ((q->a[2] - self->origin[2]) * inv) };
			gboolean   met = is_near (self, c) || is_near (self, b);
			gint       round;

			s = met ? 0 : (gint) self->n_parts;
			/* what slides along one stave of a cup meets the next */
			for (round = 0; round < 2 && met; round++)
			{
				gint j;

				met = FALSE;
				for (j = 0; j < (gint) self->n_parts; j++)
				{
					gfloat m[3];

					if (stop_at (self, &self->parts[j], job->dt, q->a, w, m))
					{
						met = TRUE;
						touch (job, worker, (guint) j, q, w, m, v);
					}
				}
			}
		}
		for (; s < (gint) self->n_parts; s++)
		{
			gfloat m[3];
			gfloat d = part_distance (&self->parts[s], w, m);

			/* and what lies on it: a speed into it that stayed would grow from
			 * step to step */
			if (d < 0.12f * self->dx)
			{
				for (k = 0; k < 3; k++)
					w[k] += m[k] * MAX (0.1f * self->dx - d, 0.0f);
				touch (job, worker, (guint) s, q, w, m, v);
			}
		}
		for (k = 0; k < 3; k++)
		{
			w[k] = CLAMP (w[k], self->origin[k] + 0.01f * self->dx, self->origin[k] + ((gfloat) self->n[k] - 0.01f) * self->dx);
			q->a[k] = w[k];
			q->b[k] = v[k];
		}
		{
			gint c[3];

			for (k = 0; k < 3; k++)
				c[k] = CLAMP ((gint) floorf ((w[k] - self->origin[k]) * inv), 0, self->n[k] - 1);
			q->b[3] = MIN (self->cell[at (self, c[0], c[1], c[2]) * 4 + 3], 4.0f);
		}
		fastest = MAX (fastest, sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
	}
	job->fastest[worker] = fastest;
}

/* Particles by the layer of cells they are in. */
static void
sort_layers (LrgLiquidParticles *self)
{
	const gfloat inv = 1.0f / self->dx;
	guint        i;
	guint        k;

	memset (self->layer, 0, sizeof (guint32) * (gsize) (self->n[2] + 2));
	for (i = 0; i < self->slots; i++)
	{
		if (self->p[i].a[3] >= 0.0f)
			self->layer[CLAMP ((gint) ((self->p[i].a[2] - self->origin[2]) * inv), 0, self->n[2] - 1) + 2]++;
	}
	for (k = 2; k < (guint) self->n[2] + 2; k++)
		self->layer[k] += self->layer[k - 1];
	for (i = 0; i < self->slots; i++)
	{
		if (self->p[i].a[3] >= 0.0f)
			self->order[self->layer[CLAMP ((gint) ((self->p[i].a[2] - self->origin[2]) * inv), 0, self->n[2] - 1) + 1]++] = i;
	}
}

/* The longest step that surface tension stands.  The bell takes the edge off
 * the shortest ripples: none swings faster than omega2 = 0.55 sigma / (rho dx3),
 * where the curvature of the grid itself has 31 (Brackbill and others 1992), and
 * thick liquid slows them. */
static gfloat
most_dt (const LrgLiquidParticles *self,
         gfloat                    swing)
{
	gdouble most = G_MAXFLOAT;
	guint   i;

	for (i = 0; i < self->n_liquids && self->dx < 0.02f; i++)
	{
		const LrgLiquid *l = self->liquids[i];
		const gdouble    w2 = 0.55 * l->surface_tension / (l->density * pow (self->dx, 3.0));
		const gdouble    rub = G_PI * G_PI * l->viscosity / (l->density * self->dx * self->dx);
		const gdouble    c = swing * swing;

		/* w2 dt2 = c (1 + rub dt) */
		if (w2 > 0.0)
			most = MIN (most, (c * rub + sqrt (c * c * rub * rub + 4.0 * w2 * c)) / (2.0 * w2));
	}
	return (gfloat) most;
}

/* Whether a liquid is so thick by its step and cell that its friction has to be
 * solved, and that it sticks.  One that yields is as thick as it is where it
 * hardly flows, at 0.1/s. */
static inline gboolean
is_thick_liquid (const LrgLiquidParticles *self,
                 const LrgLiquid          *liquid,
                 gdouble                   viscosity,
                 gfloat                    dt)
{
	const gdouble root = sqrt (viscosity) + sqrt (liquid->yield_stress / 0.1);

	return root * root * dt / (liquid->density * self->dx * self->dx) > 0.02;
}

static gboolean
is_thick (LrgLiquidParticles *self,
          gfloat              dt)
{
	const gboolean loaded = self->mix != NULL && _lrg_liquid_mix_is_loaded (self->mix);
	guint          i;

	for (i = 0; i < self->n_liquids; i++)
		if (is_thick_liquid (self, self->liquids[i], self->liquids[i]->viscosity, dt) ||
		    (loaded && is_thick_liquid (self, self->liquids[i], exp (_lrg_liquid_log_viscosity (self->liquids[i], self->coldest)), dt)))
			return TRUE;
	return FALSE;
}

static void
set_job (LrgLiquidParticles *self,
         Job                *job,
         gfloat              dt)
{
	guint i;

	gfloat heaviest = 0.0f;

	memset (job, 0, sizeof *job);
	job->self = self;
	job->dt = dt;
	job->again = self->last_dt > 0.0f ? MIN (dt / self->last_dt, 10.0f) : 1.0f;
	self->last_dt = dt;
	/* Liquid shut in between a thing and a wall that close on it has no
	 * pressure that fits, and the solution climbs a little every step.  Begun
	 * from there, the liquid would shoot out as soon as the pocket opens: so
	 * begin with no more than depth and speed can make. */
	job->most = dt / self->dx * (sqrtf (self->gravity[0] * self->gravity[0] + self->gravity[1] * self->gravity[1] +
	                                    self->gravity[2] * self->gravity[2]) * (gfloat) MAX (MAX (self->n[0], self->n[1]), self->n[2]) *
	                             self->dx + self->speed * self->speed);
	for (i = 0; i < 3; i++)
		job->push[i] = dt * self->gravity[i];
	for (i = 0; i < self->n_liquids; i++)
	{
		job->weight[i] = self->liquids[i]->density / self->liquids[0]->density;
		job->thick[i] = logf (MAX (self->liquids[i]->viscosity * dt / (self->liquids[0]->density * self->dx * self->dx), 1e-12f));
		heaviest = MAX (heaviest, job->weight[i]);
		job->yield[i] = self->liquids[i]->yield_stress * dt / (self->liquids[0]->density * self->dx * self->dx);
	}
	job->thick_from = logf (dt / (self->liquids[0]->density * self->dx * self->dx));
	job->slip = !is_thick (self, dt);
	if (self->mix != NULL)
	{
		job->loaded = _lrg_liquid_mix_is_loaded (self->mix);
		job->exact = _lrg_liquid_mix_get_n_phases (self->mix) > 1;
	}
	job->exact |= !job->slip;
	self->thick = !job->slip;
	/* thick liquid has friction enough of its own, but none against the ripples
	 * that particles make */
	job->eddies = job->slip ? EDDIES : 0.0f;
	/* Cells fill unevenly because liquid moves.  Thick liquid that creeps would
	 * be pushed about more by making room at once than by its weight. */
	job->hurry = job->slip ? 1.0f : CLAMP (4.0f * self->fastest * dt / self->dx, 0.005f, 1.0f);
	/* All of it within a sixtieth of a second.  But what is too full is seen
	 * through a blur, which does not see when every second cell is: made in many
	 * steps before anything has moved, that room heaps liquid up in these, and
	 * large cells lose a fifth of their volume.  So no quicker than a cell falls. */
	job->room = MIN (60.0f * dt, 1.0f);
	{
		const gfloat g = sqrtf (self->gravity[0] * self->gravity[0] + self->gravity[1] * self->gravity[1] + self->gravity[2] * self->gravity[2]);

		if (g > 0.0f)
			job->room = MIN (job->room, dt / (PARTED * sqrtf (self->dx / g)));
	}
	/* friction presses too, and what is kept from step to step is only what is
	 * missing, which ends climbing */
	job->weighs = 4.0f * heaviest * job->most;
	if (job->exact)
		job->most = 1e6f * (1.0f + job->most);
	/* mercury at 10 m/s among petrol must fit into 32 bits */
	job->grain = 64.0f / MAX (heaviest, 1.0f);
	/* and what is faster than that, or full of sand, with coarser numbers: 64
	 * particles at one node, each of 2^14 at most */
	for (i = 0; job->loaded && i < _lrg_liquid_mix_get_n_matters (self->mix); i++)
	{
		const LrgLiquidMatter *m = _lrg_liquid_mix_get_matter (self->mix, i);

		heaviest += m->density * m->packing / self->liquids[0]->density;
	}
	job->grain = MIN (job->grain, 2048.0f / (MAX (heaviest, 1.0f) * MAX (self->speed, 1.0f)));
	/* above two centimetres a cell does not see the curves that matter */
	if (self->dx < 0.02f)
	{
		/* with fewer steps than it takes, the pull is as weak as they stand:
		 * drops are as round, and swing more slowly */
		const gfloat most = most_dt (self, 1.5f * SWING);

		job->tension = dt / (self->liquids[0]->density * self->dx);
		job->eddies = MAX (job->eddies, RIPPLES * sqrtf (self->liquids[0]->surface_tension / (self->liquids[0]->density * self->dx * self->dx * self->dx)));
		if (dt > most)
			job->tension *= most / dt * (most / dt);
		/* and the pull of the surface presses, in a drop without weight nothing else */
		for (i = 0; i < self->n_liquids; i++)
			job->weighs = MAX (job->weighs, 4.0f * job->tension * self->liquids[i]->surface_tension * PULL / self->dx);
	}
}

static void
clear (guint    first,
       guint    last,
       guint    worker,
       gpointer data)
{
	LrgLiquidParticles *self = ((Job *) data)->self;
	gint                y;
	gint                z;

	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++)
		for (y = self->busy[1]; y < self->busy[4]; y++)
			memset (&self->sum[at (self, self->busy[0], y, z) * 9], 0, sizeof (gfloat) * 9 * (gsize) (self->busy[3] - self->busy[0]));
}

static void
copy_nodes (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	Job                *job = data;
	LrgLiquidParticles *self = job->self;
	gint                y;
	gint                z;

	for (z = (gint) first + self->busy[2]; z < (gint) last + self->busy[2]; z++)
		for (y = self->busy[1]; y < self->busy[4]; y++)
			memcpy (&job->to[at (self, self->busy[0], y, z) * 4], &job->from[at (self, self->busy[0], y, z) * 4],
			        sizeof (gfloat) * 4 * (gsize) (self->busy[3] - self->busy[0]));
}

/* The box of nodes around the liquid, with room for what spreads from it,
 * and that of the last step, whose numbers must go. */
static void
find_busy (LrgLiquidParticles *self)
{
	const gfloat inv = 1.0f / self->dx;
	gfloat       lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat       hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint        i;
	guint        k;

	for (i = 0; i < self->slots; i++)
	{
		if (self->p[i].a[3] < 0.0f)
			continue;
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], self->p[i].a[k]);
			hi[k] = MAX (hi[k], self->p[i].a[k]);
		}
	}
	for (k = 0; k < 3; k++)
	{
		gint a = CLAMP ((gint) ((lo[k] - self->origin[k]) * inv) - 5, 0, self->n[k]);
		gint b = CLAMP ((gint) ((hi[k] - self->origin[k]) * inv) + 7, 1, self->n[k] + 1);

		self->busy[k] = self->last_busy[3 + k] > 0 ? MIN (a, self->last_busy[k]) : a;
		self->busy[3 + k] = MAX (b, self->last_busy[3 + k]);
		self->last_busy[k] = a;
		self->last_busy[3 + k] = b;
	}
}

/* Friction, and the pressure that keeps the volume after it, into @spare. */
static void
rub_cpu (LrgLiquidParticles *self,
         Job                *job,
         guint               layers,
         guint               grain)
{
	guint k;

	_lrg_liquid_viscous_set_quality (self->viscous, self->tolerance, 2000);
	job->from = self->spare;
	job->to = self->u;
	job->rest = TRUE;
	/* The pressure of a step ago is nearly right, and what friction and
	 * volume still ask of it is made up for a little each step.  Where there
	 * is none, begin with that of liquid without friction, or the weight of a
	 * deep pool would take seconds to be carried.  And where the surface pulls:
	 * the last pressure lags behind a drop that flies, which would push it back,
	 * and once friction has spread that over the drop no volume tells of it. */
	for (k = self->unpressed || job->tension > 0.0f ? 0 : 1; k < 2; k++)
	{
		job->early = k == 0 || job->slip;
		if (k == 1 && !job->slip)
		{
			/* the faces outside, which friction ties to the liquid, go with
			 * it: at rest they would hold back whatever flies */
			_lrg_worker_team_run (self->team, layers, grain, spread, job);
			job->from = self->u;
			job->to = self->spare;
			_lrg_worker_team_run (self->team, layers, grain, spread, job);
			job->from = self->spare;
			job->to = self->u;
			_lrg_liquid_viscous_solve (self->viscous, self->team, self->spare, job->push, self->speed);
		}
		_lrg_worker_team_run (self->team, layers, grain, copy_nodes, job);
		_lrg_worker_team_run (self->team, layers, grain, source, job);
		_lrg_liquid_viscous_press (self->viscous, self->team, self->busy, self->u, self->cell, self->blend, 0.0f);
		_lrg_worker_team_run (self->team, layers, grain, project, job);
		_lrg_worker_team_run (self->team, layers, grain, join, job);
	}
	job->early = job->rest = FALSE;
	self->unpressed = FALSE;
}

static void
step_cpu (LrgLiquidParticles *self,
          gfloat              dt)
{
	guint       layers;
	const guint grain = 4;
	Job         job;
	guint       i;

	set_job (self, &job, dt);
	sort_layers (self);
	if (self->mix != NULL)
	{
		const LiquidMixStep mix = { self->team, (gfloat *) self->p, self->order, self->layer, self->u, self->cell, self->solid, dt,
			                        self->gravity, self->slots };

		_lrg_liquid_mix_step (self->mix, &mix);
		job.drift = _lrg_liquid_mix_get_drift (self->mix);
		job.skin = _lrg_liquid_mix_get_tension (self->mix);
	}
	find_busy (self);
	layers = (guint) (self->busy[5] - self->busy[2]);
	_lrg_worker_team_run (self->team, layers, grain, clear, &job);
	for (job.first_layer = 0; job.first_layer < 2; job.first_layer++)
		_lrg_worker_team_run (self->team, (guint) (self->n[2] + 8) / 8, 1, scatter_layers, &job);
	_lrg_worker_team_run (self->team, layers, grain, faces, &job);
	_lrg_worker_team_run (self->team, layers, grain, types, &job);
	if (job.exact && self->viscous == NULL)
		self->viscous = _lrg_liquid_viscous_new (self->n);
	if (self->mix != NULL)
		_lrg_liquid_mix_pull (self->mix, self->team, self->busy, self->u, self->blend, dt);
	_lrg_worker_team_run (self->team, layers, grain, blur, &job);
	if (!job.slip)
		_lrg_liquid_viscous_prepare (self->viscous, self->team, self->busy, self->u, self->cell, self->blend, self->spare, job.weighs, self->speed);
	_lrg_worker_team_run (self->team, layers, grain, settle, &job);
	for (job.along = 0; job.along < 3 && job.tension > 0.0f; job.along++)
		_lrg_worker_team_run (self->team, layers, grain, cohere, &job);
	if (self->clings && job.slip)
		_lrg_worker_team_run (self->team, layers, grain, rub_edges, &job);
	_lrg_worker_team_run (self->team, layers, grain, source, &job);
	for (i = 0; i < self->iterations && !job.exact; i++)
		for (job.color = 0; job.color < 2; job.color++)
			_lrg_worker_team_run (self->team, layers, grain, pressure, &job);
	/* exactly: the last pressure, then friction, then the rest */
	_lrg_worker_team_run (self->team, layers, grain, project, &job);
	if (job.exact)
		rub_cpu (self, &job, layers, grain);
	for (i = 0; i < 3; i++)
	{
		job.from = i & 1 ? self->u : self->spare;
		job.to = i & 1 ? self->spare : self->u;
		_lrg_worker_team_run (self->team, layers, grain, spread, &job);
	}
	if (self->clings)
	{
		self->turn ^= 1;
		job.color = self->turn;
		job.second = FALSE;
		_lrg_worker_team_run (self->team, layers, grain, hold, &job);
		job.second = TRUE;
		_lrg_worker_team_run (self->team, layers, grain, hold, &job);
	}
	/* the way there also makes room where it is too tight, which the velocity
	 * does not keep, or still water would never be still */
	job.second = TRUE;
	_lrg_worker_team_run (self->team, layers, grain, source, &job);
	for (i = 0; i < (self->iterations + 1) / 2 && !job.exact; i++)
		for (job.color = 0; job.color < 2; job.color++)
			_lrg_worker_team_run (self->team, layers, grain, pressure, &job);
	if (job.exact)
		_lrg_liquid_viscous_press (self->viscous, self->team, self->busy, self->u, self->cell, self->blend, 0.05f);
	_lrg_worker_team_run (self->team, layers, grain, project, &job);
	_lrg_worker_team_run (self->team, self->slots, 2048, gather, &job);
	self->fastest = 0.0f;
	for (i = 0; i < G_N_ELEMENTS (job.fastest); i++)
		self->fastest = MAX (self->fastest, job.fastest[i]);
}

/* ==========================================================================
 * On the graphics card
 * ========================================================================== */

static void
report_free (gpointer data)
{
	g_object_unref (((Report *) data)->readback);
	g_free (data);
}

static void
drop_gpu (LrgLiquidParticles *self)
{
	guint i;

	for (i = 0; i < N_PROGRAMS; i++)
		g_clear_object (&self->programs[i]);
	for (i = 0; i < N_BUFFERS; i++)
		g_clear_object (&self->buffers[i]);
	g_clear_object (&self->news);
	g_clear_object (&self->held);
	g_queue_clear_full (&self->reports, report_free);
	g_queue_clear_full (&self->sights, g_object_unref);
	g_clear_pointer (&self->viscous, _lrg_liquid_viscous_free);
	g_clear_pointer (&self->mix, _lrg_liquid_mix_free);
	g_clear_pointer (&self->box, _lrg_liquid_box_free);
	g_clear_object (&self->look);
	g_clear_object (&self->seen);
	g_clear_object (&self->compute);
}

static gboolean
make_program (LrgLiquidParticles  *self,
              guint                program,
              const gchar         *name,
              const gchar         *source,
              const gchar * const *defines,
              GError             **error)
{
	self->programs[program] = _lrg_liquid_box_program (program >= PROGRAM_FACES && program <= PROGRAM_THICK && program != PROGRAM_PRESSURE ? self->box : NULL,
	                                                   self->compute, name, source, defines, error);
	if (self->programs[program] == NULL)
		return FALSE;
	lrg_gpu_program_set_ints (self->programs[program], "n", self->n, 3);
	lrg_gpu_program_set_floats (self->programs[program], "origin", self->origin, 3);
	lrg_gpu_program_set_float (self->programs[program], "dx", self->dx);
	return TRUE;
}

static gboolean
make_gpu (LrgLiquidParticles  *self,
          GError             **error)
{
	const struct { const gchar *name; const gchar *source; } sources[PROGRAM_GATHER_MIX] = {
		{ "liquid emit", emit_glsl }, { "liquid scatter", scatter_glsl }, { "liquid faces", faces_glsl },
		{ "liquid types", types_glsl }, { "liquid blur", blur_glsl },
		{ "liquid cohere", cohere_glsl }, { "liquid source", source_glsl },
		{ "liquid prepare", prepare_glsl }, { "liquid pressure", pressure_glsl }, { "liquid project", project_glsl }, { "liquid spread", spread_glsl },
		{ "liquid thick", thick_glsl }, { "liquid gather", gather_glsl }
	};
	const gsize  nodes = (gsize) self->nodes;
	const gsize  sizes[N_BUFFERS] = {
		sizeof (Particle) * self->max, sizeof (gint32) * 9 * nodes, sizeof (gfloat) * 4 * nodes, sizeof (gfloat) * 4 * nodes,
		(nodes + 3) / 4 * 4, sizeof (Part) * MAX_PARTS, sizeof (gfloat) * 4 * nodes, sizeof (gfloat) * 4 * nodes,
		GONE_HEAD + 32 * GONE_ROOM, sizeof (gfloat) * 4 * (gsize) (self->n[0] * self->n[2] + PLACES * PLACES * PLACES),
		sizeof (gfloat) * 4 * nodes, sizeof (gfloat) * 3 * nodes
	};
	guint        i;

	/* the particles alone use 8, but then a liquid that is added or gets thick
	 * could not mix or be thick, and it is too late for the processor */
	if (lrg_gpu_compute_get_max_buffers (self->compute) < 9)
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
		                     "liquid particles need 9 storage buffers");
		return FALSE;
	}
	self->box = _lrg_liquid_box_new (self->compute, self->n, self->origin, self->dx);
	for (i = 0; i < PROGRAM_GATHER_MIX; i++)
		if (!make_program (self, i, sources[i].name, sources[i].source, NULL, error))
			return FALSE;
	for (i = 0; i < N_BUFFERS; i++)
	{
		self->buffers[i] = lrg_gpu_buffer_new (self->compute, sizes[i], NULL, error);
		if (self->buffers[i] == NULL)
			return FALSE;
		lrg_gpu_buffer_clear (self->buffers[i]);
	}
	self->fresh = g_array_new (FALSE, FALSE, sizeof (Fresh));
	return TRUE;
}

static void
send_solid (LrgLiquidParticles *self)
{
	if (self->backend == LRG_AIR_BACKEND_GPU)
		lrg_gpu_buffer_write (self->buffers[BUFFER_SOLID], 0, self->solid, (gsize) (self->nodes + 3) / 4 * 4);
}

/* Particles made since the last step go to the card. */
static void
send_fresh (LrgLiquidParticles *self)
{
	const gsize size = self->fresh->len * sizeof (Fresh);

	if (self->fresh->len == 0)
		return;
	if (self->news == NULL || lrg_gpu_buffer_get_size (self->news) < size)
	{
		g_clear_object (&self->news);
		self->news = lrg_gpu_buffer_new (self->compute, MAX (size * 2, 65536), NULL, NULL);
		if (self->news == NULL)
			return;
	}
	lrg_gpu_buffer_write (self->news, 0, self->fresh->data, size);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PARTICLES], 0);
	lrg_gpu_buffer_bind (self->news, 1);
	lrg_gpu_program_set_int (self->programs[PROGRAM_EMIT], "count", (gint) self->fresh->len);
	_lrg_liquid_run_items (self->compute, self->programs[PROGRAM_EMIT], self->fresh->len);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_VERTEX);
	g_array_set_size (self->fresh, 0);
}

static void
run_grid (LrgLiquidParticles *self,
          guint               program)
{
	_lrg_liquid_box_run (self->box, self->compute, self->programs[program], self->n);
}

/* For the programs that know the things in the way. */
static void
set_parts (LrgLiquidParticles *self,
           LrgGpuProgram      *p)
{
	lrg_gpu_program_set_int (p, "parts", (gint) self->n_parts);
	lrg_gpu_program_set_ints (p, "reach0", self->reach, 3);
	lrg_gpu_program_set_ints (p, "reach1", &self->reach[3], 3);
	lrg_gpu_program_set_int (p, "watch", self->watched && self->n_parts > 0 ? 1 : 0);
}

static void
project_gpu (LrgLiquidParticles *self,
             gint                second)
{
	LrgGpuProgram *p = self->programs[PROGRAM_PROJECT];

	lrg_gpu_program_set_int (p, "second", second);
	set_parts (self, p);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GROUND], 0);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PRESSURE], 1);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GONE], 4);
	run_grid (self, PROGRAM_PROJECT);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_SOLID], 4);
}

static void
solve_gpu (LrgLiquidParticles *self,
           guint               iterations,
           gint                second,
           const Job          *job)
{
	LrgGpuProgram *p = self->programs[PROGRAM_PRESSURE];
	guint          i;
	gint           color;

	lrg_gpu_buffer_bind (self->buffers[BUFFER_FACTS], 0);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PRESSURE], 1);
	lrg_gpu_program_set_int (self->programs[PROGRAM_PREPARE], "second", second);
	lrg_gpu_program_set_float (self->programs[PROGRAM_PREPARE], "again", job->again);
	lrg_gpu_program_set_float (self->programs[PROGRAM_PREPARE], "most", job->most);
	run_grid (self, PROGRAM_PREPARE);
	lrg_gpu_program_set_int (p, "second", second);
	lrg_gpu_program_set_int (p, "single", self->n_liquids == 1 && !job->loaded ? 1 : 0);
	for (i = 0; i < iterations; i++)
		for (color = 0; color < 2; color++)
		{
			lrg_gpu_program_set_int (p, "color", color);
			lrg_gpu_compute_dispatch (self->compute, p, (guint) (self->n[0] + 16) / 16, (guint) (self->n[1] + 3) / 4,
			                          (guint) (self->n[2] + 3) / 4);
			lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
		}
	project_gpu (self, second);
}

/* rub_cpu() */
static void
rub_gpu (LrgLiquidParticles *self,
         const Job          *job,
         guint               rounds)
{
	guint k;
	guint i;

	_lrg_liquid_viscous_set_quality (self->viscous, self->tolerance, self->offline ? 2000 : 5 * rounds);
	for (k = self->unpressed || job->tension > 0.0f ? 0 : 1; k < 2; k++)
	{
		if (k == 1 && !job->slip)
		{
			for (i = 0; i < 2; i++)
			{
				lrg_gpu_buffer_bind (self->buffers[i == 0 ? BUFFER_U : BUFFER_SPARE], 2);
				lrg_gpu_buffer_bind (self->buffers[i == 0 ? BUFFER_SPARE : BUFFER_U], 7);
				run_grid (self, PROGRAM_SPREAD);
			}
			_lrg_liquid_viscous_solve_gpu (self->viscous, self->buffers[BUFFER_SPARE], job->push, self->speed);
		}
		for (i = 0; i < 8; i++)
			lrg_gpu_buffer_bind (self->buffers[i], i);
		lrg_gpu_program_set_int (self->programs[PROGRAM_THICK], "keep", 1);
		run_grid (self, PROGRAM_THICK);
		lrg_gpu_program_set_int (self->programs[PROGRAM_SOURCE], "second", 2);
		run_grid (self, PROGRAM_SOURCE);
		_lrg_liquid_viscous_press_gpu (self->viscous, self->buffers[BUFFER_U], self->buffers[BUFFER_CELL], self->buffers[BUFFER_BLEND],
		                               self->buffers[BUFFER_PRESSURE], 0.0f);
		for (i = 1; i < 8; i++)
			lrg_gpu_buffer_bind (self->buffers[i], i);
		project_gpu (self, 1);
		lrg_gpu_program_set_int (self->programs[PROGRAM_THICK], "keep", 0);
		lrg_gpu_program_set_int (self->programs[PROGRAM_THICK], "early", k == 0 || job->slip ? 1 : 0);
		lrg_gpu_buffer_bind (_lrg_liquid_viscous_get_hold_gpu (self->viscous), 0);
		run_grid (self, PROGRAM_THICK);
	}
	self->unpressed = FALSE;
}

static gboolean
make_viscous (LrgLiquidParticles *self)
{
	g_autoptr(GError) problem = NULL;

	if (self->viscous != NULL || self->told)
		return self->viscous != NULL;
	self->viscous = _lrg_liquid_viscous_new_gpu (self->compute, self->n, self->box, &problem);
	if (self->viscous == NULL)
	{
		g_warning ("LrgLiquidParticles: no thick liquid on the graphics card: %s", problem->message);
		self->told = TRUE;
	}
	return self->viscous != NULL;
}

static gboolean
make_parting (LrgLiquidParticles *self)
{
	static const gchar * const defines[] = { "DRIFT 1", NULL };

	return self->programs[PROGRAM_GATHER_MIX] != NULL ||
	       make_program (self, PROGRAM_GATHER_MIX, "liquid gather and part", gather_glsl, defines, NULL);
}

static gboolean
make_clinging (LrgLiquidParticles *self)
{
	g_autoptr(GError) problem = NULL;

	if (self->held != NULL)
		return TRUE;
	if (self->programs[PROGRAM_CLING] == NULL && !make_program (self, PROGRAM_CLING, "liquid cling", cling_glsl, NULL, &problem))
	{
		g_warning ("LrgLiquidParticles: nothing clings on the graphics card: %s", problem->message);
		return FALSE;
	}
	self->held = lrg_gpu_buffer_new (self->compute, sizeof (gfloat) * (gsize) self->nodes, NULL, NULL);
	if (self->held != NULL)
		lrg_gpu_buffer_clear (self->held);
	return self->held != NULL;
}

/* What the processor does in faces(), rub_edges() and hold(). */
static void
cling_gpu (LrgLiquidParticles *self,
           gint                what,
           gfloat              dt)
{
	LrgGpuProgram *p = self->programs[PROGRAM_CLING];
	const gfloat   numbers[4] = { self->wall_wets[0], self->wall_wets[1], STIFF * dt / self->dx, 1.0f - expf (-edge_drag (self, dt)) };

	set_parts (self, p);
	lrg_gpu_program_set_int (p, "what", what);
	lrg_gpu_program_set_floats (p, "numbers", numbers, 4);
	lrg_gpu_program_set_int (p, "turn", (gint) self->turn);
	lrg_gpu_buffer_bind (self->held, 1);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PARTS], 5);
	run_grid (self, PROGRAM_CLING);
}

/* The card's programs for what there is by now: to make them takes most of a
 * second, which is to go by while a level loads, not in the first step. */
static void
get_ready (LrgLiquidParticles *self)
{
	const guint phases = self->mix != NULL ? _lrg_liquid_mix_get_n_phases (self->mix) : 1;

	if (self->backend != LRG_AIR_BACKEND_GPU)
		return;
	if (phases > 1 || is_thick (self, 1.0f / 60.0f))
		make_viscous (self);
	if (phases > 1)
		make_parting (self);
	if (self->mix != NULL)
		_lrg_liquid_mix_get_ready (self->mix);
	if (self->clings)
		(void) make_clinging (self);
}

static void
step_gpu (LrgLiquidParticles *self,
          gfloat              dt)
{
	LrgGpuProgram *p;
	LrgGpuBuffer  *drift = NULL;
	gfloat         pulls[4] = { self->liquids[0]->surface_tension, 0.0f, 0.0f, 0.0f };
	guint          gather = PROGRAM_GATHER;
	Job            job;
	gboolean       yields = FALSE;     /* some liquid is as thick as it flows */
	gboolean       clings;
	guint          i;
	const guint    rounds = MAX (self->iterations >> self->strain, MIN (self->iterations, LEAST_ROUNDS));

	set_job (self, &job, dt);
	if (job.exact && !make_viscous (self))
	{
		job.slip = TRUE;
		job.exact = self->thick = FALSE;
		job.hurry = 1.0f;
	}
	/* water mostly fills its box, and is quick anyway */
	if (job.exact)
		_lrg_liquid_box_find (self->box, self->buffers[BUFFER_PARTICLES], self->slots);
	else
		_lrg_liquid_box_open (self->box);
	if (self->mix != NULL)
	{
		_lrg_liquid_mix_step_gpu (self->mix, self->buffers[BUFFER_PARTICLES], self->buffers[BUFFER_U], self->buffers[BUFFER_CELL],
		                          self->buffers[BUFFER_SOLID], self->slots, dt, self->gravity);
		drift = _lrg_liquid_mix_get_drift_buffer (self->mix);
		job.loaded = job.loaded && _lrg_liquid_mix_get_load_buffer (self->mix) != NULL;
		_lrg_liquid_mix_get_tensions (self->mix, pulls);
		if (drift != NULL && !make_parting (self))
			drift = NULL;
		if (drift != NULL)
			gather = PROGRAM_GATHER_MIX;
	}
	if (self->n_parts > 0)
		lrg_gpu_buffer_write (self->buffers[BUFFER_PARTS], 0, self->parts, sizeof (Part) * self->n_parts);
	for (i = 0; i < 8; i++)
		lrg_gpu_buffer_bind (self->buffers[i], i);

	p = self->programs[PROGRAM_SCATTER];
	lrg_gpu_program_set_int (p, "slots", (gint) self->slots);
	lrg_gpu_program_set_floats (p, "weight", job.weight, 4);
	lrg_gpu_program_set_floats (p, "thick", job.thick, 4);
	lrg_gpu_program_set_floats (p, "yields", job.yield, 4);
	lrg_gpu_program_set_float (p, "kept", expf (-job.eddies * dt));
	for (i = 0; i < self->n_liquids; i++)
		yields |= job.yield[i] > 0.0f && !job.slip;
	lrg_gpu_program_set_float (p, "grain", job.grain);
	lrg_gpu_program_set_int (p, "loaded", job.loaded ? 1 : 0);
	lrg_gpu_program_set_float (p, "thick_from", job.thick_from);
	lrg_gpu_program_set_int (p, "single", self->n_liquids == 1 && !job.loaded && !yields ? 1 : 0);
	_lrg_liquid_run_items (self->compute, p, self->slots);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);

	p = self->programs[PROGRAM_FACES];
	lrg_gpu_program_set_float (p, "dt", dt);
	lrg_gpu_program_set_floats (p, "gravity", self->gravity, 3);
	lrg_gpu_program_set_int (p, "single", self->n_liquids == 1 && !job.loaded && !yields ? 1 : 0);
	lrg_gpu_program_set_float (p, "thick", job.slip ? 0.0f : expf (job.thick[0]));
	lrg_gpu_program_set_float (p, "grain", job.grain);
	lrg_gpu_program_set_int (p, "slip", job.slip ? 1 : 0);
	lrg_gpu_program_set_int (p, "mouths", (gint) self->n_mouths);
	for (i = 0; i < self->n_mouths; i++)
	{
		static const gchar * const names[MAX_MOUTHS] = { "mouth[0].a", "mouth[1].a", "mouth[2].a", "mouth[3].a", "mouth[4].a", "mouth[5].a", "mouth[6].a", "mouth[7].a" };
		static const gchar * const speeds[MAX_MOUTHS] = { "mouth[0].b", "mouth[1].b", "mouth[2].b", "mouth[3].b", "mouth[4].b", "mouth[5].b", "mouth[6].b", "mouth[7].b" };

		lrg_gpu_program_set_floats (p, names[i], self->mouths[i], 4);
		lrg_gpu_program_set_floats (p, speeds[i], &self->mouths[i][4], 4);
	}
	set_parts (self, p);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GROUND], 0);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GONE], 7);
	run_grid (self, PROGRAM_FACES);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_SPARE], 7);
	run_grid (self, PROGRAM_TYPES);
	if (self->mix != NULL)
		_lrg_liquid_mix_pull_gpu (self->mix, self->buffers[BUFFER_U], self->buffers[BUFFER_BLEND], dt);
	for (i = 1; i < 8 && self->mix != NULL; i++)
		lrg_gpu_buffer_bind (self->buffers[i], i);
	run_grid (self, PROGRAM_BLUR);
	if (!job.slip)
		_lrg_liquid_viscous_prepare_gpu (self->viscous, self->buffers[BUFFER_U], self->buffers[BUFFER_CELL], self->buffers[BUFFER_BLEND],
		                                 self->buffers[BUFFER_SPARE], self->buffers[BUFFER_PRESSURE], job.weighs, self->speed);
	for (i = 1; i < 8 && !job.slip; i++)
		lrg_gpu_buffer_bind (self->buffers[i], i);
	lrg_gpu_program_set_int (self->programs[PROGRAM_TYPES], "late", 1);
	lrg_gpu_program_set_float (self->programs[PROGRAM_TYPES], "raw", job.tension > 0.0f ? 0.0f : 0.9f);
	run_grid (self, PROGRAM_TYPES);
	lrg_gpu_program_set_int (self->programs[PROGRAM_TYPES], "late", 0);
	clings = self->clings && job.tension > 0.0f && make_clinging (self);
	if (clings)
		cling_gpu (self, 0, dt);
	p = self->programs[PROGRAM_COHERE];
	lrg_gpu_program_set_int (p, "clings", clings ? 1 : 0);
	lrg_gpu_program_set_int (self->programs[PROGRAM_PROJECT], "clings", clings ? 1 : 0);
	lrg_gpu_program_set_float (p, "tension", job.tension * PULL / self->dx);
	lrg_gpu_program_set_floats (p, "pulls", pulls, 4);
	lrg_gpu_program_set_int (p, "phases", drift != NULL ? 2 : 1);
	if (drift != NULL)
		lrg_gpu_buffer_bind (_lrg_liquid_mix_get_part_buffer (self->mix), 5);
	lrg_gpu_program_set_float (p, "wet", WET);
	for (job.along = 0; job.along < 3 && job.tension > 0.0f; job.along++)
	{
		lrg_gpu_program_set_int (p, "along", (gint) job.along);
		run_grid (self, PROGRAM_COHERE);
	}
	if (clings && job.slip)
		cling_gpu (self, 1, dt);
	if (clings)
		lrg_gpu_buffer_bind (self->buffers[1], 1);
	lrg_gpu_program_set_int (self->programs[PROGRAM_PREPARE], "pull", job.tension > 0.0f ? 1 : 0);
	lrg_gpu_program_set_int (self->programs[PROGRAM_PROJECT], "pull", job.tension > 0.0f ? 1 : 0);
	p = self->programs[PROGRAM_SOURCE];
	lrg_gpu_program_set_float (p, "dt", dt);
	lrg_gpu_program_set_int (p, "second", 0);
	run_grid (self, PROGRAM_SOURCE);
	lrg_gpu_program_set_float (p, "hurry", job.hurry * job.room);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PARTS], 5);
	solve_gpu (self, job.exact ? 0 : rounds, 0, &job);
	if (job.exact)
		rub_gpu (self, &job, rounds);
	for (i = 0; i < 3; i++)
	{
		lrg_gpu_buffer_bind (self->buffers[i & 1 ? BUFFER_SPARE : BUFFER_U], 2);
		lrg_gpu_buffer_bind (self->buffers[i & 1 ? BUFFER_U : BUFFER_SPARE], 7);
		run_grid (self, PROGRAM_SPREAD);
	}
	lrg_gpu_buffer_bind (self->buffers[BUFFER_U], 2);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_SPARE], 7);
	if (clings)
	{
		self->turn ^= 1;
		cling_gpu (self, 2, dt);
		lrg_gpu_buffer_bind (self->buffers[1], 1);
	}
	lrg_gpu_program_set_int (self->programs[PROGRAM_SOURCE], "second", 1);
	run_grid (self, PROGRAM_SOURCE);
	if (!job.exact)
		solve_gpu (self, (rounds + 1) / 2, 1, &job);
	else
	{
		_lrg_liquid_viscous_press_gpu (self->viscous, self->buffers[BUFFER_U], self->buffers[BUFFER_CELL], self->buffers[BUFFER_BLEND],
		                               self->buffers[BUFFER_PRESSURE], 0.05f);
		for (i = 1; i < 8; i++)
			lrg_gpu_buffer_bind (self->buffers[i], i);
		project_gpu (self, 1);
	}
	lrg_gpu_buffer_bind (self->buffers[BUFFER_PARTICLES], 0);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_SPARE], 6);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GROUND], 1);
	lrg_gpu_buffer_bind (self->buffers[BUFFER_GONE], 7);
	if (drift != NULL)
		lrg_gpu_buffer_bind (drift, 8);
	p = self->programs[gather];
	lrg_gpu_program_set_float (p, "dt", dt);
	lrg_gpu_program_set_float (p, "keep", expf (-job.eddies * dt));
	lrg_gpu_program_set_float (p, "crowd", MIN (8.0f * dt, 0.06f) * job.hurry);
	lrg_gpu_program_set_int (p, "slots", (gint) self->slots);
	set_parts (self, p);
	lrg_gpu_program_set_floats (p, "weight", job.weight, 4);
	lrg_gpu_program_set_int (p, "columns", self->flow != NULL ? 1 : 0);
	lrg_gpu_program_set_int (p, "open", (gint) self->open);
	lrg_gpu_program_set_int (p, "windy", self->wind != NULL ? 1 : 0);
	for (i = 0; i < self->n_liquids && self->wind != NULL; i++)
	{
		static const gchar *const names[] = { "drops[0]", "drops[1]", "drops[2]", "drops[3]" };
		const LrgLiquid          *l = self->liquids[i];
		const gfloat              v[4] = { l->density, l->surface_tension, 2.2f * sqrtf (l->surface_tension / (l->density * 9.81f)) + 1e-5f, 0.0f };

		lrg_gpu_program_set_floats (p, names[i], v, 4);
	}
	lrg_gpu_program_set_int (p, "room", GONE_ROOM);
	_lrg_liquid_run_items (self->compute, p, self->slots);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_VERTEX | LRG_GPU_BARRIER_TRANSFER);
}

/* ==========================================================================
 * As a field: surface and flow over every column of cells
 * ========================================================================== */

/* The thickest run of liquid in each column that stands on something: what flies
 * by lifts nothing. */
static void
look_cpu (LrgLiquidParticles *self)
{
	const gint step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	gint       x;
	gint       y;
	gint       z;

	for (z = 0; z < self->n[2]; z++)
		for (x = 0; x < self->n[0]; x++)
		{
			Column  *out = &self->columns[x + self->n[0] * z];
			Column   run;
			gint     start = -1;
			gint     top = -1;
			gboolean part = FALSE;
			gint     under = 0;          /* 0 the floor, 1 liquid, 2 a thing */
			gint     gap = 0;            /* cells of air above that */
			gboolean stands = FALSE;

			memset (out, 0, sizeof *out);
			memset (&run, 0, sizeof run);
			for (y = 0; y <= self->n[1]; y++)
			{
				const gint i = at (self, x, y, z);
				const gint type = y == self->n[1] ? 1 : (gint) self->cell[i * 4 + 2];
				gint       k;

				if (type == 2)
				{
					if (start < 0)
					{
						start = y;
						memset (&run, 0, sizeof run);
						stands = gap <= 2;
					}
					top = y;
					run.state = 1.0f;
					run.cells += 1.0f;
					run.weight += self->blend[i * 4 + 1];
					for (k = 0; k < 3; k++)
						run.velocity[k] += 0.5f * (self->u[i * 4 + k] + self->u[(i + step[k]) * 4 + k]);
					continue;
				}
				if (type == 0 && (self->solid[i] & 1) == 0)
				{
					/* a thing: the liquid may go on above it */
					part = TRUE;
					if (start < 0)
					{
						under = 2;
						gap = 0;
					}
					else
						run.state = 2.0f;
					continue;
				}
				if (start >= 0 && under == 2)
				{
					/* on a thing it is what lies there, if it does not fall
					 * on it */
					run.state = 2.0f;
					if (fabsf (run.velocity[1] / run.cells) > 1.0f)
						stands = FALSE;
				}
				if (start >= 0 && stands && run.cells > out->cells)
				{
					const gint low = MAX (start, top - 2);
					gfloat     sum = 0.0f;

					for (k = low; k <= MIN (top + 2, self->n[1] - 1); k++)
						sum += self->blend[at (self, x, k, z) * 4 + 2];
					*out = run;
					for (k = 0; k < 3; k++)
						out->velocity[k] /= run.cells;
					out->weight /= run.cells;
					out->floor = self->origin[1] + (gfloat) start * self->dx;
					out->surface = self->origin[1] + ((gfloat) low + sum) * self->dx;
				}
				if (start >= 0)
				{
					under = 1;
					gap = 0;
				}
				start = -1;
				if (type == 0)
					under = gap = 0;
				else
					gap++;
			}
			if (part && out->cells == 0.0f)
				out->state = 2.0f;
		}
}

/* One round over the columns: those a thing is in take after wet neighbours
 * (@fill), or the flow of all of them evens out.  FALSE when nothing was
 * done. */
static gboolean
even_out (LrgLiquidParticles *self,
          gboolean            fill)
{
	const gint nx = self->n[0];
	const gint nz = self->n[2];
	gboolean   any = FALSE;
	gint       x;
	gint       z;

	memcpy (self->work, self->columns, sizeof (Column) * (gsize) (nx * nz));
	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			Column *c = &self->columns[x + nx * z];
			Column  sum;
			gfloat  w = 0.0f;
			gint    i;
			gint    j;
			guint   k;

			if (fill ? c->state < 2.0f : c->state != 1.0f)
				continue;
			memset (&sum, 0, sizeof sum);
			for (j = MAX (z - 1, 0); j <= MIN (z + 1, nz - 1); j++)
				for (i = MAX (x - 1, 0); i <= MIN (x + 1, nx - 1); i++)
				{
					const Column *o = &self->work[i + nx * j];

					if (o->state != 1.0f)
						continue;
					sum.surface += o->surface;
					sum.floor += o->floor;
					sum.weight += o->weight;
					for (k = 0; k < 3; k++)
						sum.velocity[k] += o->velocity[k];
					w += 1.0f;
				}
			if (w <= 0.0f)
				continue;
			any = TRUE;
			for (k = 0; k < 3; k++)
				c->velocity[k] = sum.velocity[k] / w;
			if (!fill)
				continue;
			if (c->state == 3.0f)
			{
				c->state = 1.0f;
				continue;
			}
			c->surface = sum.surface / w;
			c->floor = c->cells > 0.0f ? MIN (c->floor, sum.floor / w) : sum.floor / w;
			c->weight = sum.weight / w;
			c->state = 1.0f;
		}
	return any;
}

/* Over and under things the liquid is as it is around them, and the flow that
 * carries a thing is that of its neighbourhood, not of the cells it pushes. */
static void
settle_columns (LrgLiquidParticles *self)
{
	const gint nx = self->n[0];
	const gint nz = self->n[2];
	gint       x;
	gint       z;
	gint       i;

	/* beside it the level is right, but the flow is the thing's own */
	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			Column *c = &self->columns[x + nx * z];

			if (c->state == 1.0f && ((x > 0 && c[-1].state == 2.0f) || (x + 1 < nx && c[1].state == 2.0f) ||
			                         (z > 0 && c[-nx].state == 2.0f) || (z + 1 < nz && c[nx].state == 2.0f)))
				c->state = 3.0f;
		}
	while (even_out (self, TRUE))
		;
	/* a puddle no wider than what is in it, and what is in a bucket */
	for (i = 0; i < nx * nz; i++)
		if (self->columns[i].state == 3.0f || (self->columns[i].state == 2.0f && self->columns[i].cells > 0.0f))
			self->columns[i].state = 1.0f;
	for (i = 0; i < 4; i++)
		even_out (self, FALSE);
}

/* The shader that says where the surface is, which bodies ask for. */
static gboolean
make_look (LrgLiquidParticles *self)
{
	if (self->look != NULL)
		return TRUE;
	self->look = lrg_gpu_program_new (self->compute, "liquid look", look_glsl, NULL, NULL);
	self->seen = lrg_gpu_buffer_new (self->compute, sizeof (Column) * (gsize) (self->n[0] * self->n[2]), NULL, NULL);
	if (self->look == NULL || self->seen == NULL)
	{
		g_warning ("LrgLiquidParticles: the surface cannot be read from the graphics card");
		return FALSE;
	}
	lrg_gpu_program_set_ints (self->look, "n", self->n, 3);
	lrg_gpu_program_set_floats (self->look, "origin", self->origin, 3);
	lrg_gpu_program_set_float (self->look, "dx", self->dx);
	return TRUE;
}

/* After the steps of an advance. */
static void
look (LrgLiquidParticles *self)
{
	const gsize size = sizeof (Column) * (gsize) (self->n[0] * self->n[2]);

	if (!self->asked)
		return;
	if (self->columns == NULL)
	{
		self->columns = g_malloc0 (size);
		self->work = g_malloc0 (size);
	}
	if (self->backend == LRG_AIR_BACKEND_CPU)
	{
		if (self->count > 0)
		{
			look_cpu (self);
			settle_columns (self);
		}
		else
			memset (self->columns, 0, size);
		return;
	}
	if (!make_look (self))
	{
		self->asked = FALSE;
		return;
	}
	{
		LrgGpuReadback *sight;

		lrg_gpu_buffer_bind (self->seen, 1);
		lrg_gpu_buffer_bind (self->buffers[BUFFER_U], 2);
		lrg_gpu_buffer_bind (self->buffers[BUFFER_CELL], 3);
		lrg_gpu_buffer_bind (self->buffers[BUFFER_SOLID], 4);
		lrg_gpu_buffer_bind (self->buffers[BUFFER_BLEND], 6);
		lrg_gpu_compute_dispatch (self->compute, self->look, (guint) (self->n[0] + 7) / 8, (guint) (self->n[2] + 7) / 8, 1);
		lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_TRANSFER);
		sight = lrg_gpu_buffer_read_later (self->seen, 0, size);
		if (sight != NULL)
			g_queue_push_tail (&self->sights, sight);
	}
}

/* Films wait for the card in each step, games never do. */
void
_lrg_liquid_particles_set_offline (LrgLiquidParticles *self,
                                   gboolean            offline)
{
	self->offline = offline;
	self->paced = !offline;
	if (offline)
		self->strain = 0;
}

void
_lrg_liquid_particles_prepare (LrgLiquidParticles *self)
{
	if (self->backend == LRG_AIR_BACKEND_GPU)
		(void) make_look (self);
}

/* Live, once the card was heard: TRUE when it has so much to do yet that this
 * frame gives it nothing more.  Before it comes to that fewer rounds and steps
 * are taken. */
static gboolean
is_behind (LrgLiquidParticles *self)
{
	const guint waits = MAX (g_queue_get_length (&self->reports), g_queue_get_length (&self->sights));

	if (!self->live || self->backend != LRG_AIR_BACKEND_GPU)
		return FALSE;
	self->strained++;
	if (waits >= MOST_BEHIND || self->takes > MOST_TAKEN)
	{
		self->easy = 0;
		if (self->strain < MOST_STRAIN && self->strained > 6)
		{
			self->strain++;
			self->strained = 0;
			self->takes *= 0.5;
		}
	}
	/* half as much again takes twice as long */
	else if (waits <= 1 && self->takes < 0.4 * MOST_TAKEN && ++self->easy > 240 && self->strain > 0)
	{
		self->strain--;
		self->easy = 0;
	}
	return waits > MOST_BEHIND;
}

/* The newest picture of the surface that has come from the card. */
static void
hear_sights (LrgLiquidParticles *self)
{
	LrgGpuReadback *sight;
	gboolean        any = FALSE;

	while ((sight = g_queue_peek_head (&self->sights)) != NULL && (self->offline || (!self->live && g_queue_get_length (&self->sights) > MOST_BEHIND) || lrg_gpu_readback_is_ready (sight)))
	{
		GBytes *bytes = lrg_gpu_readback_get_bytes (sight);

		if (bytes != NULL)
		{
			memcpy (self->columns, g_bytes_get_data (bytes, NULL), sizeof (Column) * (gsize) (self->n[0] * self->n[2]));
			any = TRUE;
		}
		g_object_unref (g_queue_pop_head (&self->sights));
	}
	if (any)
		settle_columns (self);
}

static gboolean
lrg_liquid_particles_sample (LrgLiquidField  *field,
                             const gfloat    *point,
                             LrgLiquidSample *out)
{
	LrgLiquidParticles *self = LRG_LIQUID_PARTICLES (field);
	const gfloat        fx = (point[0] - self->origin[0]) / self->dx;
	const gfloat        fz = (point[2] - self->origin[2]) / self->dx;
	gfloat              all = 0.0f;
	gfloat              nearest = G_MAXFLOAT;
	gint                x;
	gint                z;
	guint               i;
	guint               k;

	if (!self->asked)
	{
		self->asked = TRUE;
		if (self->backend == LRG_AIR_BACKEND_CPU && self->last_dt > 0.0f)
			look (self);
	}
	if (self->columns == NULL || !(fx >= 0.0f && fz >= 0.0f && fx < (gfloat) self->n[0] && fz < (gfloat) self->n[2]))
		return FALSE;
	x = (gint) floorf (fx - 0.5f);
	z = (gint) floorf (fz - 0.5f);
	memset (out, 0, sizeof *out);
	for (i = 0; i < 4; i++)
	{
		const gint    a = CLAMP (x + (gint) (i & 1), 0, self->n[0] - 1);
		const gint    b = CLAMP (z + (gint) (i >> 1), 0, self->n[2] - 1);
		const gfloat  u = fx - 0.5f - (gfloat) x;
		const gfloat  v = fz - 0.5f - (gfloat) z;
		const gfloat  w = (i & 1 ? u : 1.0f - u) * (i >> 1 ? v : 1.0f - v);
		const Column *c = &self->columns[a + self->n[0] * b];

		if (c->state != 1.0f || w <= 0.0f)
			continue;
		all += w;
		out->surface += w * c->surface;
		out->floor += w * c->floor;
		out->density += w * c->weight;
		for (k = 0; k < 3; k++)
			out->velocity[k] += w * c->velocity[k];
	}
	if (all < 0.25f)
		return FALSE;
	out->surface /= all;
	out->floor /= all;
	out->density *= self->liquids[0]->density / all;
	for (k = 0; k < 3; k++)
		out->velocity[k] /= all;
	/* what lies on a thing is not around it */
	if (!(point[1] >= out->floor - 1.5f * self->dx))
		return FALSE;
	for (i = 0; i < self->n_liquids; i++)
	{
		const gfloat d = fabsf (self->liquids[i]->density - out->density);

		if (d < nearest)
		{
			nearest = d;
			out->viscosity = self->liquids[i]->viscosity;
		}
	}
	return TRUE;
}

static void
lrg_liquid_particles_field_init (LrgLiquidFieldInterface *iface)
{
	/* nothing to push: colliders do that, through every cell they are in */
	iface->sample = lrg_liquid_particles_sample;
}

/* ==========================================================================
 * Particles that come and go
 * ========================================================================== */

/* How warm what is added is: as somebody said, or as its numbers are for. */
static gfloat
warmth_of_new (const LrgLiquidParticles *self,
               guint                     liquid)
{
	return self->warm ? self->temperature : self->liquids[liquid]->temperature;
}

static gboolean
add_particle (LrgLiquidParticles *self,
              guint               liquid,
              const gfloat       *x,
              const gfloat       *v,
              gfloat              temperature,
              const gfloat       *matter)
{
	gfloat w[3] = { 0.0f, 0.0f, 0.0f };
	guint  slot;
	guint  k;

	/* one that is nowhere would take all it meets along */
	if (!liquid_is_finite3 (x) || (v != NULL && !liquid_is_finite3 (v)))
		return FALSE;
	for (k = 0; v != NULL && k < 3; k++)
		w[k] = CLAMP (v[k], -TOP_SPEED, TOP_SPEED);
	if (self->empty->len > 0)
	{
		slot = g_array_index (self->empty, guint32, self->empty->len - 1);
		g_array_set_size (self->empty, self->empty->len - 1);
	}
	else if (self->slots < self->max)
		slot = self->slots++;
	else
		return FALSE;
	self->count++;
	if (self->mix != NULL)
		_lrg_liquid_mix_put_fresh (self->mix, slot, liquid, temperature, matter);
	if (v != NULL)
	{
		self->thrown = MAX (self->thrown, sqrtf (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
		self->thrown_for = KEEP_SPEED;
	}
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		Fresh f;

		memset (&f, 0, sizeof f);
		f.slot[0] = (gint32) slot;
		for (k = 0; k < 3; k++)
		{
			f.a[k] = x[k];
			f.b[k] = w[k];
		}
		f.a[3] = (gfloat) liquid;
		g_array_append_val (self->fresh, f);
	}
	else
	{
		Particle *q = &self->p[slot];

		memset (q, 0, sizeof *q);
		for (k = 0; k < 3; k++)
		{
			q->a[k] = x[k];
			q->b[k] = w[k];
		}
		q->a[3] = (gfloat) liquid;
	}
	return TRUE;
}

static gboolean load_up (LrgLiquidParticles *self);
static gboolean mix_changed (LrgLiquidParticles *self);

static void
give_back (LrgLiquidParticles *self,
           guint               slot,
           const gfloat       *x,
           const gfloat       *v)
{
	guint32 s = slot;

	g_array_append_val (self->empty, s);
	self->count--;
	if (self->flow != NULL)
	{
		/* What came from the floors goes back to them, each particle its
		 * part: the card does not tell what the one that left had, but so
		 * the books of the flow are right. */
		const gdouble one = lrg_liquid_particles_get_particle_volume (self);
		const gdouble part = 1.0 / (self->count + 1.0);
		const gdouble warmth = self->flow_warmth > 0.0 ? self->flow_warmth * part / one : 0.0;
		gdouble       matter[LIQUID_MIX_MATTERS];
		guint         k;

		for (k = 0; k < LIQUID_MIX_MATTERS; k++)
		{
			matter[k] = self->flow_matter[k] * part / one;
			self->flow_matter[k] -= self->flow_matter[k] * part;
		}
		self->flow_warmth -= self->flow_warmth * part;
		_lrg_liquid_flow_add_loaded (self->flow, x, self->dx, (gfloat) one, v, warmth, matter);
	}
}

/* Whether a jet is thick enough in such a step to hang from its mouth: by its
 * own numbers, for of its first particles no step has told yet. */
static gboolean
hangs (LrgLiquidParticles *self,
       const Jet          *jet,
       gfloat              dt)
{
	const LrgLiquid *l = self->liquids[jet->liquid];
	const gboolean   loaded = self->mix != NULL && _lrg_liquid_mix_is_loaded (self->mix);
	const gdouble    thick = loaded ? exp (_lrg_liquid_log_viscosity (l, jet->temperature)) : l->viscosity;

	return !self->told && is_thick_liquid (self, l, thick, dt);
}

/* How many particles there still is room for.  A box that is closed and full
 * takes no more: it would be pressed into what is there. */
static guint
room_left (const LrgLiquidParticles *self)
{
	guint cells = (guint) self->hollow;
	gint  c[3];

	if (self->open != LRG_AIR_SIDE_NONE)
		return G_MAXUINT;
	/* things are only asked where it can matter */
	if (self->n_parts > 0 && self->count > cells * PER_CELL / 2)
	{
		for (c[2] = MAX (self->reach[2], 0); c[2] < MIN (self->reach[5] + 1, self->n[2]); c[2]++)
			for (c[1] = MAX (self->reach[1], 0); c[1] < MIN (self->reach[4] + 1, self->n[1]); c[1]++)
				for (c[0] = MAX (self->reach[0], 0); c[0] < MIN (self->reach[3] + 1, self->n[0]); c[0]++)
					if (!(self->solid[at (self, c[0], c[1], c[2])] & 1) && part_at (self, c[0], c[1], c[2]) >= 0)
						cells--;
	}
	return cells * PER_CELL > self->count ? cells * PER_CELL - self->count : 0;
}

/* A cylinder of new liquid as long as it moves in @dt. */
static void
run_jets (LrgLiquidParticles *self,
          gfloat              dt)
{
	gboolean asked = FALSE;
	guint    room = 0;
	guint    i;

	self->n_mouths = 0;
	for (i = 0; i < self->jets->len; i++)
	{
		Jet         *jet = &g_array_index (self->jets, Jet, i);
		const gfloat speed = sqrtf (jet->velocity[0] * jet->velocity[0] + jet->velocity[1] * jet->velocity[1] +
		                            jet->velocity[2] * jet->velocity[2]);
		gfloat       n[3];
		gfloat       a[3];
		gfloat       b[3];
		gfloat       before = 0.0f;
		guint        k;

		if (speed <= 0.0f)
			continue;
		/* from outside nothing comes in: it would come out of the wall */
		for (k = 0; k < 3; k++)
			if (jet->point[k] < self->origin[k] - self->dx || jet->point[k] > self->origin[k] + (gfloat) (self->n[k] + 1) * self->dx)
				break;
		if (k < 3)
			continue;
		if (!asked)
			room = room_left (self);
		asked = TRUE;
		jet->owed += G_PI * jet->radius * jet->radius * speed * dt / lrg_liquid_particles_get_particle_volume (self);
		for (k = 0; k < 3; k++)
		{
			n[k] = jet->velocity[k] / speed;
			a[k] = 0.0f;
		}
		k = fabsf (n[0]) < 0.6f ? 0 : 1;
		a[k] = 1.0f;
		b[0] = n[1] * a[2] - n[2] * a[1];
		b[1] = n[2] * a[0] - n[0] * a[2];
		b[2] = n[0] * a[1] - n[1] * a[0];
		{
			gfloat l = sqrtf (b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);

			for (k = 0; k < 3; k++)
				b[k] /= l;
		}
		a[0] = b[1] * n[2] - b[2] * n[1];
		a[1] = b[2] * n[0] - b[0] * n[2];
		a[2] = b[0] * n[1] - b[1] * n[0];
		if (self->n_mouths < MAX_MOUTHS && hangs (self, jet, dt))
		{
			gfloat *m = self->mouths[self->n_mouths++];

			for (k = 0; k < 3; k++)
			{
				m[k] = jet->point[k];
				m[4 + k] = jet->velocity[k];
			}
			m[3] = MAX (jet->radius, 0.6f * self->dx);
			m[7] = 1.0f / speed;
			before = NOZZLE * self->dx;
		}
		while (jet->owed >= 1.0)
		{
			gfloat r = jet->radius * sqrtf ((gfloat) g_rand_double (self->rand));
			gfloat t = (gfloat) (2.0 * G_PI * g_rand_double (self->rand));
			gfloat l = speed * dt * (gfloat) g_rand_double (self->rand);
			gfloat x[3];

			if (room == 0)
			{
				jet->owed = 0.0;
				break;
			}
			room--;
			jet->owed -= 1.0;
			for (k = 0; k < 3; k++)
				x[k] = jet->point[k] + a[k] * r * cosf (t) + b[k] * r * sinf (t) + n[k] * (l - before);
			for (k = 0; k < 3; k++)
				x[k] = CLAMP (x[k], self->origin[k] + 0.02f * self->dx, self->origin[k] + ((gfloat) self->n[k] - 0.02f) * self->dx);
			if (!add_particle (self, jet->liquid, x, jet->velocity, jet->temperature, jet->matter))
				jet->owed = 0.0;
		}
	}
}

/* How high the liquid stands that LrgBuoyancy knows of. */
static void
look_at_columns (LrgLiquidParticles *self)
{
	const gint n = self->n[0] * self->n[2];
	gint       i;

	for (i = 0; i < n; i++)
	{
		const gboolean wet = self->columns != NULL && self->columns[i].state == 1.0f;

		self->ground[i * 4 + 2] = wet ? self->columns[i].surface : 0.0f;
		self->ground[i * 4 + 3] = wet ? self->columns[i].floor : 1e9f;
	}
}

static void
look_at_wind (LrgLiquidParticles *self)
{
	gfloat *out = &self->ground[self->n[0] * self->n[2] * 4];
	gint    x;
	gint    y;
	gint    z;

	for (z = 0; z < PLACES; z++)
		for (y = 0; y < PLACES; y++)
			for (x = 0; x < PLACES; x++, out += 4)
			{
				const gfloat p[3] = { self->origin[0] + ((gfloat) x + 0.5f) / PLACES * (gfloat) self->n[0] * self->dx,
					                  self->origin[1] + ((gfloat) y + 0.5f) / PLACES * (gfloat) self->n[1] * self->dx,
					                  self->origin[2] + ((gfloat) z + 0.5f) / PLACES * (gfloat) self->n[2] * self->dx };
				gfloat       v[3] = { 0.0f, 0.0f, 0.0f };
				guint        k;

				self->wind (p, v, self->wind_data);
				for (k = 0; k < 3; k++)
					out[k] = isfinite (v[k]) ? CLAMP (v[k], -100.0f, 100.0f) : 0.0f;
			}
}

/* Where liquid on the floors takes particles back. */
static void
look_at_flow (LrgLiquidParticles *self)
{
	const gint middle = self->n[1] / 2;
	gint       x;
	gint       z;

	for (z = 0; z < self->n[2]; z++)
		for (x = 0; x < self->n[0]; x++)
		{
			gfloat         *g = &self->ground[(x + self->n[0] * z) * 4];
			LrgLiquidSample s;
			gfloat          p[3];
			gint            y;

			g[1] = 0.0f;
			p[0] = self->origin[0] + ((gfloat) x + 0.5f) * self->dx;
			p[2] = self->origin[2] + ((gfloat) z + 0.5f) * self->dx;
			p[1] = self->origin[1] + ((gfloat) middle + 0.5f) * self->dx;
			/* a little above the surface, or above the lowest open cell */
			if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (self->flow), p, &s))
			{
				/* or what lies on the bottom of a box that ends above */
				g[0] = MAX (s.surface + 0.25f * self->dx, self->origin[1] + 0.6f * self->dx);
				g[1] = 1.0f;
				continue;
			}
			for (y = 0; y < self->n[1] && (self->solid[at (self, x, y, z)] & 1); y++)
				;
			if (y < self->n[1])
			{
				g[0] = self->origin[1] + ((gfloat) y + 0.6f) * self->dx;
				g[1] = 1.0f;
			}
		}
}

/* Whether a particle is in the last cells before a side without a wall. */
static gboolean
has_left (const LrgLiquidParticles *self,
          const gfloat             *x)
{
	guint k;

	for (k = 0; k < 3 && self->open != LRG_AIR_SIDE_NONE; k++)
	{
		const gint c = (gint) ((x[k] - self->origin[k]) / self->dx);

		if ((c <= 0 && (self->open & (1u << (2 * k)))) || (c >= self->n[k] - 1 && (self->open & (2u << (2 * k)))))
			return TRUE;
	}
	return FALSE;
}

static void
take_back_cpu (LrgLiquidParticles *self)
{
	guint i;

	for (i = 0; i < self->slots; i++)
	{
		Particle     *q = &self->p[i];
		const gfloat *g;
		gint          x;
		gint          z;

		if (q->a[3] < 0.0f)
			continue;
		x = CLAMP ((gint) ((q->a[0] - self->origin[0]) / self->dx), 0, self->n[0] - 1);
		z = CLAMP ((gint) ((q->a[2] - self->origin[2]) / self->dx), 0, self->n[2] - 1);
		g = &self->ground[(x + self->n[0] * z) * 4];
		if ((self->flow != NULL && g[1] > 0.0f && q->a[1] < g[0]) || has_left (self, q->a))
		{
			give_back (self, i, q->a, q->b);
			q->a[3] = -1.0f;
		}
	}
}

/* Adds what a part was given to its collider. */
static void
count_shove (LrgLiquidParticles *self,
             guint               number,
             const gdouble      *s)
{
	const gdouble m = lrg_liquid_particles_get_particle_volume (self) * self->liquids[0]->density;
	guint         i;
	guint         k;

	if (s[0] == 0.0 && s[1] == 0.0 && s[2] == 0.0 && s[3] == 0.0 && s[4] == 0.0 && s[5] == 0.0)
		return;
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *c = g_ptr_array_index (self->colliders, i);

		if (c->number != number || c->pieces->len == 0)
			continue;
		for (k = 0; k < 6; k++)
			c->push[k] += s[k] * m * (k < 3 ? 1.0 : self->dx);
		return;
	}
}

static void
count_shoves_cpu (LrgLiquidParticles *self)
{
	guint n = _lrg_worker_team_get_n (self->team);
	guint w;
	guint i;
	guint k;

	for (i = 0; i < self->n_parts; i++)
	{
		gdouble s[6] = { 0.0 };

		for (w = 0; w < n; w++)
			for (k = 0; k < 6; k++)
				s[k] += self->shoves[(w * MAX_PARTS + i) * 6 + k];
		count_shove (self, self->owner[i], s);
	}
	memset (self->shoves, 0, sizeof (gdouble) * 6 * MAX_PARTS * n);
}

/* What the card has told by now: how fast it is, and what went back. */
static void
hear_reports (LrgLiquidParticles *self,
              gboolean            wait)
{
	Report *report;

	while ((report = g_queue_peek_head (&self->reports)) != NULL &&
	       (wait || self->offline || (!self->live && g_queue_get_length (&self->reports) > MOST_BEHIND) || lrg_gpu_readback_is_ready (report->readback)))
	{
		GBytes *bytes = lrg_gpu_readback_get_bytes (report->readback);

		if (bytes != NULL)
		{
			const gint32 *head = g_bytes_get_data (bytes, NULL);
			const gfloat *list = (const gfloat *) (gconstpointer) (head + GONE_HEAD / 4);
			gint          n = MIN (head[1], GONE_ROOM);
			gint          i;

			self->faster = MAX ((gfloat) head[0] / 1000.0f - self->fastest, 0.0f);
			self->fastest = (gfloat) head[0] / 1000.0f;
			for (i = 0; i < n; i++)
			{
				gint32 slot;

				memcpy (&slot, &list[i * 8 + 3], sizeof slot);
				give_back (self, (guint) (slot - GONE_SLOT), &list[i * 8], &list[i * 8 + 4]);
			}
			for (i = 0; i < MAX_PARTS && self->watched; i++)
			{
				gdouble s[6];
				guint   k;

				for (k = 0; k < 6; k++)
				{
					const gint32 *low = &head[4 + i * 16 + (gint) (k < 3 ? k : k + 5)];

					s[k] = (low[4] * 4294967296.0 + (guint32) low[0]) / 256.0;
				}
				count_shove (self, report->owner[i], s);
			}
		}
		report_free (g_queue_pop_head (&self->reports));
	}
}

/* What a fall brings, in our numbers of the matters. */
static void
take_load (LrgLiquidParticles  *self,
           const LrgLiquidFall *fall,
           gfloat               volume,
           gfloat              *out_matter)
{
	guint k;

	for (k = 0; k < LIQUID_MIX_MATTERS; k++)
	{
		const LrgLiquidMatter *m = _lrg_liquid_flow_get_matter (self->flow, k);
		guint                  i;

		if (m == NULL || !(fall->matter[k] > 0.0f))
			continue;
		if (self->flow_kind[k] == 0)
		{
			/* the same as one there is, or another */
			for (i = 0; i < LIQUID_MIX_MATTERS; i++)
			{
				const LrgLiquidMatter *own = lrg_liquid_particles_get_matter (self, i);

				if (own != NULL && memcmp (own, m, sizeof *own) == 0)
					break;
			}
			if (i == LIQUID_MIX_MATTERS)
				i = lrg_liquid_particles_add_matter (self, m);
			self->flow_kind[k] = i + 1 == 0 ? G_MAXUINT : i + 1;
		}
		self->flow_matter[k] += (gdouble) fall->matter[k] * volume;
		if (self->flow_kind[k] != G_MAXUINT)
			out_matter[self->flow_kind[k] - 1] = fall->matter[k];
	}
	if (_lrg_liquid_flow_is_warm (self->flow))
	{
		self->coldest = MIN (self->coldest, fall->temperature);
		self->hottest = MAX (self->hottest, fall->temperature);
		if (load_up (self))
			self->flow_warmth += (gdouble) fall->temperature * volume;
	}
}

static gboolean
on_spill (const LrgLiquidFall *fall,
          gfloat               volume,
          gpointer             user_data)
{
	LrgLiquidParticles *self = user_data;
	const gdouble       one = lrg_liquid_particles_get_particle_volume (self);
	const gfloat        speed = sqrtf (fall->velocity[0] * fall->velocity[0] + fall->velocity[2] * fall->velocity[2]);
	gfloat              nx = speed > 0.0f ? fall->velocity[0] / speed : 1.0f;
	gfloat              nz = speed > 0.0f ? fall->velocity[2] / speed : 0.0f;
	gfloat              thick;
	guint               k;
	guint               n;
	gdouble             want;
	gfloat              matter[LIQUID_MIX_MATTERS] = { 0.0f, 0.0f, 0.0f };

	/* those that stand still, as their entity does, take nothing: it would be
	 * gone */
	if (_lrg_liquid_flow_get_round (self->flow) - self->flow_round > IDLE)
		return FALSE;
	for (k = 0; k < 3; k++)
		if (fall->position[k] < self->origin[k] + self->dx ||
		    fall->position[k] > self->origin[k] + ((gfloat) self->n[k] - 1.0f) * self->dx)
			return FALSE;
	/* whole particles; what is over waits for the next */
	want = self->owed + volume / one;
	n = (guint) want;
	if (self->count + n > self->max)
		return FALSE;
	self->owed = want - n;
	thick = fall->rate / MAX (fall->width * speed, 1e-6f);
	take_load (self, fall, volume, matter);
	for (k = 0; k < n; k++)
	{
		gfloat side = ((gfloat) g_rand_double (self->rand) - 0.5f) * fall->width;
		gfloat x[3];

		x[0] = fall->position[0] - nz * side + nx * self->dx * (gfloat) g_rand_double (self->rand);
		x[1] = fall->position[1] + ((gfloat) g_rand_double (self->rand) - 0.5f) * thick;
		x[2] = fall->position[2] + nx * side + nz * self->dx * (gfloat) g_rand_double (self->rand);
		if (!add_particle (self, 0, x, fall->velocity, fall->temperature, matter))
			break;
	}
	/* what found no place comes with the next */
	self->owed += n - k;
	return TRUE;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_liquid_particles_dispose (GObject *object)
{
	LrgLiquidParticles *self = LRG_LIQUID_PARTICLES (object);

	if (self->flow != NULL)
		_lrg_liquid_flow_remove_taker (self->flow, self);
	g_clear_object (&self->flow);
	lrg_liquid_particles_set_wind (self, NULL, NULL, NULL);
	drop_gpu (self);
	G_OBJECT_CLASS (lrg_liquid_particles_parent_class)->dispose (object);
}

static void
lrg_liquid_particles_finalize (GObject *object)
{
	LrgLiquidParticles *self = LRG_LIQUID_PARTICLES (object);
	guint               i;

	for (i = 0; i < self->n_liquids; i++)
		lrg_liquid_free (self->liquids[i]);
	g_clear_pointer (&self->team, _lrg_worker_team_free);
	g_clear_pointer (&self->viscous, _lrg_liquid_viscous_free);
	g_clear_pointer (&self->fresh, g_array_unref);
	g_ptr_array_unref (self->colliders);
	g_array_unref (self->jets);
	g_array_unref (self->empty);
	g_array_unref (self->readout);
	g_clear_pointer (&self->loadout, g_array_unref);
	g_clear_pointer (&self->mix, _lrg_liquid_mix_free);
	g_clear_pointer (&self->box, _lrg_liquid_box_free);
	g_rand_free (self->rand);
	g_free (self->solid);
	g_free (self->ground);
	g_free (self->shoves);
	g_free (self->p);
	g_free (self->sum);
	g_free (self->u);
	g_free (self->cell);
	g_free (self->blend);
	g_free (self->spare);
	g_free (self->holds);
	g_free (self->at_edge);
	g_free (self->order);
	g_free (self->columns);
	g_free (self->work);
	g_free (self->layer);
	G_OBJECT_CLASS (lrg_liquid_particles_parent_class)->finalize (object);
}

static void
lrg_liquid_particles_class_init (LrgLiquidParticlesClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_liquid_particles_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_particles_finalize;
}

static void
lrg_liquid_particles_init (LrgLiquidParticles *self)
{
	self->gravity[1] = -9.81f;
	self->iterations = 40;
	self->max_steps = 8;
	self->tolerance = 0.01f;
	self->unpressed = TRUE;
	self->coldest = G_MAXFLOAT;
	self->colliders = g_ptr_array_new_with_free_func (collider_free);
	self->jets = g_array_new (FALSE, FALSE, sizeof (Jet));
	self->empty = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->readout = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->rand = g_rand_new_with_seed (7);
	g_queue_init (&self->reports);
	g_queue_init (&self->sights);
}

/* The walls of the box alone at a node. */
static guint8
box_walls (const LrgLiquidParticles *self,
           const gint               *c)
{
	guint8 s = 0;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		if (c[k] == self->n[k])
			s |= 1;
		if (c[k] == 0 || c[k] == self->n[k])
			s |= (guint8) (2u << k);
	}
	return s;
}

/* Reading walls: the nodes from @lo to @hi, both included. */
typedef struct
{
	LrgLiquidParticles *self;
	LrgAirSnapshot     *snapshot;
	const gint         *lo;
	const gint         *hi;
} Walls;

static void
read_walls (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	const Walls        *w = data;
	LrgLiquidParticles *self = w->self;
	gint                c[3];
	gint                a;

	for (c[2] = w->lo[2] + (gint) first; c[2] < w->lo[2] + (gint) last; c[2]++)
		for (c[1] = w->lo[1]; c[1] <= w->hi[1]; c[1]++)
			for (c[0] = w->lo[0]; c[0] <= w->hi[0]; c[0]++)
			{
				const gfloat p[3] = { self->origin[0] + ((gfloat) c[0] + 0.5f) * self->dx,
					                  self->origin[1] + ((gfloat) c[1] + 0.5f) * self->dx,
					                  self->origin[2] + ((gfloat) c[2] + 0.5f) * self->dx };
				guint8       s = box_walls (self, c);

				if (w->snapshot != NULL && !(s & 1))
				{
					if (_lrg_air_snapshot_is_solid (w->snapshot, p))
						s |= 15;
					else
						for (a = 0; a < 3; a++)
						{
							gfloat back[3] = { 0.0f, 0.0f, 0.0f };

							back[a] = -1.0f;
							if (lrg_air_snapshot_trace (w->snapshot, p, back, self->dx, NULL))
								s |= (guint8) (2 << a);
						}
				}
				self->solid[at (self, c[0], c[1], c[2])] = s;
			}
}

static void
set_walls (LrgLiquidParticles *self,
           LrgAirSnapshot     *snapshot,
           const gint         *lo,
           const gint         *hi)
{
	const gint     step[3] = { 1, self->n[0] + 1, (self->n[0] + 1) * (self->n[1] + 1) };
	const guint    layers = (guint) (hi[2] - lo[2] + 1);
	Walls          w = { self, snapshot, lo, hi };
	gint           c[3];
	gint           a;

	/* a microsecond or two each */
	if (snapshot != NULL && (gsize) layers * (gsize) (hi[0] - lo[0] + 1) * (gsize) (hi[1] - lo[1] + 1) > 4096u)
	{
		g_autoptr(LrgWorkerTeam) own = self->team == NULL ? _lrg_worker_team_new (0) : NULL;

		_lrg_worker_team_run (own != NULL ? own : self->team, layers, 1, read_walls, &w);
	}
	else
		read_walls (0, layers, 0, &w);
	/* the far sides of solid cells */
	for (c[2] = lo[2]; c[2] <= hi[2]; c[2]++)
		for (c[1] = lo[1]; c[1] <= hi[1]; c[1]++)
			for (c[0] = lo[0]; c[0] <= hi[0]; c[0]++)
			{
				const gint i = at (self, c[0], c[1], c[2]);

				for (a = 0; a < 3; a++)
					if (c[a] > 0 && (self->solid[i - step[a]] & 1))
						self->solid[i] |= (guint8) (2 << a);
			}
	self->hollow = 0;
	for (c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++)
				self->hollow += self->solid[at (self, c[0], c[1], c[2])] & 1 ? 0 : 1;
	send_solid (self);
}

/* Cells along a side of @size metres. */
static gdouble
cells_along (gdouble size,
             gdouble cell)
{
	return MAX (ceil (size / cell - 1e-3), 2.0);
}

gfloat
_lrg_liquid_particles_fit_cell (const gfloat *size,
                                gfloat        cell)
{
	gdouble c = cell;

	while (cells_along (size[0], c) > 1023.0 || cells_along (size[1], c) > 1023.0 || cells_along (size[2], c) > 1023.0 ||
	       (cells_along (size[0], c) + 1.0) * (cells_along (size[1], c) + 1.0) * (cells_along (size[2], c) + 1.0) > MOST_NODES)
		c *= 1.05;
	return (gfloat) c;
}

static gboolean
check_box (const gfloat  *min,
           const gfloat  *size,
           gfloat         cell,
           guint          max_particles,
           GError       **error)
{
	gdouble nodes = 1.0;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		/* numbers of single precision, that have to tell half cells apart */
		if (!isfinite (min[k]) || !isfinite (size[k]) || !isfinite (cell) || fabs (min[k]) + fabs (size[k]) > 1e6 * cell)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "a box of %g m from %g m in cells of %g m cannot be worked with",
			             size[k], min[k], cell);
			return FALSE;
		}
		if (cells_along (size[k], cell) > 1023.0)
			nodes = G_MAXDOUBLE;
		else
			nodes *= cells_along (size[k], cell) + 1.0;
	}
	if (nodes > MOST_NODES || max_particles > MOST_NODES * 4u)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
		             "a box of %g x %g x %g m in cells of %g m with %u particles is more than there is room for", size[0], size[1], size[2],
		             cell, max_particles);
		return FALSE;
	}
	return TRUE;
}

LrgLiquidParticles *
lrg_liquid_particles_new (const LrgLiquid  *liquid,
                          const gfloat     *min,
                          const gfloat     *size,
                          gfloat            cell,
                          guint             max_particles,
                          LrgAirBackend     backend,
                          LrgGpuCompute    *compute,
                          GError          **error)
{
	g_autoptr(LrgLiquidParticles) self = NULL;
	guint                         k;

	g_return_val_if_fail (min != NULL && size != NULL, NULL);
	g_return_val_if_fail (cell > 0.0f && max_particles > 0, NULL);
	g_return_val_if_fail (compute == NULL || LRG_IS_GPU_COMPUTE (compute), NULL);
	if (!check_box (min, size, cell, max_particles, error))
		return NULL;
	self = g_object_new (LRG_TYPE_LIQUID_PARTICLES, NULL);
	self->liquids[self->n_liquids++] = _lrg_liquid_copy_checked (liquid);
	self->dx = cell;
	self->max = max_particles;
	self->nodes = 1;
	for (k = 0; k < 3; k++)
	{
		self->origin[k] = min[k];
		self->n[k] = (gint) cells_along (size[k], cell);
		self->nodes *= self->n[k] + 1;
	}
	self->solid = g_malloc0 ((gsize) (self->nodes + 3) / 4 * 4);

	self->backend = LRG_AIR_BACKEND_CPU;
	if (backend != LRG_AIR_BACKEND_CPU)
	{
		g_autoptr(GError) problem = NULL;

		self->compute = compute != NULL ? g_object_ref (compute) : lrg_gpu_compute_new (&problem);
		if (self->compute != NULL && backend == LRG_AIR_BACKEND_AUTO && lrg_gpu_compute_is_software (self->compute))
			g_clear_object (&self->compute);
		if (self->compute != NULL && make_gpu (self, &problem))
			self->backend = LRG_AIR_BACKEND_GPU;
		else if (backend == LRG_AIR_BACKEND_GPU)
		{
			g_propagate_error (error, g_steal_pointer (&problem));
			return NULL;
		}
		else
			drop_gpu (self);
	}
	{
		const gint lo[3] = { 0, 0, 0 };

		set_walls (self, NULL, lo, self->n);
	}
	self->ground = g_new0 (gfloat, ((gsize) (self->n[0] * self->n[2]) + PLACES * PLACES * PLACES) * 4);
	if (self->backend == LRG_AIR_BACKEND_CPU)
	{
		/* for a few cells more threads take longer to meet than to work */
		self->team = _lrg_worker_team_new (MIN (1u + (guint) self->nodes / 4096u, MIN (g_get_num_processors (), 16u)));
		self->p = g_try_new0 (Particle, max_particles);
		if (self->p == NULL)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "no memory for %u particles", max_particles);
			return NULL;
		}
		self->sum = g_new0 (gfloat, (gsize) self->nodes * 9);
		self->u = g_new0 (gfloat, (gsize) self->nodes * 4);
		self->cell = g_new0 (gfloat, (gsize) self->nodes * 4);
		self->blend = g_new0 (gfloat, (gsize) self->nodes * 4);
		self->spare = g_new0 (gfloat, (gsize) self->nodes * 4);
		self->order = g_new0 (guint32, max_particles);
		self->layer = g_new0 (guint32, (gsize) self->n[2] + 3);
		self->shoves = g_new0 (gdouble, 6 * MAX_PARTS * (gsize) _lrg_worker_team_get_n (self->team));
	}
	/* what stands before it flows is as thick as its flow lets it be, in each
	 * place another */
	if (self->liquids[0]->yield_stress > LIQUID_YIELDS)
		mix_changed (self);
	else
		get_ready (self);
	return g_steal_pointer (&self);
}

LrgAirBackend
lrg_liquid_particles_get_backend (LrgLiquidParticles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), LRG_AIR_BACKEND_CPU);
	return self->backend;
}

/* All slots, the empty ones too; on the graphics card this waits, and @copy is
 * to be freed. */
static const Particle *
read_slots (LrgLiquidParticles  *self,
            Particle           **copy)
{
	if (self->backend != LRG_AIR_BACKEND_GPU)
		return self->p;
	hear_reports (self, TRUE);
	send_fresh (self);
	*copy = g_new0 (Particle, MAX (self->slots, 1));
	if (self->slots == 0)
		return *copy;
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_TRANSFER);
	return lrg_gpu_buffer_read (self->buffers[BUFFER_PARTICLES], 0, sizeof (Particle) * self->slots, *copy) ? *copy : NULL;
}

/* Those there already are as their liquid is. */
static void
load_all (LrgLiquidParticles *self)
{
	guint i;

	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		/* those still under way, too */
		_lrg_liquid_mix_fill (self->mix);
		return;
	}

	for (i = 0; i < self->slots && self->p != NULL; i++)
		if (self->p[i].a[3] >= 0.0f)
			_lrg_liquid_mix_put_fresh (self->mix, i, (guint) self->p[i].a[3], self->liquids[(guint) self->p[i].a[3]]->temperature, NULL);
}

/* Makes the mix, or tells it of another liquid. */
static gboolean
mix_changed (LrgLiquidParticles *self)
{
	const gboolean was = self->mix != NULL && _lrg_liquid_mix_is_loaded (self->mix);
	guint          i;

	if (self->mix == NULL)
	{
		g_autoptr(GError) error = NULL;

		self->mix = _lrg_liquid_mix_new (self->n, self->origin, self->dx, self->max, self->compute, self->box, &error);
		if (self->mix == NULL)
		{
			g_warning ("LrgLiquidParticles: liquids do not mix here: %s", error->message);
			return FALSE;
		}
	}
	for (i = 0; i < self->n_liquids; i++)
		self->coldest = MIN (self->coldest, self->liquids[i]->temperature);
	_lrg_liquid_mix_set_liquids (self->mix, self->liquids, self->n_liquids);
	if (!was && _lrg_liquid_mix_is_loaded (self->mix))
		load_all (self);
	get_ready (self);
	return TRUE;
}

/* From now on every particle has numbers of its own. */
static gboolean
load_up (LrgLiquidParticles *self)
{
	if (self->mix == NULL && !mix_changed (self))
		return FALSE;
	if (!_lrg_liquid_mix_is_loaded (self->mix))
	{
		_lrg_liquid_mix_set_loaded (self->mix);
		load_all (self);
		get_ready (self);
	}
	return TRUE;
}

guint
lrg_liquid_particles_add_liquid (LrgLiquidParticles *self,
                                 const LrgLiquid    *liquid)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	g_return_val_if_fail (liquid != NULL, 0);
	g_return_val_if_fail (self->n_liquids < LRG_LIQUID_PARTICLES_MAX_LIQUIDS, 0);
	self->liquids[self->n_liquids] = _lrg_liquid_copy_checked (liquid);
	self->n_liquids++;
	mix_changed (self);
	return self->n_liquids - 1;
}

guint
lrg_liquid_particles_get_n_liquids (LrgLiquidParticles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	return self->n_liquids;
}

guint
lrg_liquid_particles_add_matter (LrgLiquidParticles    *self,
                                 const LrgLiquidMatter *matter)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), G_MAXUINT);
	g_return_val_if_fail (matter != NULL, G_MAXUINT);
	return load_up (self) ? _lrg_liquid_mix_add_matter (self->mix, matter) : G_MAXUINT;
}

const LrgLiquidMatter *
lrg_liquid_particles_get_matter (LrgLiquidParticles *self,
                                 guint               number)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	return self->mix != NULL ? _lrg_liquid_mix_get_matter (self->mix, number) : NULL;
}

static gboolean
is_warmth (gfloat temperature)
{
	return temperature >= 0.1f && temperature <= 1e5f;
}

void
lrg_liquid_particles_set_added (LrgLiquidParticles *self,
                                gfloat              temperature,
                                const gfloat       *matter)
{
	guint n;
	guint i;

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	memset (self->matter, 0, sizeof self->matter);
	n = self->mix != NULL ? _lrg_liquid_mix_get_n_matters (self->mix) : 0;
	for (i = 0; matter != NULL && i < n; i++)
	{
		const LrgLiquidMatter *m = _lrg_liquid_mix_get_matter (self->mix, i);

		if (matter[i] > 0.0f)
			self->matter[i] = MIN (matter[i], m->density * m->packing);
	}
	self->warm = is_warmth (temperature);
	if (!self->warm || !load_up (self))
		return;
	self->temperature = temperature;
	self->coldest = MIN (self->coldest, temperature);
	self->hottest = MAX (self->hottest, temperature);
}

void
lrg_liquid_particles_set_surroundings (LrgLiquidParticles *self,
                                       gfloat              air_temperature,
                                       gfloat              air_transfer,
                                       gfloat              wall_temperature,
                                       gfloat              wall_transfer)
{
	LiquidMixAround around;

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	around.air_temperature = is_warmth (air_temperature) ? air_temperature : 293.15f;
	around.wall_temperature = is_warmth (wall_temperature) ? wall_temperature : 293.15f;
	around.air_transfer = air_transfer > 0.0f ? MIN (air_transfer, 1e6f) : 0.0f;
	around.wall_transfer = wall_transfer > 0.0f ? MIN (wall_transfer, 1e6f) : 0.0f;
	if (!load_up (self))
		return;
	if (around.air_transfer > 0.0f)
		self->coldest = MIN (self->coldest, around.air_temperature);
	if (around.wall_transfer > 0.0f)
		self->coldest = MIN (self->coldest, around.wall_temperature);
	self->hottest = MAX (self->hottest, MAX (air_transfer > 0.0f ? around.air_temperature : 0.0f, wall_transfer > 0.0f ? around.wall_temperature : 0.0f));
	_lrg_liquid_mix_set_around (self->mix, &around);
}

static void
give (LrgLiquidParticles *self,
      const gfloat       *center,
      gfloat              radius,
      gint                matter,
      gdouble             amount)
{
	if (!liquid_is_finite3 (center) || !(radius > 0.0f) || !isfinite (amount) || amount == 0.0)
		return;
	if (load_up (self))
		_lrg_liquid_mix_give (self->mix, center, radius, matter, amount);
}

void
lrg_liquid_particles_give_heat (LrgLiquidParticles *self,
                                const gfloat       *center,
                                gfloat              radius,
                                gdouble             joules)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (center != NULL);
	/* who takes heat may make it as cold as can be, who gives it as hot */
	if (joules < 0.0)
		self->coldest = MIN (self->coldest, 200.0f);
	else
		self->hottest = 1e5f;
	give (self, center, radius, -1, joules);
}

void
lrg_liquid_particles_give_matter (LrgLiquidParticles *self,
                                  const gfloat       *center,
                                  gfloat              radius,
                                  guint               matter,
                                  gdouble             kilograms)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (center != NULL);
	if (self->mix == NULL || matter >= _lrg_liquid_mix_get_n_matters (self->mix))
		return;
	give (self, center, radius, (gint) matter, kilograms);
}

const gfloat *
lrg_liquid_particles_read_loads (LrgLiquidParticles *self,
                                 guint              *out_n)
{
	guint i;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	g_return_val_if_fail (out_n != NULL, NULL);
	*out_n = 0;
	if (self->mix == NULL || !_lrg_liquid_mix_is_loaded (self->mix))
		return NULL;
	{
		/* which slots are in use, and in which order read() has them */
		g_autofree Particle *copy = NULL;
		const Particle      *p = read_slots (self, &copy);

		if (p == NULL || !_lrg_liquid_mix_fetch (self->mix, self->buffers[BUFFER_PARTICLES], self->slots))
			return NULL;
		if (self->loadout == NULL)
			self->loadout = g_array_new (FALSE, FALSE, sizeof (gfloat));
		g_array_set_size (self->loadout, 0);
		for (i = 0; i < self->slots; i++)
		{
			gfloat load[LIQUID_MIX_LOAD];

			if (p[i].a[3] < 0.0f)
				continue;
			_lrg_liquid_mix_get_load (self->mix, i, load);
			g_array_append_vals (self->loadout, load, LIQUID_MIX_LOAD);
		}
	}
	*out_n = self->loadout->len;
	return (const gfloat *) (gpointer) self->loadout->data;
}

gboolean
_lrg_liquid_particles_get_box (LrgLiquidParticles *self,
                               gfloat             *min,
                               gfloat             *max)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		min[k] = self->origin[k];
		max[k] = self->origin[k] + (gfloat) self->n[k] * self->dx;
	}
	return TRUE;
}

gboolean
_lrg_liquid_particles_get_clings (LrgLiquidParticles *self)
{
	return self->clings;
}

/* As before the first lrg_liquid_particles_set_wetting(). */
void
_lrg_liquid_particles_stop_clinging (LrgLiquidParticles *self)
{
	guint i;

	self->clings = FALSE;
	memset (self->wall_wets, 0, sizeof self->wall_wets);
	for (i = 0; i < self->colliders->len; i++)
		memset (((Collider *) g_ptr_array_index (self->colliders, i))->wets, 0, 2 * sizeof (gfloat));
	if (self->holds != NULL)
	{
		memset (self->holds, 0, self->nodes * sizeof (gfloat));
		memset (self->at_edge, 0, self->nodes);
	}
}

LrgGpuBuffer *
_lrg_liquid_particles_get_load_buffer (LrgLiquidParticles *self)
{
	return self->mix != NULL && self->backend == LRG_AIR_BACKEND_GPU ? _lrg_liquid_mix_get_load_buffer (self->mix) : NULL;
}

const gfloat *
_lrg_liquid_particles_read_raw_loads (LrgLiquidParticles *self,
                                      guint              *out_n)
{
	const gfloat *l = lrg_liquid_particles_read_loads (self, out_n);
	gfloat       *out;
	guint         i;
	guint         k = 0;

	if (l == NULL)
		return NULL;
	out = (gfloat *) (gpointer) self->loadout->data;
	for (i = 0; i < self->slots && self->p != NULL; i++)
		if (self->p[i].a[3] >= 0.0f)
			out[8 * k++ + 7] = _lrg_liquid_mix_get_warmth (self->mix, i);
	return out;
}

gfloat
_lrg_liquid_particles_get_hottest (LrgLiquidParticles *self)
{
	gfloat hot = self->hottest;
	guint  i;

	for (i = 0; i < self->n_liquids; i++)
		hot = MAX (hot, self->liquids[i]->temperature);
	return hot;
}

gboolean
lrg_liquid_particles_get_totals (LrgLiquidParticles *self,
                                 LrgLiquidTotals    *out)
{
	const gdouble        one = lrg_liquid_particles_get_particle_volume (self);
	g_autofree Particle *copy = NULL;
	const Particle      *p;
	gdouble              warm = 0.0;
	guint                n = 0;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	p = read_slots (self, &copy);
	if (p == NULL)
		return FALSE;
	if (self->mix == NULL || !_lrg_liquid_mix_is_loaded (self->mix))
	{
		for (i = 0; i < self->slots; i++)
			if (p[i].a[3] >= 0.0f)
				out->volume[(guint) p[i].a[3]] += one;
		return FALSE;
	}
	if (!_lrg_liquid_mix_fetch (self->mix, self->buffers[BUFFER_PARTICLES], self->slots))
		return FALSE;
	for (i = 0; i < self->slots; i++)
	{
		gfloat load[LIQUID_MIX_LOAD];

		if (p[i].a[3] < 0.0f)
			continue;
		_lrg_liquid_mix_get_load (self->mix, i, load);
		for (k = 0; k < LIQUID_MIX_LIQUIDS; k++)
			out->volume[k] += one * load[k];
		for (k = 0; k < LIQUID_MIX_MATTERS; k++)
			out->matter[k] += one * load[4 + k];
		out->heat += one * _lrg_liquid_mix_get_heat (self->mix, i);
		warm += load[7];
		n++;
	}
	out->temperature = n > 0 ? warm / n : 0.0;
	return TRUE;
}

const LrgLiquid *
lrg_liquid_particles_get_liquid (LrgLiquidParticles *self,
                                 guint               number)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	return number < self->n_liquids ? self->liquids[number] : NULL;
}

void
lrg_liquid_particles_set_gravity (LrgLiquidParticles *self,
                                  const gfloat       *gravity)
{
	guint i;

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (gravity != NULL);
	if (!liquid_is_finite3 (gravity))
		return;
	for (i = 0; i < 3; i++)
	{
		const gfloat g = CLAMP (gravity[i], -TOP_SPEED, TOP_SPEED);

		/* who says every frame what it is changes nothing */
		if (g != self->gravity[i])
			self->unpressed = TRUE;
		self->gravity[i] = g;
	}
}

void
lrg_liquid_particles_set_quality (LrgLiquidParticles *self,
                                  guint               iterations,
                                  guint               max_steps)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	self->iterations = CLAMP (iterations, 1, 10000);
	self->max_steps = CLAMP (max_steps, 1, 1000);
}

void
lrg_liquid_particles_set_tolerance (LrgLiquidParticles *self,
                                    gfloat              tolerance)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	if (isfinite (tolerance))
		self->tolerance = CLAMP (tolerance, 1e-6f, 0.5f);
}

void
lrg_liquid_particles_set_snapshot (LrgLiquidParticles *self,
                                   LrgAirSnapshot     *snapshot)
{
	const gint lo[3] = { 0, 0, 0 };

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	self->unpressed = TRUE;
	set_walls (self, snapshot, lo, self->n);
}

void
_lrg_liquid_particles_change_walls (LrgLiquidParticles *self,
                                    LrgAirSnapshot     *snapshot,
                                    const gfloat       *min,
                                    const gfloat       *max)
{
	gint  lo[3];
	gint  hi[3];
	guint k;

	for (k = 0; k < 3; k++)
	{
		/* a wall between two cells is asked for from the one behind it */
		lo[k] = liquid_cell ((min[k] - self->origin[k]) / self->dx - 1.0, 0, self->n[k]);
		hi[k] = liquid_cell ((max[k] - self->origin[k]) / self->dx + 2.0, 0, self->n[k]);
	}
	set_walls (self, snapshot, lo, hi);
}

static void
decompose (const gfloat *matrix,
           gfloat       *out)
{
	gfloat scale[3];

	guint  i;

	/* where nothing can be it stays where it was */
	for (i = 0; i < 16; i++)
		if (!(fabsf (matrix[i]) < 1e6f))
			return;
	lrg_math3d_decompose_quat (matrix, out, &out[3], scale);
	if (fabsf (out[3] * out[3] + out[4] * out[4] + out[5] * out[5] + out[6] * out[6] - 1.0f) < 0.01f)
		return;
	out[3] = out[4] = out[5] = 0.0f;
	out[6] = 1.0f;
}

guint
lrg_liquid_particles_add_collider (LrgLiquidParticles *self,
                                   LrgPhysicsShape    *shape,
                                   const gfloat       *matrix)
{
	Collider *c;
	gfloat    identity[16];
	guint     n = 0;
	guint     i;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), G_MAXUINT);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), G_MAXUINT);
	g_return_val_if_fail (matrix != NULL, G_MAXUINT);
	c = g_new0 (Collider, 1);
	c->pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	c->number = ++self->next_number;
	lrg_math3d_identity (identity);
	for (i = 0; i < self->colliders->len; i++)
		n += ((Collider *) g_ptr_array_index (self->colliders, i))->pieces->len;
	if (!add_pieces (c->pieces, shape, identity) || c->pieces->len == 0 || n + c->pieces->len > MAX_PARTS)
	{
		collider_free (c);
		return G_MAXUINT;
	}
	c->from[6] = 1.0f;
	decompose (matrix, c->from);
	memcpy (c->to, c->from, sizeof c->to);
	/* the place of one that was removed, or a level where things come and go
	 * would grow for ever */
	for (i = 0; i < self->colliders->len; i++)
		if (((Collider *) g_ptr_array_index (self->colliders, i))->pieces->len == 0)
			break;
	if (i < self->colliders->len)
	{
		collider_free (g_ptr_array_index (self->colliders, i));
		g_ptr_array_index (self->colliders, i) = c;
	}
	else
		g_ptr_array_add (self->colliders, c);
	place_parts (self, 0.0f, 1.0f);
	return i;
}

void
lrg_liquid_particles_move_collider (LrgLiquidParticles *self,
                                    guint               collider,
                                    const gfloat       *matrix)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (collider < self->colliders->len);
	g_return_if_fail (matrix != NULL);
	decompose (matrix, ((Collider *) g_ptr_array_index (self->colliders, collider))->to);
}

void
lrg_liquid_particles_remove_collider (LrgLiquidParticles *self,
                                      guint               collider)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (collider < self->colliders->len);
	{
		Collider *c = g_ptr_array_index (self->colliders, collider);

		g_array_set_size (c->pieces, 0);
		memcpy (c->to, c->from, sizeof c->to);
	}
	place_parts (self, 0.0f, 1.0f);
}

gboolean
lrg_liquid_particles_take_push (LrgLiquidParticles *self,
                                guint               collider,
                                gfloat             *out_impulse,
                                gfloat             *out_torque)
{
	Collider *c;
	gboolean  any = FALSE;
	guint     k;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), FALSE);
	g_return_val_if_fail (collider < self->colliders->len, FALSE);
	self->watched = TRUE;
	c = g_ptr_array_index (self->colliders, collider);
	for (k = 0; k < 3; k++)
	{
		any |= c->push[k] != 0.0 || c->push[3 + k] != 0.0;
		if (out_impulse != NULL)
			out_impulse[k] = (gfloat) c->push[k];
		if (out_torque != NULL)
			out_torque[k] = (gfloat) c->push[3 + k];
	}
	memset (c->push, 0, sizeof c->push);
	return any;
}

void
lrg_liquid_particles_set_wetting (LrgLiquidParticles *self,
                                  guint               collider,
                                  gdouble             advancing,
                                  gdouble             receding)
{
	gfloat wets[2];

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	advancing = isfinite (advancing) ? CLAMP (advancing, 0.0, 180.0) : 90.0;
	receding = isfinite (receding) ? CLAMP (receding, 0.0, advancing) : advancing;
	wets[0] = (gfloat) cos (advancing * G_PI / 180.0);
	wets[1] = (gfloat) cos (receding * G_PI / 180.0);
	if (collider == G_MAXUINT)
		memcpy (self->wall_wets, wets, sizeof wets);
	else if (collider < self->colliders->len)
		memcpy (((Collider *) g_ptr_array_index (self->colliders, collider))->wets, wets, sizeof wets);
	else
		return;
	self->clings = TRUE;
	if (self->holds == NULL && self->backend == LRG_AIR_BACKEND_CPU)
	{
		self->holds = g_new0 (gfloat, self->nodes);
		self->at_edge = g_new0 (guint8, self->nodes);
	}
}

void
lrg_liquid_particles_set_open_sides (LrgLiquidParticles *self,
                                     LrgAirSides         sides)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	self->open = sides & LRG_AIR_SIDE_ALL;
}

void
lrg_liquid_particles_set_wind (LrgLiquidParticles *self,
                               LrgAirVelocityFunc  func,
                               gpointer            user_data,
                               GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	self->wind = func;
	self->wind_data = user_data;
	self->wind_destroy = destroy;
}

LrgPhysicsShape *
lrg_physics_shape_new_cup (gfloat radius,
                          gfloat height,
                          gfloat wall)
{
	const guint                staves = 24;
	const gfloat               middle = radius + 0.5f * wall;
	LrgPhysicsShape           *cup = lrg_physics_shape_new_compound ();
	g_autoptr(LrgPhysicsShape) bottom = lrg_physics_shape_new_cylinder (radius + wall, 0.5f * wall);
	g_autoptr(LrgPhysicsShape) stave = NULL;
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                     p[3] = { 0.0f, -0.5f * wall, 0.0f };
	guint                      i;

	/* flats that touch the circle inside, wide enough to close outside */
	stave = lrg_physics_shape_new_box (0.5f * wall, 0.5f * (height + wall),
	                                   (radius + wall) * tanf ((gfloat) (G_PI / staves)));
	lrg_physics_shape_compound_add_child (cup, bottom, p, NULL);
	p[1] = 0.5f * (height - wall);
	for (i = 0; i < staves; i++)
	{
		gfloat a = (gfloat) (2.0 * G_PI * i / staves);
		gfloat q[4];

		p[0] = middle * cosf (a);
		p[2] = middle * sinf (a);
		lrg_math3d_quat_from_axis_angle (up, -a, q);
		lrg_physics_shape_compound_add_child (cup, stave, p, q);
	}
	return cup;
}

/* Particles in a lattice of half cells, each somewhere in its eighth. */
static guint
add_region (LrgLiquidParticles *self,
            guint               liquid,
            const gfloat       *min,
            const gfloat       *max,
            const gfloat       *center,
            gfloat              radius,
            const gfloat       *velocity)
{
	const gfloat half = 0.5f * self->dx;
	gint         lo[3];
	gint         hi[3];
	guint        added = 0;
	gint         x;
	gint         y;
	gint         z;
	guint        k;

	self->unpressed = TRUE;
	for (k = 0; k < 3; k++)
	{
		lo[k] = liquid_cell (((gdouble) min[k] - self->origin[k]) / half, 0, self->n[k] * 2);
		hi[k] = liquid_cell (ceil (((gdouble) max[k] - self->origin[k]) / half), 0, self->n[k] * 2);
	}
	for (z = lo[2]; z < hi[2]; z++)
		for (y = lo[1]; y < hi[1]; y++)
			for (x = lo[0]; x < hi[0]; x++)
			{
				const gint c[3] = { x, y, z };
				gfloat     p[3];
				gfloat     m[3];
				gboolean   in = TRUE;

				/* the middle of the eighth decides, so that the volume is right */
				for (k = 0; k < 3; k++)
				{
					m[k] = self->origin[k] + ((gfloat) c[k] + 0.5f) * half;
					in = in && m[k] >= min[k] && m[k] < max[k];
					p[k] = m[k] + ((gfloat) g_rand_double (self->rand) - 0.5f) * 0.6f * half;
				}
				if (in && center != NULL)
				{
					gfloat d[3] = { m[0] - center[0], m[1] - center[1], m[2] - center[2] };

					in = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < radius * radius;
				}
				if (in && !is_hard (self, m) && !is_hard (self, p))
				{
					if (!add_particle (self, liquid, p, velocity, warmth_of_new (self, liquid), self->matter))
						return added;
					added++;
				}
			}
	return added;
}

guint
lrg_liquid_particles_add_box (LrgLiquidParticles *self,
                              guint               liquid,
                              const gfloat       *min,
                              const gfloat       *max,
                              const gfloat       *velocity)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	g_return_val_if_fail (liquid < self->n_liquids, 0);
	g_return_val_if_fail (min != NULL && max != NULL, 0);
	return add_region (self, liquid, min, max, NULL, 0.0f, velocity);
}

guint
lrg_liquid_particles_add_ball (LrgLiquidParticles *self,
                               guint               liquid,
                               const gfloat       *center,
                               gfloat              radius,
                               const gfloat       *velocity)
{
	gfloat min[3];
	gfloat max[3];
	guint  k;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	g_return_val_if_fail (liquid < self->n_liquids, 0);
	g_return_val_if_fail (center != NULL, 0);
	for (k = 0; k < 3; k++)
	{
		min[k] = center[k] - radius;
		max[k] = center[k] + radius;
	}
	return add_region (self, liquid, min, max, center, radius, velocity);
}

/* A jet that points nowhere, or comes from there, is shut. */
static void
aim (Jet          *jet,
     const gfloat *point,
     const gfloat *velocity)
{
	const gboolean good = liquid_is_finite3 (point) && liquid_is_finite3 (velocity);
	guint          k;

	for (k = 0; k < 3; k++)
	{
		if (good)
			jet->point[k] = point[k];
		jet->velocity[k] = good ? CLAMP (velocity[k], -0.5f * TOP_SPEED, 0.5f * TOP_SPEED) : 0.0f;
	}
}

gdouble
lrg_liquid_particles_add_drop (LrgLiquidParticles *self,
                               guint               liquid,
                               const gfloat       *center,
                               gdouble             volume,
                               const gfloat       *velocity)
{
	const gdouble one = lrg_liquid_particles_get_particle_volume (self);
	guint         n;
	guint         i;
	guint         done = 0;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0.0);
	g_return_val_if_fail (liquid < self->n_liquids, 0.0);
	g_return_val_if_fail (center != NULL, 0.0);
	if (!(volume >= one) || !liquid_is_finite3 (center))
		return 0.0;
	for (i = 0; i < 3; i++)
		if (center[i] <= self->origin[i] || center[i] >= self->origin[i] + (gfloat) self->n[i] * self->dx)
			return 0.0;
	n = MIN ((guint) MIN (volume / one, 1e6), room_left (self));
	for (i = 0; i < n; i++)
	{
		/* evenly in a ball: Fibonacci's way round, the third root outwards */
		const gfloat r = cbrtf ((gfloat) (0.75 * one * n / G_PI)) * cbrtf (((gfloat) i + 0.5f) / (gfloat) n);
		const gfloat z = 1.0f - 2.0f * fmodf (0.5f + (gfloat) i * 0.7548777f, 1.0f);
		const gfloat a = 2.3999632f * (gfloat) i;
		const gfloat s = sqrtf (MAX (1.0f - z * z, 0.0f));
		gfloat       x[3] = { center[0] + r * s * cosf (a), center[1] + r * z, center[2] + r * s * sinf (a) };
		guint        k;

		for (k = 0; k < 3; k++)
			x[k] = CLAMP (x[k], self->origin[k] + 1e-3f * self->dx, self->origin[k] + ((gfloat) self->n[k] - 1e-3f) * self->dx);
		if (!add_particle (self, liquid, x, velocity, warmth_of_new (self, liquid), self->matter))
			break;
		done++;
	}
	return done * one;
}

gdouble
lrg_liquid_particles_take (LrgLiquidParticles         *self,
                           const gfloat               *min,
                           const gfloat               *max,
                           gdouble                     dt,
                           LrgLiquidParticlesMeetFunc  func,
                           gpointer                    user_data)
{
	g_autofree Particle *copy = NULL;
	const Particle      *p;
	const gdouble        one = lrg_liquid_particles_get_particle_volume (self);
	guint                taken = 0;
	guint                i;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0.0);
	g_return_val_if_fail (min != NULL && max != NULL && func != NULL, 0.0);
	for (i = 0; i < 3; i++)
		if (max[i] < self->origin[i] || min[i] > self->origin[i] + (gfloat) self->n[i] * self->dx)
			return 0.0;
	if (self->count == 0)
		return 0.0;
	p = read_slots (self, &copy);
	for (i = 0; p != NULL && i < self->slots; i++)
	{
		const gfloat *x = p[i].a;
		const gfloat *v = p[i].b;
		const gfloat  t = (gfloat) dt;
		const gfloat  from[3] = { x[0] - v[0] * t, x[1] - v[1] * t, x[2] - v[2] * t };
		const guint32 slot = i;

		if (x[3] < 0.0f || MAX (x[0], from[0]) < min[0] || MIN (x[0], from[0]) > max[0] || MAX (x[1], from[1]) < min[1] ||
		    MIN (x[1], from[1]) > max[1] || MAX (x[2], from[2]) < min[2] || MIN (x[2], from[2]) > max[2])
			continue;
		if (!func (from, x, one, v, user_data))
			continue;
		if (self->backend == LRG_AIR_BACKEND_GPU)
		{
			const gfloat gone = -1.0f;

			lrg_gpu_buffer_write (self->buffers[BUFFER_PARTICLES], sizeof (Particle) * i + 3 * sizeof (gfloat), &gone, sizeof gone);
		}
		else
			self->p[i].a[3] = -1.0f;
		g_array_append_val (self->empty, slot);
		self->count--;
		taken++;
	}
	return taken * one;
}

guint
lrg_liquid_particles_add_jet (LrgLiquidParticles *self,
                              guint               liquid,
                              const gfloat       *point,
                              const gfloat       *velocity,
                              gfloat              radius)
{
	Jet jet;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	g_return_val_if_fail (liquid < self->n_liquids, 0);
	g_return_val_if_fail (point != NULL && velocity != NULL && radius > 0.0f, 0);
	memset (&jet, 0, sizeof jet);
	jet.liquid = liquid;
	jet.radius = isfinite (radius) ? MIN (radius, 1000.0f) : 0.0f;
	jet.temperature = warmth_of_new (self, liquid);
	memcpy (jet.matter, self->matter, sizeof jet.matter);
	aim (&jet, point, velocity);
	g_array_append_val (self->jets, jet);
	return self->jets->len - 1;
}

void
lrg_liquid_particles_set_jet (LrgLiquidParticles *self,
                              guint               jet,
                              const gfloat       *point,
                              const gfloat       *velocity)
{
	Jet *j;

	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (jet < self->jets->len);
	j = &g_array_index (self->jets, Jet, jet);
	{
		const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

		aim (j, point != NULL ? point : j->point, velocity != NULL ? velocity : none);
	}
}

void
lrg_liquid_particles_set_flow (LrgLiquidParticles *self,
                               LrgLiquidFlow      *flow,
                               gfloat              min_fall)
{
	g_return_if_fail (LRG_IS_LIQUID_PARTICLES (self));
	g_return_if_fail (flow == NULL || LRG_IS_LIQUID_FLOW (flow));
	if (self->flow != NULL)
		_lrg_liquid_flow_remove_taker (self->flow, self);
	g_set_object (&self->flow, flow);
	memset (self->flow_kind, 0, sizeof self->flow_kind);
	memset (self->flow_matter, 0, sizeof self->flow_matter);
	self->flow_warmth = 0.0;
	if (flow == NULL)
		return;
	self->flow_round = _lrg_liquid_flow_get_round (flow);
	_lrg_liquid_flow_add_taker (flow, on_spill, min_fall, self);
}

guint
lrg_liquid_particles_advance (LrgLiquidParticles *self,
                              gfloat              dt)
{
	const gint64 start = g_get_monotonic_time ();
	gfloat       speed;
	gfloat       drop;
	guint        most;
	guint        steps;
	guint        i;
	guint        k;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	if (!(dt > 0.0f) || !isfinite (dt))
		return 0;
	dt = MIN (dt, LONGEST * (gfloat) self->max_steps);
	self->live = self->paced && start - self->ended > HURRY;
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		hear_reports (self, FALSE);
		hear_sights (self);
	}
	if (is_behind (self))
	{
		self->late = MIN (self->late + dt, MOST_LATE);
		if (self->flow != NULL)
			self->flow_round = _lrg_liquid_flow_get_round (self->flow);
		self->ended = g_get_monotonic_time ();
		return 0;
	}
	dt += self->late;
	self->late = 0.0f;

	/* no further than a cell and a half in one step, by the fastest there is;
	 * the card's news of it is a few frames old */
	speed = MAX (self->fastest, self->thrown);
	drop = sqrtf (self->gravity[0] * self->gravity[0] + self->gravity[1] * self->gravity[1] + self->gravity[2] * self->gravity[2]);
	/* thin liquid may have been thrown up since; thick liquid falls at most, and
	 * goes on as it did in the last frame that is known: a thread that hangs
	 * gets no faster */
	speed += drop * dt * (self->backend == LRG_AIR_BACKEND_GPU && !self->thick ? 4.0f : 1.0f);
	if (self->backend == LRG_AIR_BACKEND_GPU && self->thick)
		speed += MIN (self->faster, drop * dt) * (gfloat) g_queue_get_length (&self->reports);
	for (i = 0; i < self->jets->len; i++)
	{
		const Jet *jet = &g_array_index (self->jets, Jet, i);

		speed = MAX (speed, sqrtf (jet->velocity[0] * jet->velocity[0] + jet->velocity[1] * jet->velocity[1] +
		                           jet->velocity[2] * jet->velocity[2]) + drop * dt);
	}
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *c = g_ptr_array_index (self->colliders, i);
		gfloat    d = 0.0f;

		for (k = 0; k < 3; k++)
			d += (c->to[k] - c->from[k]) * (c->to[k] - c->from[k]);
		/* put somewhere else, not moved there: it shoves nothing */
		if (d > TOP_SHOVE * dt * TOP_SHOVE * dt)
		{
			memcpy (c->from, c->to, sizeof c->from);
			continue;
		}
		speed = MAX (speed, sqrtf (d) / dt);
	}
	self->speed = speed;
	/* as many as there may be, and fewer when the card is behind */
	most = MAX (self->max_steps >> self->strain, MIN (self->max_steps, 2u));
	steps = (guint) CLAMP (ceil (speed * dt / (COURANT * self->dx)), 1.0, (gdouble) most);
	{
		/* where ripples keep up with it, liquid must not run over most of a
		 * cell in a step, or drops that drift shake and lose their speed */
		const gfloat ripple = self->dx < 0.02f ? sqrtf (self->liquids[0]->surface_tension / (self->liquids[0]->density * self->dx)) : 0.0f;
		const gfloat need = MAX (dt / most_dt (self, SWING), MIN (speed, ripple) * dt / (0.6f * self->dx));

		steps = CLAMP (steps, (guint) MIN (ceilf (need), (gfloat) most), most);
	}
	if (self->mix != NULL)
		steps = CLAMP (steps, (guint) MIN (ceilf (dt / _lrg_liquid_mix_get_most_dt (self->mix)), (gfloat) most), most);
	if (self->flow != NULL)
	{
		self->flow_round = _lrg_liquid_flow_get_round (self->flow);
		look_at_flow (self);
	}
	if (self->watched)
		look_at_columns (self);
	if (self->wind != NULL)
		look_at_wind (self);
	if (self->backend == LRG_AIR_BACKEND_GPU && (self->flow != NULL || self->watched || self->wind != NULL))
		lrg_gpu_buffer_write (self->buffers[BUFFER_GROUND], 0, self->ground,
		                      sizeof (gfloat) * 4 * (gsize) (self->n[0] * self->n[2] + PLACES * PLACES * PLACES));
	/* the processor knows after one advance, the card tells later */
	if (self->thrown_for == 0 || self->backend == LRG_AIR_BACKEND_CPU)
		self->thrown = 0.0f;
	else
		self->thrown_for--;
	for (i = 0; i < steps; i++)
	{
		const gfloat h = dt / (gfloat) steps;

		place_parts (self, (gfloat) (i + 1) / (gfloat) steps, dt);
		run_jets (self, h);
		if (self->backend == LRG_AIR_BACKEND_GPU)
			send_fresh (self);
		if (self->count == 0)
			continue;
		if (self->backend == LRG_AIR_BACKEND_GPU)
			step_gpu (self, h);
		else
		{
			step_cpu (self, h);
			if (self->flow != NULL || self->open != LRG_AIR_SIDE_NONE)
				take_back_cpu (self);
			if (self->watched && self->n_parts > 0)
				count_shoves_cpu (self);
		}
	}
	if (self->slots > 0)
		look (self);
	if (self->backend == LRG_AIR_BACKEND_GPU && self->slots > 0)
	{
		LrgGpuReadback *readback;
		const gint32    zero[GONE_HEAD / 4] = { 0 };

		readback = lrg_gpu_buffer_read_later (self->buffers[BUFFER_GONE], 0,
		                                      self->flow != NULL || self->open != LRG_AIR_SIDE_NONE ? GONE_HEAD + 32 * GONE_ROOM
		                                                                                            : GONE_HEAD);
		if (readback != NULL)
		{
			Report *report = g_new0 (Report, 1);

			report->readback = readback;
			memcpy (report->owner, self->owner, sizeof report->owner);
			for (i = self->n_parts; i < MAX_PARTS; i++)
				report->owner[i] = 0;
			g_queue_push_tail (&self->reports, report);
		}
		lrg_gpu_buffer_write (self->buffers[BUFFER_GONE], 0, zero, sizeof zero);
		/* the end of a frame sends it off too, and drivers that work on a thread of
		 * their own make this one wait until they have read all of it */
		if (!self->live)
			lrg_gpu_compute_flush (self->compute);
	}
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *c = g_ptr_array_index (self->colliders, i);

		memcpy (c->from, c->to, sizeof c->from);
	}
	place_parts (self, 1.0f, dt);
	self->ended = g_get_monotonic_time ();
	self->takes += 0.1 * ((gdouble) (self->ended - start) * 1e-3 - self->takes);
	return steps;
}

gfloat
lrg_liquid_particles_get_pressure (LrgLiquidParticles *self,
                                   const gfloat       *point)
{
	gfloat p = 0.0f;
	gint   c[3];
	gint   i;
	guint  k;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0.0f);
	g_return_val_if_fail (point != NULL, 0.0f);
	for (k = 0; k < 3; k++)
	{
		const gfloat x = (point[k] - self->origin[k]) / self->dx;

		if (!(x >= 0.0f && x < (gfloat) self->n[k]))
			return 0.0f;
		c[k] = (gint) x;
	}
	if (self->slots == 0 || self->last_dt <= 0.0f)
		return 0.0f;
	i = at (self, c[0], c[1], c[2]);
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_TRANSFER);
		if (!lrg_gpu_buffer_read (self->buffers[BUFFER_PRESSURE], sizeof (gfloat) * (gsize) i, sizeof p, &p))
			return 0.0f;
	}
	else if (self->cell[i * 4 + 2] == 2.0f)
		p = self->cell[i * 4];
	/* kept as the speed it gives over a cell in a step */
	return p * self->liquids[0]->density * self->dx / self->last_dt;
}

guint
lrg_liquid_particles_get_count (LrgLiquidParticles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0);
	return self->count;
}

gdouble
lrg_liquid_particles_get_particle_volume (LrgLiquidParticles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0.0);
	return (gdouble) self->dx * self->dx * self->dx / PER_CELL;
}

const gfloat *
lrg_liquid_particles_read (LrgLiquidParticles *self,
                           guint              *out_n)
{
	g_autofree Particle *copy = NULL;
	const Particle      *p;
	guint                i;

	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	g_array_set_size (self->readout, 0);
	p = read_slots (self, &copy);
	for (i = 0; p != NULL && i < self->slots; i++)
	{
		if (p[i].a[3] < 0.0f)
			continue;
		g_array_append_vals (self->readout, p[i].a, 4);
		g_array_append_vals (self->readout, p[i].b, 4);
	}
	*out_n = self->readout->len;
	return (const gfloat *) (gpointer) self->readout->data;
}

LrgGpuBuffer *
lrg_liquid_particles_get_buffer (LrgLiquidParticles *self,
                                 guint              *out_slots)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	if (out_slots != NULL)
		*out_slots = self->slots;
	return self->backend == LRG_AIR_BACKEND_GPU ? self->buffers[BUFFER_PARTICLES] : NULL;
}

gfloat
lrg_liquid_particles_get_cell_size (LrgLiquidParticles *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), 0.0f);
	return self->dx;
}

/* ==========================================================================
 * As a mesh
 * ========================================================================== */

typedef struct
{
	const gfloat *p;           /* 8 floats each */
	gint          kind;
	gfloat        cell;
	gfloat        min[3];
	gint          n[3];
	guint32      *first;
	guint32      *order;
} Skin;

/* Zhu and Bridson's surface: the distance to the middle of the particles
 * nearby, less a radius. */
static gfloat
skin_distance (const gfloat *x,
               gpointer      data)
{
	const Skin  *s = data;
	const gfloat reach = 2.0f * s->cell;
	gint         c[3];
	gfloat       sum = 0.0f;
	gfloat       mean[3] = { 0.0f, 0.0f, 0.0f };
	gint         i;
	gint         j;
	gint         k;
	guint        a;

	for (a = 0; a < 3; a++)
		c[a] = (gint) floorf ((x[a] - s->min[a]) / reach);
	for (k = MAX (c[2] - 1, 0); k <= MIN (c[2] + 1, s->n[2] - 1); k++)
		for (j = MAX (c[1] - 1, 0); j <= MIN (c[1] + 1, s->n[1] - 1); j++)
			for (i = MAX (c[0] - 1, 0); i <= MIN (c[0] + 1, s->n[0] - 1); i++)
			{
				const gint b = i + s->n[0] * (j + s->n[1] * k);
				guint32    e;

				for (e = s->first[b]; e < s->first[b + 1]; e++)
				{
					const gfloat *q = &s->p[s->order[e] * 8];
					gfloat        d2 = (x[0] - q[0]) * (x[0] - q[0]) + (x[1] - q[1]) * (x[1] - q[1]) + (x[2] - q[2]) * (x[2] - q[2]);
					gfloat        w = 1.0f - d2 / (reach * reach);

					if (w <= 0.0f)
						continue;
					w = w * w * w;
					sum += w;
					for (a = 0; a < 3; a++)
						mean[a] += w * q[a];
				}
			}
	if (sum <= 0.0f)
		return s->cell;
	for (a = 0; a < 3; a++)
		mean[a] = x[a] - mean[a] / sum;
	return sqrtf (mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]) - 0.45f * s->cell;
}

/* Of the liquids whose bit is set in @which. */
static LrgMeshData *
create_mesh (LrgLiquidParticles *self,
             guint               which)
{
	g_autoptr(LrgSdfMesher) mesher = NULL;
	Skin                    skin;
	LrgMeshData            *mesh;
	const gfloat           *p;
	gfloat                  min[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat                  max[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint                   n;
	guint                   used = 0;
	guint                   i;
	guint                   k;

	p = lrg_liquid_particles_read (self, &n);
	n /= 8;
	for (i = 0; i < n; i++)
	{
		if (!(which & (1u << (guint) p[i * 8 + 3])))
			continue;
		used++;
		for (k = 0; k < 3; k++)
		{
			min[k] = MIN (min[k], p[i * 8 + k]);
			max[k] = MAX (max[k], p[i * 8 + k]);
		}
	}
	if (used == 0)
		return NULL;
	memset (&skin, 0, sizeof skin);
	skin.p = p;
	skin.cell = self->dx;
	for (k = 0; k < 3; k++)
	{
		min[k] -= 1.5f * self->dx;
		max[k] += 1.5f * self->dx;
		skin.min[k] = min[k];
		skin.n[k] = (gint) ((max[k] - min[k]) / (2.0f * self->dx)) + 1;
	}
	skin.first = g_new0 (guint32, (gsize) (skin.n[0] * skin.n[1] * skin.n[2]) + 2);
	skin.order = g_new (guint32, used);
#define BIN(i) ((gint) ((p[(i) * 8] - min[0]) / (2.0f * self->dx)) + skin.n[0] * ((gint) ((p[(i) * 8 + 1] - min[1]) / (2.0f * self->dx)) + skin.n[1] * (gint) ((p[(i) * 8 + 2] - min[2]) / (2.0f * self->dx))))
	for (i = 0; i < n; i++)
		if (which & (1u << (guint) p[i * 8 + 3]))
			skin.first[BIN (i) + 2]++;
	for (i = 2; i < (guint) (skin.n[0] * skin.n[1] * skin.n[2]) + 2; i++)
		skin.first[i] += skin.first[i - 1];
	for (i = 0; i < n; i++)
		if (which & (1u << (guint) p[i * 8 + 3]))
			skin.order[skin.first[BIN (i) + 1]++] = i;
#undef BIN
	mesher = lrg_sdf_mesher_new ();
	lrg_sdf_mesher_set_bounds (mesher, min, max);
	lrg_sdf_mesher_set_cell_size (mesher, 0.6f * self->dx);
	lrg_sdf_mesher_set_lipschitz (mesher, 4.0f);
	mesh = lrg_sdf_mesher_build (mesher, skin_distance, &skin, NULL);
	g_free (skin.first);
	g_free (skin.order);
	if (mesh != NULL)
	{
		/* the grain of the particles goes, the volume stays */
		(void) lrg_mesh_data_smooth_taubin (mesh, 12, 0.5f, 0.53f, NULL, NULL);
		lrg_mesh_data_set_smooth (mesh, TRUE);
	}
	return mesh;
}

LrgMeshData *
lrg_liquid_particles_create_mesh (LrgLiquidParticles *self,
                                  gint                liquid)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (self), NULL);
	g_return_val_if_fail (liquid < LRG_LIQUID_PARTICLES_MAX_LIQUIDS, NULL);
	return create_mesh (self, liquid < 0 ? G_MAXUINT : 1u << liquid);
}

LrgMeshData *
_lrg_liquid_particles_create_body (LrgLiquidParticles *self,
                                   guint               liquid)
{
	LrgMeshData  *mesh;
	const gfloat *at;
	gsize         n = 0;
	guint         which = 0;
	guint         i;

	for (i = 0; i < self->n_liquids; i++)
		if (lrg_liquid_mixes_with (self->liquids[i], self->liquids[liquid]))
			which |= 1u << i;
	mesh = create_mesh (self, which);
	at = mesh != NULL ? lrg_mesh_data_get_positions (mesh, &n) : NULL;
	/* what lies on the floor of the box goes a little into it: with air
	 * between, the floor would be a mirror from inside */
	if (at != NULL && !(self->open & LRG_AIR_SIDE_Y_MIN))
	{
		g_autofree gfloat *moved = g_memdup2 (at, n * sizeof (gfloat));
		gsize              v;

		for (v = 1; v < n; v += 3)
			if (moved[v] < self->origin[1] + self->dx)
				moved[v] = self->origin[1] - 0.05f * self->dx;
		(void) lrg_mesh_data_set_positions (mesh, moved, n);
		lrg_mesh_data_set_smooth (mesh, TRUE);
	}
	return mesh;
}
