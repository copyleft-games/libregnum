/* lrg-groom-motion.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Guides are single hairs of their true thickness, weight and stiffness that rub on each
 * other (lrg-groom-solve.c).  What is handed on to the other strands is how far a guide is
 * from where it was combed, and how it turned: a lock goes along as it is, with its curls.
 * At rest nothing is added, and nothing changes when somebody comes near.
 */

#include "config.h"

#include "lrg-groom-private.h"
#include "lrg-groom-live-private.h"
#include "lrg-groom-motion-private.h"
#include "lrg-groom-near-private.h"
#include "lrg-groom-solve-private.h"
#include "../core/lrg-math3d.h"
#include "../soft/lrg-soft-thing.h"
#include "../substance/lrg-stuff.h"
#include "../substance/lrg-substance.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"

#define PART    "strands"
#define FEWEST  (5u)      /* nodes of a guide */
#define MOST    (15u)
#define PIECE   (0.028f)  /* m from node to node, about */
#define FIELD   (64u)     /* cells of the distance field along its longest side */
#define ABOVE_GUIDES (0.004f)  /* m over things: hairs lie round a guide */
#define FLAT    (2.0f)    /* m: a ball this large is flat enough for hair */
#define WATER   (998.0)
#define WATER_THICK (1.0e-3)   /* Pa s */
#define AIR_THICK   (1.8e-5)
/* A mass of hair pressed to the share f of its room pushes back with K E f^3 (van Wyk): so
 * for ponytails, Goldstein, Warren and Ball, Phys. Rev. Lett. 108 (2012) 078101 */
#define WYK     (1.0e-5)
#define STILL   (0.03f)   /* m/s of all hair of one that is left alone, the mean */
/* the shader has the same four */
#define LONG        (0.08f)   /* m, at least so round is what followers see of a rope (a guess) */
/* GLib is built without the thread sanitizer, which does not see the locks in its pool: these
 * say where one thread is done with a motion and another goes on.  Nothing in other builds. */
#ifdef __SANITIZE_THREAD__
#include <sanitizer/tsan_interface.h>
#define HANDS_OVER(it) __tsan_release (it)
#define TAKES_OVER(it) __tsan_acquire (it)
#else
#define HANDS_OVER(it) ((void) (it))
#define TAKES_OVER(it) ((void) (it))
#endif

#define PARTS_FROM  (0.08f)   /* m that two guides went differently from which on they part a lock */
#define PARTS_TO    (0.20f)
#define COUNTS_FROM (0.050f)  /* m from a guide up to which it speaks for others of what it touches */
#define COUNTS_TO   (0.09f)
#define TIE_REACH (0.045f) /* m from the tie at which a hair is in it */
#define SWAYS   (0.10f)   /* m/s of the head of somebody who stands still */
#define HELD_ALL (0.018f)   /* m beside what is worn, up to which hair is held as under it: the edge is there */
#define HELD_TO  (0.055f)   /* and up to which it is held a little */
#define LOOKS   (4u)      /* steps after which hair that rests looks round */
#define AWAKE   (25u)     /* steps in which nothing moved until it is left as it is */

typedef enum
{
	K_WIND,
	K_FRICTION,
	K_FRICTION_WET,
	K_PRESSED,
	K_RUBS,
	K_GRIP,
	K_TAKES,
	K_SUBSTEPS,
	K_COMB,
	K_HOLDS,
	K_ROOTS,
	K_ROUND,
	N_K
} StrandK;

static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      value;
	gdouble      low;
	gdouble      high;
	const gchar *meaning;
} constants[N_K] = {
	{ "wind-reaches", "1", 0.5, 0.0, 1e6, "how much of its skin a coat shows the wind; that divided by all the shadows of its hairs is what one of them feels, as they stand behind each other (a guess)" },
	{ "friction", "1", 0.15, 0.0, 10.0, "of hair on hair, dry: washed hair, sliding the easy way (Schwartz and Knowles, J. Soc. Cosmet. Chem. 14 (1963) 455, table I)" },
	{ "friction-wet", "1", 0.34, 0.0, 10.0, "the same under water (there)" },
	{ "pressed", "m2/s2", 0.03, 0.0, 1000.0, "what presses hairs of a lock together, by their density in it: as 3 mm of hair would that lie on them (fitted with rubs); by it hair fills 3 % of its room" },
	{ "rubs", "m2/s", 0.021, 0.0, 10.0, "how much more hair rubs on hair the faster it slides, by its density; fitted: with it a free tress of 18 cm loses as much from swing to swing as was measured, a logarithmic decrement of 1.06 (J. Cosmet. Sci. 69 (2018) 335, fig. 7)" },
	{ "grip", "1", 0.3, 0.0, 10.0, "friction of hair on the skin it grew on (a guess)" },
	{ "takes-along", "1", 3.0, 0.0, 100.0, "water that goes along with a hair under water, by the room it takes itself; 1 for one alone (a guess)" },
	{ "substeps", "1", 8.0, 1.0, 32.0, "parts of a step; with fewer hair gets softer in its bends and lighter on its feet" },
	{ "comb-holds", "1", 1.0, 0.0, 1.0, "how much of its weight a coat at rest carries itself, so that it looks as it was grown: hair lies on hair; 0: it hangs on its roots alone" },
	{ "comes-back", "1", 0.0, 0.0, 10.0, "how hard hair without a product is drawn back to how it was combed, by its weight (a guess)" },
	{ "roots-hold", "1", 6.0, 0.0, 50.0, "the same at the root alone, over 7 cm: hairs stand beside each other there and all grow one way (how hard is a guess)" },
	{ "goes-round", "1", 1.0, 0.0, 1.0, "how much what blows goes round the skin, as it does round a ball, and is slow behind it (how slow is a guess); 0: it blows through" }
};

/* what somebody put near by hand */
typedef struct
{
	LrgPhysicsShape *shape;
	gfloat           before[16];
	gfloat           now[16];
} Collider;

/* on which side of a thing each place of the hair is */
typedef struct
{
	guint   n;
	guint   stamp;
	guint32 mark[];
} Marks;

struct _LrgGroomMotion
{
	GObject         parent_instance;
	LrgGroomCoat   *coat;
	guint           layer;
	guint           n;            /* guides */
	guint           m;            /* nodes of each */
	guint           n_strands;
	gdouble         radius;
	gdouble         density;      /* of the fibre */
	gdouble         stiffness;    /* Pa */
	gdouble         room;         /* m: see get_room () */
	gdouble         hold;         /* what a product does, by its weight */
	gdouble         per_guide;    /* hairs a guide stands for */
	gdouble         apart;        /* m between guides */
	gfloat          longest;
	gdouble         shadows;      /* m2 of hair on a m2 of skin, seen from the side */
	gdouble         k[N_K];

	LrgSoftWorld   *world;
	LrgSoftRods    *rods;
	guint          *strand;       /* number of each guide in the rods */
	gboolean        rods_asked;   /* somebody looks at them */
	guint           n_rods;       /* when last looked at: somebody may cut */
	GroomSolve     *solve;
	GroomSpots      spots;
	gfloat         *combed;       /* 3 a node, as it was grown, in the space of the skin */
	GroomField3     worn;         /* how far each place is from what is on the head, on the grid of @field */
	gfloat         *rests;        /* the same where the guides come to rest */
	gfloat         *shifts;       /* 4 a node */
	gfloat         *carry;        /* what those that follow need, rows of nodes: see get_carry () */
	gboolean        touches;      /* something is near enough for those */
	guint8         *guides;       /* 4 a strand */
	gfloat         *weights;

	gboolean        settled;
	gfloat          matrix[16];

	GArray         *colliders;    /* Collider */
	GroomField3     field;
	gfloat          thick;        /* m, how deep the skin is at its deepest */
	LrgSoftAirFunc  blows;        /* somebody else's, nullable */
	gpointer        blows_data;
	GDestroyNotify  blows_destroy;
	gfloat          inverse[16];  /* of the matrix, for this step */

	LrgCoatWater   *water;
	guint          *cell;         /* of the water, by guide */
	gfloat          wind[3];
	gdouble         bath;
	gfloat          flow[3];
	gboolean        under;        /* most of it, in the last step */

	guint           looked;       /* how often it looked round */
	guint           stamp;        /* another one after each step that moved something */
	gdouble         took;
	gboolean        is_far;       /* half the parts of a step do */
	guint           thin;         /* only one guide in this many is worked out */
	guint           thin_now;     /* the same for the step that is worked on: the other may change meanwhile */
	guint           solid;        /* counts how often the field of the skin or of what is worn was made */
	guint           thinned;      /* and how many the solver knows of */
	GArray         *laters;       /* Later */
	gboolean        moving;       /* something that is near moved beside the head, in the last look */
	gfloat         *lay;          /* by place: how deep it lay when it fell asleep */
	gfloat          fell[16];     /* the matrix then */
	gfloat         *shown;        /* the carry of the last step that is done */
	gboolean        shown_touches;
	guint           shown_stamp;
	gboolean        asleep;
	guint           dozed;
	guint           skipped;

	/* a step that is worked out elsewhere */
	gboolean        apart_from;   /* they are */
	gboolean        working;
	gboolean        fresh;        /* it is there and nobody has looked at it */
	gboolean        done;         /* under @lock */
	GMutex          lock;
	GCond           is_done;
	GroomFrame      coming;
	GroomLaws       laws;
	gfloat          dt;
	gdouble         worked;       /* ms */
	GHashTable     *marks;        /* thing -> Marks */
	GroomNearFunc   near;         /* nullable */
	gpointer        near_data;
	GroomWatchFunc  watch;        /* nullable */
	gpointer        watch_data;
};

G_DEFINE_FINAL_TYPE (LrgGroomMotion, lrg_groom_motion, G_TYPE_OBJECT)

void
_lrg_groom_motion_know (void)
{
	guint i;

	lrg_substance_part_register (PART, "hair, manes and tails near by swing: a few strands are worked out as what they are made of, the others follow");
	for (i = 0; i < N_K; i++)
		lrg_substance_part_register_setting (PART, constants[i].name, constants[i].unit, constants[i].value, constants[i].meaning);
}

/* ==========================================================================
 * How far it is to the skin
 * ========================================================================== */

typedef struct
{
	GroomField3    *field;
	LrgMeshSurface *surface;
	const guint8   *rims;     /* by triangle: which of its edges (0-1, 1-2, 2-0) belong to it alone, as bits */
} FieldJob;

static guint64
name_place (const gfloat *p)
{
	const gint64 a = (gint64) floorf (p[0] * 1e4f + 0.5f), b = (gint64) floorf (p[1] * 1e4f + 0.5f), c = (gint64) floorf (p[2] * 1e4f + 0.5f);

	return ((guint64) (a & 0x1fffff) << 42) | ((guint64) (b & 0x1fffff) << 21) | (guint64) (c & 0x1fffff);
}

/* The edges where a skin is open, as a head is at the neck; corners that are one place are one. */
static guint8 *
find_rims (const LrgMeshData *skin)
{
	const gfloat          *p = lrg_mesh_data_get_positions (skin, NULL);
	const guint            n = lrg_mesh_data_get_n_vertices (skin);
	gsize                  n_t, f;
	const guint32         *t = lrg_mesh_data_get_indices (skin, &n_t);
	g_autoptr(GHashTable)  places = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GHashTable)  edges = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autofree guint      *one = g_new (guint, MAX (n, 1u));
	guint8                *rims = g_new0 (guint8, n_t / 3 + 1);
	guint                  v, k, turn;

	for (v = 0; v < n; v++)
	{
		const guint64 name = name_place (p + (gsize) v * 3);
		const guint   known = GPOINTER_TO_UINT (g_hash_table_lookup (places, &name));

		one[v] = known > 0 ? known - 1 : v;
		if (known == 0)
			g_hash_table_insert (places, g_memdup2 (&name, sizeof name), GUINT_TO_POINTER (v + 1));
	}
	for (turn = 0; turn < 2; turn++)
		for (f = 0; f + 2 < n_t; f += 3)
			for (k = 0; k < 3; k++)
			{
				const guint   a = one[t[f + k]], b = one[t[f + (k + 1) % 3]];
				const guint64 name = ((guint64) MIN (a, b) << 32) | MAX (a, b);
				const guint   many = GPOINTER_TO_UINT (g_hash_table_lookup (edges, &name));

				if (turn == 0)
					g_hash_table_insert (edges, g_memdup2 (&name, sizeof name), GUINT_TO_POINTER (many + 1));
				else if (many == 1 && a != b)
					rims[f / 3] |= (guint8) (1u << k);
			}
	return rims;
}

static void
field_range (guint    first,
             guint    end,
             gpointer data)
{
	const FieldJob *job = (const FieldJob *) data;
	GroomField3    *f = job->field;
	guint           x, y, z;

	for (z = first; z < end; z++)
		for (y = 0; y < f->n[1]; y++)
			for (x = 0; x < f->n[0]; x++)
			{
				gfloat       *out = f->data + 4 * (((gsize) z * f->n[1] + y) * f->n[0] + x);
				const gfloat  p[3] = { f->low[0] + (gfloat) x * f->cell, f->low[1] + (gfloat) y * f->cell, f->low[2] + (gfloat) z * f->cell };
				LrgMeshPoint  at;
				GroomV3       d;
				gfloat        l;

				if (!lrg_mesh_surface_closest_point (job->surface, p, G_MAXFLOAT, &at))
					continue;
				d = gv_sub (gv_load (p), gv_load (at.position));
				l = gv_len (d);
				/* beyond the edge of an open skin nothing is within */
				if (job->rims[at.triangle] != 0 && ((at.v < 1e-3f && (job->rims[at.triangle] & 1u) != 0) || (at.u + at.v > 0.999f && (job->rims[at.triangle] & 2u) != 0) ||
				                                    (at.u < 1e-3f && (job->rims[at.triangle] & 4u) != 0)))
				{
					gv_store (out, gv_unit_or (d, gv_load (at.normal)));
					out[3] = l;
					continue;
				}
				if (gv_dot (d, gv_load (at.normal)) < 0.0f)
				{
					l = -l;
					d = gv_scale (d, -1.0f);
				}
				gv_store (out, fabsf (l) > 0.1f * f->cell ? gv_unit_or (d, gv_load (at.normal)) : gv_load (at.normal));
				out[3] = l;
			}
}

static void
field_clear (GroomField3 *f)
{
	g_clear_pointer (&f->data, g_free);
	memset (f, 0, sizeof *f);
}

static void
field_make (GroomField3       *f,
            const LrgMeshData *skin,
            gfloat             beside)      /* m round it that are of interest as well */
{
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autofree guint8        *rims = NULL;
	gfloat                    lo[3], hi[3], side = 0.0f;
	FieldJob                  job;
	guint                     k;

	field_clear (f);
	if (!lrg_mesh_data_get_bounds (skin, lo, hi))
		return;
	surface = lrg_mesh_surface_new (skin, NULL, NULL);
	if (surface == NULL)
		return;
	for (k = 0; k < 3; k++)
	{
		lo[k] -= beside;
		hi[k] += beside;
	}
	for (k = 0; k < 3; k++)
		side = MAX (side, hi[k] - lo[k]);
	f->cell = MAX (side, 1e-4f) / (gfloat) (FIELD - 4);
	for (k = 0; k < 3; k++)
	{
		f->low[k] = lo[k] - 2.0f * f->cell;
		f->n[k] = CLAMP ((guint) ceilf ((hi[k] - lo[k]) / f->cell) + 5, 6, FIELD + 2);
	}
	f->data = g_new0 (gfloat, (gsize) f->n[0] * f->n[1] * f->n[2] * 4);
	job.field = f;
	job.surface = surface;
	rims = find_rims (skin);
	job.rims = rims;
	_lrg_groom_parallel (f->n[2], 2, field_range, &job);
}

static void finish     (LrgGroomMotion *self);
static void place_rods (LrgGroomMotion *self);

typedef struct
{
	GroomLaterFunc run;
	gpointer       data;
	GDestroyNotify free_data;
} Later;

void
_lrg_groom_motion_later (LrgGroomMotion *self,
                         GroomLaterFunc  run,
                         gpointer        data,
                         GDestroyNotify  free_data)
{
	Later one = { run, data, free_data };

	g_array_append_val (self->laters, one);
}

static void
drop_laters (LrgGroomMotion *self)
{
	guint i;

	for (i = 0; i < self->laters->len; i++)
	{
		const Later *one = &g_array_index (self->laters, Later, i);

		if (one->free_data != NULL)
			one->free_data (one->data);
	}
	g_array_set_size (self->laters, 0);
}

static gboolean
is_old_mark (gpointer thing,
             gpointer marks,
             gpointer data)
{
	(void) thing;
	return ((const Marks *) marks)->stamp + 1u < ((const LrgGroomMotion *) data)->looked;
}

gpointer
_lrg_groom_motion_get_marks (LrgGroomMotion *self,
                             gpointer        thing,
                             guint           n)
{
	Marks *it = (Marks *) g_hash_table_lookup (self->marks, thing);

	if (it == NULL || it->n != n || it->stamp + 1u < self->looked)
	{
		/* what has not been near for two looks goes, as this comes */
		g_hash_table_foreach_remove (self->marks, is_old_mark, self);
		it = (Marks *) g_malloc0 (sizeof (Marks) + n);
		it->n = n;
		g_hash_table_insert (self->marks, thing, it);
	}
	it->stamp = self->looked;
	return it->mark;
}

const gfloat *
_lrg_groom_motion_get_rests (LrgGroomMotion *self,
                             guint          *n_guides,
                             guint          *n_nodes)
{
	finish (self);
	*n_guides = self->n;
	*n_nodes = self->m;
	return self->settled ? self->rests : NULL;
}

const GroomField3 *
_lrg_groom_motion_get_field (LrgGroomMotion *self)
{
	return &self->field;
}

/* ==========================================================================
 * Guides
 * ========================================================================== */

typedef struct
{
	LrgGroomMotion       *self;
	const GroomCoatLayer *layer;
} FollowJob;

/* Who follows whom: the guides whose roots are near and that lie the same way, so that
 * hair on one side of a parting does not follow the other. */
static void
follow_range (guint    first,
              guint    end,
              gpointer data)
{
	const FollowJob      *job = (const FollowJob *) data;
	const GroomCoatLayer *l = job->layer;
	LrgGroomMotion       *self = job->self;
	guint                 i, k, j;

	for (i = first; i < end; i++)
	{
		/* a lock goes as one, by those round the hair that leads it */
		const guint        lead = l->strands[i].lay.z > 0.0f && l->kind != LRG_GROOM_KIND_FEATHERS ? MIN ((guint) l->strands[i].lay.z - 1u, l->n_strands - 1u) : i;
		const GroomStrand *s = &l->strands[lead];
		const GroomV3     *line = l->points + (gsize) lead * l->n_points;
		const GroomV3      half = gv_sub (line[l->n_points / 2], line[0]);
		gfloat             best[4] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
		guint8            *who = self->guides + (gsize) i * 4;
		gfloat            *much = self->weights + (gsize) i * 4;
		gfloat             sum = 0.0f;

		for (k = 0; k < self->n; k++)
		{
			const GroomStrand *o = &l->strands[k];
			const GroomV3     *other = l->points + (gsize) k * l->n_points;
			const GroomV3      d = gv_sub (o->root, s->root), e = gv_sub (gv_sub (other[l->n_points / 2], other[0]), half);
			gfloat             a = gv_dot (d, d) + 0.5f * gv_dot (e, e);

			if (gv_dot (o->normal, s->normal) < 0.0f)
				a *= 16.0f;
			for (j = 0; j < 4; j++)
				if (a < best[j])
				{
					memmove (best + j + 1, best + j, (3 - j) * sizeof *best);
					memmove (who + j + 1, who + j, 3 - j);
					best[j] = a;
					who[j] = (guint8) k;
					break;
				}
		}
		for (j = 0; j < 4; j++)
		{
			/* the fourth fades to nothing where a fifth would take its place */
			much[j] = best[j] < G_MAXFLOAT ? 1.0f / (best[j] + 1e-9f) : 0.0f;
			if (j > 0 && best[3] < G_MAXFLOAT)
				much[j] = MAX (much[j] - 0.8f / (best[3] + 1e-9f), 0.0f);
			sum += much[j];
			if (best[j] == G_MAXFLOAT)
				who[j] = who[0];
		}
		for (j = 0; j < 4; j++)
			much[j] /= sum;
	}
}

static void work_in_pool (gpointer motion, gpointer data);

static void
collider_clear (gpointer data)
{
	g_object_unref (((Collider *) data)->shape);
}

static void
lrg_groom_motion_dispose (GObject *object)
{
	LrgGroomMotion *self = LRG_GROOM_MOTION (object);

	if (self->rods != NULL)
		finish (self);
	if (self->world != NULL && self->rods != NULL)
		(void) lrg_soft_world_remove (self->world, LRG_SOFT_THING (self->rods));
	if (self->blows_destroy != NULL)
		self->blows_destroy (self->blows_data);
	self->blows = NULL;
	self->blows_destroy = NULL;
	_lrg_groom_near_enter (self, NULL);
	g_array_set_size (self->colliders, 0);
	g_clear_object (&self->rods);
	g_clear_object (&self->world);
	g_clear_object (&self->water);
	g_clear_object (&self->coat);
	G_OBJECT_CLASS (lrg_groom_motion_parent_class)->dispose (object);
}

static void
lrg_groom_motion_finalize (GObject *object)
{
	LrgGroomMotion *self = LRG_GROOM_MOTION (object);

	g_array_unref (self->colliders);
	g_hash_table_unref (self->marks);
	field_clear (&self->field);
	field_clear (&self->worn);
	g_free (self->strand);
	g_free (self->combed);
	g_free (self->rests);
	g_free (self->shifts);
	g_free (self->guides);
	g_free (self->weights);
	g_free (self->cell);
	g_free (self->carry);
	g_free (self->shown);
	g_free (self->lay);
	if (self->laters != NULL)
		drop_laters (self);
	g_clear_pointer (&self->laters, g_array_unref);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->is_done);
	_lrg_groom_solve_free (self->solve);
	_lrg_groom_spots_clear (&self->spots);
	G_OBJECT_CLASS (lrg_groom_motion_parent_class)->finalize (object);
}

static void
lrg_groom_motion_class_init (LrgGroomMotionClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_groom_motion_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_groom_motion_finalize;
}

static void
lrg_groom_motion_init (LrgGroomMotion *self)
{
	guint i;

	for (i = 0; i < N_K; i++)
		self->k[i] = constants[i].value;
	self->colliders = g_array_new (FALSE, FALSE, sizeof (Collider));
	g_array_set_clear_func (self->colliders, collider_clear);
	self->marks = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->bath = -G_MAXDOUBLE;
	self->thin = self->thinned = 1;
	self->laters = g_array_new (FALSE, FALSE, sizeof (Later));
	g_mutex_init (&self->lock);
	g_cond_init (&self->is_done);
	lrg_math3d_identity (self->matrix);
}

/* What is tied: up to there it is fastened to the head, beyond it is held together. */
static void
tie_up (LrgGroomMotion       *self,
        const GroomCoatLayer *l)
{
	guint         i, j;

	for (i = 0; i < self->n && (l->tied != LRG_GROOM_TIED_NONE || l->ties != NULL); i++)
	{
		const guint32  which = l->ties != NULL ? l->strands[i].tie : 1u;
		const GroomTie *own = l->ties != NULL && which > 0 ? &g_array_index (l->ties, GroomTie, which - 1u) : NULL;
		const GroomV3  tie = gv_load (own != NULL ? own->at : l->tie_at);
		const gint     kind = own != NULL ? own->kind : l->tied;
		const GroomV3 *rest = self->solve->rest + (gsize) i * self->m;
		gfloat         best = G_MAXFLOAT, gone = 0.0f;
		guint          at = 0;

		if (which == 0 || kind == LRG_GROOM_TIED_NONE)
			continue;
		for (j = 0; j < self->m; j++)
			if (gv_len (gv_sub (rest[j], tie)) < best)
			{
				best = gv_len (gv_sub (rest[j], tie));
				at = j;
			}
		/* a short one that does not get there is loose */
		if (best > TIE_REACH)
			continue;
		for (j = 0; j < self->m; j++)
		{
			const gsize node = (gsize) i * self->m + j;

			if (j <= at || kind == LRG_GROOM_TIED_BUN)
			{
				self->solve->bound[node] = 1.0f;
				continue;
			}
			gone += gv_len (gv_sub (rest[j], rest[j - 1]));
			self->solve->tail[node] = which;
			/* the band is tight: hair stands off it for some centimetres before it falls */
			self->solve->bound[node] = 0.4f * expf (-(gone / 0.035f) * (gone / 0.035f));
			/* a braid to its end, a tail as long as the tie presses it */
			self->solve->tail_on[node] = kind == LRG_GROOM_TIED_BRAID ? 1.0f : MAX (expf (-gone / 0.14f), 0.15f);
		}
	}
}

LrgGroomMotion *
lrg_groom_motion_new (LrgGroomCoat  *coat,
                      guint          layer,
                      guint          guides,
                      const gchar   *material,
                      GError       **error)
{
	const GroomCoatLayer *l;
	LrgGroomMotion       *self;
	g_autoptr(LrgStuff)   stuff = NULL;
	LrgCoatTraits         traits;
	FollowJob             job;
	gfloat                longest = 0.0f;
	guint                 i, j;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (coat), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	l = _lrg_groom_coat_peek_layer (coat, layer);
	if (l == NULL || l->n_strands == 0)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "The coat has no strands in layer %u", layer);
		return NULL;
	}
	if (material == NULL || lrg_substance_library_get (lrg_substance_library_get_default (), material, NULL) == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "There is no material \"%s\"", material != NULL ? material : "");
		return NULL;
	}
	(void) lrg_coat_traits_init (&traits, NULL, (gpointer) material);

	self = (LrgGroomMotion *) g_object_new (LRG_TYPE_GROOM_MOTION, NULL);
	self->coat = (LrgGroomCoat *) g_object_ref (coat);
	self->layer = layer;
	self->n_strands = l->n_strands;
	self->n = CLAMP (guides, 1, MIN (LRG_GROOM_MOTION_MAX_GUIDES, l->n_strands));
	self->radius = traits.radius;
	self->density = traits.density;
	self->shadows = traits.count * traits.length * 2.0 * traits.radius;
	/* a vane is a stiff thing with a shaft: some 0.5 mm of keratin */
	if (l->kind == LRG_GROOM_KIND_FEATHERS)
		self->radius = 0.25e-3;
	for (i = 0; i < self->n; i++)
		longest = MAX (longest, l->strands[i].length);
	self->longest = longest;
	self->m = CLAMP ((guint) (longest / PIECE) + 2, FEWEST, MOST);

	stuff = lrg_stuff_new ();
	lrg_stuff_set_number (stuff, "stiffness", traits.stiffness);
	/* a hair twists more easily than it bends: 1.02 GPa at 65 % (J. Soc. Cosmet. Chem. 38
	 * (1987) 265) */
	lrg_stuff_set_number (stuff, "shear-stiffness", 0.26 * traits.stiffness);
	lrg_stuff_set_number (stuff, "density", traits.density);
	lrg_stuff_set_number (stuff, "damping", 0.1);

	self->world = lrg_soft_world_new ();
	self->rods = lrg_soft_rods_new (stuff);
	self->strand = g_new0 (guint, self->n);
	self->combed = g_new0 (gfloat, (gsize) self->n * self->m * 3);
	self->rests = g_new0 (gfloat, (gsize) self->n * self->m * 3);
	self->shifts = g_new0 (gfloat, (gsize) self->n * self->m * 4);
	self->carry = g_new0 (gfloat, (gsize) self->n * self->m * 4 * GROOM_CARRY_ROWS);
	self->shown = g_new0 (gfloat, (gsize) self->n * self->m * 4 * GROOM_CARRY_ROWS);
	self->lay = g_new0 (gfloat, (gsize) self->n * (2u * self->m - 1u));
	self->cell = g_new0 (guint, self->n);
	self->guides = g_new0 (guint8, (gsize) self->n_strands * 4);
	self->weights = g_new0 (gfloat, (gsize) self->n_strands * 4);
	for (i = 0; i < self->n; i++)
	{
		const GroomV3 *line = l->points + (gsize) i * l->n_points;
		gfloat        *out = self->combed + (gsize) i * self->m * 3;
		const gfloat   radius = (gfloat) self->radius;

		for (j = 0; j < self->m; j++)
		{
			const gfloat f = (gfloat) j / (gfloat) (self->m - 1) * (gfloat) (l->n_points - 1);
			const guint  at = MIN ((guint) f, l->n_points - 2);

			gv_store (out + j * 3, gv_mix (line[at], line[at + 1], f - (gfloat) at));
		}
		self->strand[i] = lrg_soft_rods_add (self->rods, out, self->m, &radius, 1);
		if (self->strand[i] == LRG_SOFT_NO_STRAND)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "Strand %u of the coat cannot be a rod", i);
			g_object_unref (self);
			return NULL;
		}
		(void) lrg_soft_rods_hold (self->rods, self->strand[i], LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	}
	memcpy (self->rests, self->combed, (gsize) self->n * self->m * 3 * sizeof (gfloat));
	lrg_soft_thing_set_touches (LRG_SOFT_THING (self->rods), TRUE, FALSE);
	lrg_soft_world_add (self->world, LRG_SOFT_THING (self->rods));
	self->n_rods = lrg_soft_rods_get_n_strands (self->rods);
	self->solve = _lrg_groom_solve_new (self->n, self->m, self->combed);
	self->stiffness = traits.stiffness;
	self->hold = l->hold;
	tie_up (self, l);
	self->per_guide = traits.count * l->area / self->n;
	self->apart = sqrt (l->area / self->n);
	job.self = self;
	job.layer = l;
	_lrg_groom_parallel (self->n_strands, 256, follow_range, &job);
	return self;
}

LrgGroomCoat *
lrg_groom_motion_get_coat (LrgGroomMotion *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), NULL);
	return self->coat;
}

LrgSoftRods *
lrg_groom_motion_get_rods (LrgGroomMotion *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), NULL);
	finish (self);
	/* from now on they are where the guides are after each step */
	if (!self->rods_asked)
	{
		self->rods_asked = TRUE;
		if (self->settled)
			place_rods (self);
	}
	return self->rods;
}

guint
_lrg_groom_motion_get_layer (LrgGroomMotion *self)
{
	return self->layer;
}

gfloat
_lrg_groom_motion_get_length (LrgGroomMotion *self)
{
	return self->longest;
}

guint
_lrg_groom_motion_get_solid (LrgGroomMotion *self)
{
	return self->solid;
}

guint
_lrg_groom_motion_get_stamp (LrgGroomMotion *self)
{
	return self->shown_stamp;
}

void
lrg_groom_motion_set_skin (LrgGroomMotion    *self,
                           const LrgMeshData *skin)
{
	gsize i;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	finish (self);
	field_clear (&self->field);
	self->settled = FALSE;
	self->solid++;
	if (skin == NULL || lrg_mesh_data_get_n_vertices (skin) == 0)
		return;
	field_make (&self->field, skin, 0.0f);
	self->thick = 0.0f;
	for (i = 0; self->field.data != NULL && i < (gsize) self->field.n[0] * self->field.n[1] * self->field.n[2]; i++)
		self->thick = MAX (self->thick, -self->field.data[i * 4 + 3]);
}

/* How firmly what is worn holds hair that was combed to @p: all under it, and less and less
 * where that comes out.  The shader has the same. */
static gfloat
held_at (LrgGroomMotion *self,
         GroomV3         p)
{
	gfloat at[4];

	if (!_lrg_groom_field_at (&self->worn, p, at))
		return 0.0f;
	return 1.0f - groom_smooth (HELD_ALL, HELD_TO, at[3]);
}

const GroomField3 *
_lrg_groom_motion_get_worn (LrgGroomMotion *self)
{
	return &self->worn;
}

void
_lrg_groom_motion_set_worn (LrgGroomMotion    *self,
                            const LrgMeshData *solid)
{
	GroomField3 worn = { { 0.0f }, 0.0f, { 0 }, NULL }, all;
	gfloat      high[3], side = 0.0f;
	guint       k, x, y, z;
	gsize       i;

	finish (self);
	self->settled = FALSE;
	self->solid++;
	field_clear (&self->worn);
	if (solid == NULL || self->field.data == NULL)
		return;
	field_make (&worn, solid, HELD_TO);
	if (worn.data == NULL)
		return;
	/* one field round both, as fine as the finer of them */
	all.cell = MIN (worn.cell, self->field.cell);
	for (k = 0; k < 3; k++)
	{
		all.low[k] = MIN (worn.low[k], self->field.low[k]);
		high[k] = MAX (worn.low[k] + (gfloat) (worn.n[k] - 1) * worn.cell, self->field.low[k] + (gfloat) (self->field.n[k] - 1) * self->field.cell);
		side = MAX (side, high[k] - all.low[k]);
	}
	all.cell = MAX (all.cell, side / (gfloat) (2 * FIELD));
	for (k = 0; k < 3; k++)
		all.n[k] = (guint) ceilf ((high[k] - all.low[k]) / all.cell) + 1;
	all.data = g_new0 (gfloat, (gsize) all.n[0] * all.n[1] * all.n[2] * 4);
	self->worn = all;
	self->worn.data = g_new0 (gfloat, (gsize) all.n[0] * all.n[1] * all.n[2] * 4);
	i = 0;
	for (z = 0; z < all.n[2]; z++)
		for (y = 0; y < all.n[1]; y++)
			for (x = 0; x < all.n[0]; x++, i += 4)
			{
				const GroomV3 p = gv (all.low[0] + (gfloat) x * all.cell, all.low[1] + (gfloat) y * all.cell, all.low[2] + (gfloat) z * all.cell);
				gfloat        a[4], b[4];
				const gboolean has_a = _lrg_groom_field_at (&self->field, p, a), has_b = _lrg_groom_field_at (&worn, p, b);

				if (!has_a)
				{
					memset (a, 0, sizeof a);
					a[3] = 1.0f;
				}
				memcpy (all.data + i, has_b && b[3] < a[3] ? b : a, sizeof a);
				self->worn.data[i + 3] = has_b ? b[3] : 1.0f;
			}
	/* what lies under it is held there */
	for (i = 0; i < (gsize) self->n * self->m; i++)
	{
		self->solve->bound[i] = MAX (self->solve->bound[i], held_at (self, self->solve->rest[i]));
	}
	field_clear (&worn);
	field_clear (&self->field);
	self->field = all;
	self->thick = 0.0f;
	for (i = 0; i < (gsize) all.n[0] * all.n[1] * all.n[2]; i++)
		self->thick = MAX (self->thick, -all.data[i * 4 + 3]);
}

void
_lrg_groom_motion_set_pressed (LrgGroomMotion *self,
                               LrgGroomCoat   *pressed,
                               gfloat          amount)
{
	const GroomCoatLayer *l = _lrg_groom_coat_peek_layer (pressed, self->layer);
	g_autofree gfloat    *rest = NULL;
	guint                 i, j;

	finish (self);
	if (l == NULL || l->n_strands != self->n_strands || l->n_points < 2)
		return;
	amount = CLAMP (amount, 0.0f, 1.0f);
	rest = g_new (gfloat, (gsize) self->n * self->m * 3);
	for (i = 0; i < self->n; i++)
	{
		const GroomV3 *line = l->points + (gsize) i * l->n_points;

		for (j = 0; j < self->m; j++)
		{
			const gfloat  f = (gfloat) j / (gfloat) (self->m - 1) * (gfloat) (l->n_points - 1);
			const guint   at = MIN ((guint) f, l->n_points - 2);
			const gsize   node = ((gsize) i * self->m + j) * 3;

			gv_store (rest + node, gv_mix (gv_load (self->combed + node), gv_mix (line[at], line[at + 1], f - (gfloat) at), amount));
		}
	}
	_lrg_groom_solve_comb (self->solve, rest, &self->field);
	self->asleep = FALSE;
}

gboolean
_lrg_groom_motion_is_worn (LrgGroomMotion *self)
{
	return self->worn.data != NULL;
}

guint
lrg_groom_motion_add_collider (LrgGroomMotion  *self,
                               LrgPhysicsShape *shape,
                               const gfloat    *matrix)
{
	Collider one;

	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), 0);
	g_return_val_if_fail (shape != NULL && matrix != NULL, 0);
	finish (self);
	one.shape = (LrgPhysicsShape *) g_object_ref (shape);
	memcpy (one.now, matrix, sizeof one.now);
	memcpy (one.before, matrix, sizeof one.before);
	g_array_append_val (self->colliders, one);
	/* what lies on it at rest lies elsewhere now */
	self->settled = FALSE;
	return self->colliders->len - 1;
}

gboolean
lrg_groom_motion_move_collider (LrgGroomMotion *self,
                                guint           collider,
                                const gfloat   *matrix)
{
	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self) && matrix != NULL, FALSE);
	finish (self);
	if (collider >= self->colliders->len)
		return FALSE;
	memcpy (g_array_index (self->colliders, Collider, collider).now, matrix, 16 * sizeof *matrix);
	return TRUE;
}

void
lrg_groom_motion_set_owner (LrgGroomMotion *self,
                            GObject        *thing)
{
	guint i;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	g_return_if_fail (thing == NULL || G_IS_OBJECT (thing));
	finish (self);
	for (i = 0; i < N_K; i++)
	{
		const gdouble v = lrg_substance_part_get_setting (thing, PART, constants[i].name);

		self->k[i] = isfinite (v) ? CLAMP (v, constants[i].low, constants[i].high) : constants[i].value;
	}
}

void
lrg_groom_motion_set_water (LrgGroomMotion *self,
                            LrgCoatWater   *water)
{
	const GroomCoatLayer *l;
	guint                 i;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	g_return_if_fail (water == NULL || LRG_IS_COAT_WATER (water));
	finish (self);
	if (!g_set_object (&self->water, water))
		return;
	l = _lrg_groom_coat_peek_layer (self->coat, self->layer);
	for (i = 0; i < self->n; i++)
	{
		gfloat root[3];

		gv_store (root, l->strands[i].root);
		self->cell[i] = water != NULL ? lrg_condition_surface_find_cell (lrg_coat_water_get_surface (water), root) : 0;
	}
}

void
lrg_groom_motion_set_wind (LrgGroomMotion *self,
                           gfloat          x,
                           gfloat          y,
                           gfloat          z)
{
	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));
	self->wind[0] = x;
	self->wind[1] = y;
	self->wind[2] = z;
}

void
lrg_groom_motion_set_wind_func (LrgGroomMotion *self,
                                LrgSoftAirFunc  func,
                                gpointer        user_data,
                                GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	if (self->blows_destroy != NULL)
		self->blows_destroy (self->blows_data);
	self->blows = func;
	self->blows_data = user_data;
	self->blows_destroy = destroy;
}

void
lrg_groom_motion_set_bath (LrgGroomMotion *self,
                           gdouble         level,
                           const gfloat   *flow)
{
	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	finish (self);
	self->bath = isnan (level) ? -G_MAXDOUBLE : level;
	if (flow != NULL)
		memcpy (self->flow, flow, sizeof self->flow);
	else
		memset (self->flow, 0, sizeof self->flow);
}

/* ==========================================================================
 * Steps
 * ========================================================================== */

static GroomFrame
frame_of (LrgGroomMotion *self)
{
	return _lrg_groom_frame_from (self->matrix);
}

/* What the constants and the water make of the hair, for this step. */
static void
find_laws (LrgGroomMotion *self,
           GroomLaws      *laws)
{
	const gdouble dry = MAX (self->k[K_FRICTION], 1e-6);
	const guint   parts = (guint) (self->k[K_SUBSTEPS] + 0.5);
	guint         i;

	laws->line = self->density * G_PI * self->radius * self->radius;
	laws->bends = self->stiffness * 0.25 * G_PI * self->radius * self->radius * self->radius * self->radius;
	/* where the pressure within a lock holds it apart: how much of it is hair, and how wide
	 * the hairs are together that a guide stands for */
	{
		const gdouble fills = CLAMP (sqrt (self->density * self->k[K_PRESSED] / (WYK * MAX (self->stiffness, 1.0))), 0.01, 0.9);

		self->room = laws->room = 2.0 * self->radius * sqrt (MAX (self->per_guide, 1.0) / fills);
	}
	laws->apart = self->apart;
	laws->press = self->k[K_PRESSED];
	laws->rub = laws->press * self->k[K_FRICTION];
	laws->rub_wet = self->k[K_FRICTION_WET] / dry;
	laws->drags = self->k[K_RUBS] * self->k[K_FRICTION] / constants[K_FRICTION].value;
	laws->grip = self->k[K_GRIP];
	laws->above = ABOVE_GUIDES;
	laws->comb = self->under ? 0.0 : self->k[K_COMB];
	laws->gravity[0] = laws->gravity[2] = 0.0;
	laws->gravity[1] = -9.81;
	laws->parts = self->is_far ? MAX (parts / 2, 1) : parts;
	for (i = 0; i < self->n * self->m; i++)
		self->solve->hold[i] = (gfloat) (self->under ? 0.0 : 9.81 * (self->k[K_HOLDS] + self->k[K_ROOTS] * self->solve->near_root[i] + (1.0 - 0.8 * self->solve->wet[i / self->m]) * self->hold));
}

/* What blows, at each place: air stops before a head and goes round it.  Nothing goes into
 * the skin and it is faster along it, as in the flow round a ball; behind, where that
 * flow does not hold, it is slow.  How large the ball is says how deep the skin is. */
static void
go_round (const gfloat *points,
          gfloat       *velocities,
          guint         n_floats,
          gpointer      data)
{
	LrgGroomMotion    *self = LRG_GROOM_MOTION (data);
	const GroomField3 *f = &self->field;
	const gfloat      *all = self->under ? self->flow : self->wind;
	guint              i, k;

	if (self->blows != NULL)
		self->blows (points, velocities, n_floats, self->blows_data);
	for (i = 0; i + 2 < n_floats; i += 3)
	{
		GroomV3 u = gv_add (gv_load (velocities + i), gv_load (all));
		gfloat  at[3], near_by[3], skin[4], out[3], d, a, into;
		GroomV3 n, along;

		gv_store (velocities + i, u);
		if (f->data == NULL || !(self->thick > 0.0f) || !(self->k[K_ROUND] > 0.0) || !(gv_dot (u, u) > 0.0f))
			continue;
		lrg_math3d_transform_point (self->inverse, points + i, at);
		/* beyond the field: from its rim on */
		for (k = 0; k < 3; k++)
			near_by[k] = CLAMP (at[k], f->low[k], f->low[k] + ((gfloat) f->n[k] - 1.001f) * f->cell);
		if (!_lrg_groom_field_at (f, gv_load (near_by), skin))
			continue;
		d = MAX (skin[3], 0.0f) + gv_len (gv_sub (gv_load (at), gv_load (near_by)));
		for (k = 0; k < 3; k++)
			out[k] = self->matrix[k] * skin[0] + self->matrix[4 + k] * skin[1] + self->matrix[8 + k] * skin[2];
		n = gv_unit_or (gv_load (out), gv (0.0f, 1.0f, 0.0f));
		a = self->thick / (self->thick + d);
		a *= a * a * (gfloat) self->k[K_ROUND];
		into = gv_dot (u, n);
		along = gv_mad (u, n, -into);
		u = gv_add (gv_scale (n, into * (1.0f - a)), gv_scale (along, 1.0f + 0.5f * a));
		u = gv_scale (u, 1.0f - 0.7f * a * groom_smooth (0.1f, 0.6f, into / MAX (gv_len (gv_load (velocities + i)), 1e-6f)));
		gv_store (velocities + i, u);
	}
}

/* What water makes of each guide: weight, softness, friction. */
static void
take_water (LrgGroomMotion  *self,
            const GroomLaws *laws,
            gfloat          *out_hold)
{
	const gdouble pushed = WATER * G_PI * self->radius * self->radius;
	guint         i, j;

	for (i = 0; i < self->n; i++)
	{
		LrgCoatLook look = { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f };
		gdouble     weighs;

		if (self->water != NULL)
			lrg_coat_water_get_look (self->water, self->cell[i], &look);
		/* a coat that has fallen together shows the wind half as much (a guess) */
		out_hold[i] = 1.0f - 0.5f * look.clump;
		weighs = laws->line * MAX (look.heavy, 1.0f);
		self->solve->wet[i] = CLAMP (MAX (look.clump, look.dark), 0.0f, 1.0f);
		self->solve->stiff[i] = MAX (look.soft, 0.05f);
		/* under water a hair takes water along, which is no weight, and is borne by some */
		self->solve->heavy[i] = (gfloat) ((weighs + (self->under ? self->k[K_TAKES] * pushed : 0.0)) / laws->line);
		for (j = 0; j < self->m; j++)
			self->solve->push[(gsize) i * self->m + j] = self->under ?
			                                             gv (0.0f, (gfloat) (9.81 * (1.0 - (weighs - pushed) / (laws->line * self->solve->heavy[i]))), 0.0f) : gv (0.0f, 0.0f, 0.0f);
	}
}

/* How much the air, or the water, takes hold of each node: that of a round bar across it. */
static void
take_wind (LrgGroomMotion  *self,
           const GroomLaws *laws,
           const gfloat    *hold,
           gboolean         settling)
{
	const gsize        all = (gsize) self->n * self->m;
	g_autofree gfloat *points = g_new (gfloat, all * 3), *blown = g_new0 (gfloat, all * 3);
	const gdouble      dense = self->under ? WATER : 1.2, thick = self->under ? WATER_THICK : AIR_THICK, wide = 2.0 * self->radius;
	/* hair stands behind hair.  A coat feels the wind as a body of its size does, and that is
	 * shared by all its hairs; in water it opens, and more goes through: the root of that (a
	 * guess) */
	const gdouble      reaches = settling ? 0.0 : MIN (self->k[K_WIND] / MAX (self->shadows, 1e-6), 1.0);
	const gdouble      share = self->under ? sqrt (reaches) : reaches;
	gsize              i;

	for (i = 0; i < all; i++)
		gv_store (points + i * 3, _lrg_groom_solve_get (self->solve, (guint) i));
	if (!settling)
		go_round (points, blown, (guint) all * 3, self);
	for (i = 0; i < all; i++)
	{
		const GroomSolve *s = self->solve;
		const guint       j = (guint) (i % self->m), strand = (guint) (i / self->m);
		const GroomV3     u = gv_load (blown + i * 3), off = gv_sub (u, s->v[i]);
		const GroomV3     e = gv_unit_or (j > 0 ? gv_sub (s->x[i], s->x[i - 1]) : s->ways[i], s->ways[i]);
		const gdouble     speed = MAX (gv_len (off), 0.01f);
		const gdouble     by = dense * speed * wide / thick;
		/* drag by 1 + 10 / Re^(2/3); along it only what clings, half as much (a guess) */
		const gdouble     thin = 10.0 / pow (MAX (by, 1e-3), 2.0 / 3.0);
		const gdouble     each = 0.5 * dense * speed * wide * share * (self->under ? 1.0 : hold[strand]) / (laws->line * s->heavy[strand]);
		const gfloat      across = (gfloat) (each * (1.0 + thin)), along = (gfloat) (each * 0.5 * MIN (thin, 10.0 / sqrt (MAX (by, 1e-3))));
		const gfloat      u_along = gv_dot (u, e);

		self->solve->hold_air[2 * i] = across;
		self->solve->hold_air[2 * i + 1] = along;
		self->solve->air[i] = gv_mad (gv_scale (gv_mad (u, e, -u_along), across), e, along * u_along);
	}
}

/* where the guides are now, in the space of the skin */
static void
read_guides (LrgGroomMotion *self,
             gfloat         *out)
{
	const GroomFrame *f = &self->solve->frame;
	const GroomQ      back = gq_back (f->turn);
	const GroomV3     at = gv ((gfloat) (f->at.x - self->solve->origin[0]), (gfloat) (f->at.y - self->solve->origin[1]), (gfloat) (f->at.z - self->solve->origin[2]));
	guint             i;

	for (i = 0; i < self->n * self->m; i++)
		gv_store (out + (gsize) i * 3, gv_scale (gq_turn (back, gv_sub (self->solve->x[i], at)), 1.0f / f->scale));
}

void
_lrg_groom_motion_set_near (LrgGroomMotion *self,
                            GroomNearFunc   func,
                            gpointer        data)
{
	self->near = func;
	self->near_data = data;
}

void
_lrg_groom_motion_set_watch (LrgGroomMotion *self,
                             GroomWatchFunc  func,
                             gpointer        data)
{
	self->watch = func;
	self->watch_data = data;
}

gdouble
_lrg_groom_motion_get_room (LrgGroomMotion *self)
{
	return self->room;
}

const gfloat *
_lrg_groom_motion_get_combed (LrgGroomMotion *self,
                              guint          *n_guides,
                              guint          *n_nodes)
{
	*n_guides = self->n;
	*n_nodes = self->m;
	return self->combed;
}

const GroomSolve *
_lrg_groom_motion_get_solve (LrgGroomMotion *self)
{
	finish (self);
	return self->solve;
}

/* for those who only look at what was published */
const GroomSolve *
_lrg_groom_motion_peek_solve (LrgGroomMotion *self)
{
	return self->solve;
}

const GroomSpots *
_lrg_groom_motion_get_spots (LrgGroomMotion *self)
{
	finish (self);
	return &self->spots;
}

const gfloat *
_lrg_groom_motion_get_carry (LrgGroomMotion *self,
                             gboolean       *touches)
{
	/* what was done when this step began: a picture never waits, and is the same however fast
	 * the threads are */
	if (touches != NULL)
		*touches = self->shown_touches;
	return self->shown;
}

gfloat
_lrg_groom_motion_get_apart (LrgGroomMotion *self)
{
	return (gfloat) self->apart;
}

void
_lrg_groom_motion_set_far (LrgGroomMotion *self,
                           gboolean        is_far,
                           guint           thin)
{
	self->is_far = is_far;
	self->thin = CLAMP (thin, 1u, 8u);
}

/* All that is near each place of the guides, on the thread of the level: what others may change
 * is copied, and looked at by look_closer (). */
static void
look_round (LrgGroomMotion   *self,
            const GroomFrame *frame,
            gdouble           dt)
{
	guint i;

	self->looked++;
	_lrg_groom_solve_ask (self->solve, frame, (gfloat) dt, &self->spots);
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *one = &g_array_index (self->colliders, Collider, i);

		_lrg_groom_near_shape (&self->spots, one->shape, one->now, one->before, (gfloat) dt, 0.3f);
		memcpy (one->before, one->now, sizeof one->before);
	}
	if (self->near != NULL)
		self->near (self, &self->spots, (gfloat) dt, self->near_data);
}

/* The rest of it, on whatever thread; whether something is there that moves beside the head,
 * or that hair is in deeper than @lay (nullable). */
static gboolean
look_closer (LrgGroomMotion   *self,
             const GroomFrame *before,
             const GroomFrame *frame,
             const gfloat     *lay,
             gfloat            dt)
{
	const GroomQ by = gq_mul (frame->turn, gq_back (before->turn));
	/* what rests is not woken by a breath */
	const gfloat moves = self->asleep ? 0.10f : 0.05f, deeper = self->asleep ? 0.007f : 0.003f;
	guint        i, t, n = 0;

	for (i = 0; i < self->laters->len; i++)
	{
		const Later *one = &g_array_index (self->laters, Later, i);

		one->run (&self->spots, one->data, dt);
	}
	for (i = 0; i < self->spots.n; i++)
		for (t = 0; t < self->spots.many[i]; t++)
		{
			const GroomTouch *touch = &self->spots.touches[(gsize) i * GROOM_TOUCHES + t];
			const gfloat      over = self->spots.over[(gsize) i * GROOM_TOUCHES + t];
			const GroomV3     p = gv_load (self->spots.from + 3 * (gsize) i);
			/* as fast as the head is there */
			const GroomV3     taken = gv_scale (gv_sub (gv_add (frame->at, gq_turn (by, gv_sub (p, before->at))), p), 1.0f / dt);
			const GroomV3     beside = gv_sub (touch->velocity, taken);

			if ((over < 0.01f && gv_dot (beside, beside) > moves * moves) || over < (lay != NULL ? lay[i] : 0.0f) - deeper)
				n++;
		}
	/* some hair that is caught finds no rest; what comes near is met by more than two places */
	return n > (self->asleep ? 2u : 2u + self->spots.n / 60u);
}

/* Somebody took scissors to the rods: a guide is as long as they are now.  What fell off
 * goes its own way. */
static void
look_at_rods (LrgGroomMotion *self,
              gdouble         dt)
{
	const guint n = lrg_soft_rods_get_n_strands (self->rods);
	guint       i, j;

	if (n != self->n_rods)
	{
		self->n_rods = n;
		self->asleep = FALSE;
		for (i = 0; i < self->n; i++)
		{
			const gfloat *own = self->solve->length + (gsize) i * self->m;
			gdouble       is = lrg_soft_rods_get_length (self->rods, self->strand[i]);

			for (j = 0; j + 1 < self->solve->many[i]; j++)
			{
				if (is <= own[j] * 1.001)
				{
					self->solve->length[(gsize) i * self->m + j] = (gfloat) MAX (MIN (is, own[j]), 1e-3);
					self->solve->many[i] = MAX (j + 2u, 2u);
					break;
				}
				is -= own[j];
			}
		}
	}
	if (n > self->n)
	{
		lrg_soft_rods_set_frame (self->rods, 0, self->matrix);
		lrg_soft_world_step (self->world, dt);
	}
}

/* the rods are where the guides are, for whoever looks at them */
static void
place_rods (LrgGroomMotion *self)
{
	gfloat line[3 * MOST];
	guint  i, j;

	for (i = 0; i < self->n; i++)
	{
		const guint nodes = self->solve->many[i];
		guint       many = 0;

		if (!lrg_soft_rods_get_strand (self->rods, self->strand[i], NULL, &many) || many < 2 || many > MOST)
			continue;
		for (j = 0; j < many; j++)
		{
			const gfloat f = (gfloat) j / (gfloat) (many - 1) * (gfloat) (nodes - 1);
			const guint  at = MIN ((guint) f, nodes - 2), first = i * self->m + at;

			gv_store (line + 3 * j, gv_mix (_lrg_groom_solve_get (self->solve, first), _lrg_groom_solve_get (self->solve, first + 1), f - (gfloat) at));
		}
		(void) lrg_soft_rods_place (self->rods, self->strand[i], line, many);
	}
}

/* what lies near a node, for the strands that follow: two balls in the space of the skin */
static void
tell_touches (LrgGroomMotion *self)
{
	const GroomFrame *f = &self->solve->frame;
	const GroomQ      back = gq_back (f->turn);
	const guint       per = self->spots.per;
	guint             i, j, s, t, k, of;

	self->touches = FALSE;
	for (i = 0; i < self->n; i++)
		/* one that is not worked out met what its neighbour did */
		for (j = 0, of = _lrg_groom_solve_lead (self->solve, i); j < self->m; j++)
		{
			gfloat *out[2] = { self->carry + ((gsize) (3 * self->n + i) * self->m + j) * 4, self->carry + ((gsize) (4 * self->n + i) * self->m + j) * 4 };
			GroomV3 ways[2] = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
			gfloat  best[2] = { G_MAXFLOAT, G_MAXFLOAT };
			guint   n = 0;

			memset (out[0], 0, 4 * sizeof (gfloat));
			memset (out[1], 0, 4 * sizeof (gfloat));
			if (j == 0 || self->spots.n == 0)
				continue;
			for (s = 2 * j - 1; s <= MIN (2 * j + 1, per - 1); s++)
				for (t = 0; t < self->spots.many[of * per + s]; t++)
				{
					const GroomTouch *touch = &self->spots.touches[(gsize) (of * per + s) * GROOM_TOUCHES + t];
					const gfloat      over = self->spots.over[(gsize) (of * per + s) * GROOM_TOUCHES + t] + (s == 2 * j ? 0.0f : 0.004f);
					/* a rope or a finger goes on beside the place where the guide met it: as a ball it is
					 * larger than it is thick, or what follows a little farther along would miss it */
					const gfloat      radius = touch->radius > 0.0f ? (touch->is_long ? MAX (touch->radius, LONG) : touch->radius) : FLAT;
					GroomV3           c;

					for (k = 0; k < n && gv_dot (ways[k], touch->normal) < 0.94f; k++)
						;
					if (k < n && best[k] <= over)
						continue;
					if (k == n)
					{
						if (n < 2)
							n++;
						else if (over >= best[1])
							continue;
						k = n - 1;
					}
					c = gv_mad (touch->at, touch->normal, -radius);
					ways[k] = touch->normal;
					best[k] = over;
					gv_store (out[k], gv_scale (gq_turn (back, gv_sub (c, f->at)), 1.0f / f->scale));
					out[k][3] = radius / f->scale;
					if (k == 1 && best[1] < best[0])
					{
						gfloat  was[4];
						GroomV3 way = ways[0];
						gfloat  far = best[0];

						memcpy (was, out[0], sizeof was);
						memcpy (out[0], out[1], sizeof was);
						memcpy (out[1], was, sizeof was);
						ways[0] = ways[1];
						ways[1] = way;
						best[0] = best[1];
						best[1] = far;
					}
					self->touches = TRUE;
				}
		}
}

static void
hand_on (LrgGroomMotion *self)
{
	g_autofree gfloat *now = g_new (gfloat, (gsize) self->n * self->m * 3);
	const GroomQ       back = gq_back (self->solve->frame.turn);
	const gsize        all = (gsize) self->n * self->m;
	gsize              i;
	guint              k;

	read_guides (self, now);
	for (i = 0; i < all; i++)
	{
		gfloat *turn = self->carry + (all + i) * 4, *rest = self->carry + (2 * all + i) * 4;
		GroomQ  q = self->solve->turn[i];

		for (k = 0; k < 3; k++)
		{
			self->shifts[i * 4 + k] = i % self->m == 0 ? 0.0f : now[i * 3 + k] - self->combed[i * 3 + k];
			rest[k] = self->combed[i * 3 + k];
		}
		if (i % self->m > 0)
		{
			/* a node lies between two pieces */
			const GroomQ before = self->solve->turn[i - 1];
			const gfloat same = q.x * before.x + q.y * before.y + q.z * before.z + q.w * before.w < 0.0f ? -1.0f : 1.0f;

			q.x = same * q.x + before.x;
			q.y = same * q.y + before.y;
			q.z = same * q.z + before.z;
			q.w = same * q.w + before.w;
			q = gq_unit (q);
		}
		q = gq_mul (back, q);
		if (q.w < 0.0f)
		{
			q.x = -q.x;
			q.y = -q.y;
			q.z = -q.z;
			q.w = -q.w;
		}
		/* what is no turn at all is none to the bit */
		if (q.x * q.x + q.y * q.y + q.z * q.z < 1e-10f)
			q.x = q.y = q.z = 0.0f;
		turn[0] = q.x;
		turn[1] = q.y;
		turn[2] = q.z;
		turn[3] = q.w;
	}
	memcpy (self->carry, self->shifts, all * 4 * sizeof (gfloat));
	tell_touches (self);
}

/* ==== the work of a step ====
 *
 * Heads do not wait for each other: with set_apart () a step only looks round and leaves the
 * rest to a thread; whoever asks for anything of it waits until that is done.  What one head
 * of hair sees of another is how that was when its own step began, so it is all the same to
 * the bit however many threads there are and whoever asks when. */

static void
work (gpointer data)
{
	LrgGroomMotion *self = data;
	const gint64    start = g_get_monotonic_time ();

	self->moving = look_closer (self, &self->solve->frame, &self->coming, self->lay, self->dt);
	if (self->asleep)
	{
		/* only looked round: it goes with the head */
		self->worked = (g_get_monotonic_time () - start) / 1000.0;
		return;
	}
	/* how deep it lies in what is near: what is caught there for good is no news */
	{
		guint i, t;

		for (i = 0; i < self->spots.n; i++)
			for (self->lay[i] = 0.0f, t = 0; t < self->spots.many[i]; t++)
				self->lay[i] = MIN (self->lay[i], self->spots.over[(gsize) i * GROOM_TOUCHES + t]);
	}
	if (self->thinned != self->thin_now)
	{
		_lrg_groom_solve_thin (self->solve, MAX (self->n / self->thin_now, MIN (self->n, 16u)), &self->laws);
		self->thinned = self->thin_now;
	}
	_lrg_groom_solve_step (self->solve, &self->coming, &self->laws, &self->field, &self->spots, self->dt);
	hand_on (self);
	self->worked = (g_get_monotonic_time () - start) / 1000.0;
	self->fresh = TRUE;
}

static GThreadPool *
workers (void)
{
	static gsize pool = 0;

	if (g_once_init_enter (&pool))
	{
		GThreadPool *made = g_thread_pool_new (work_in_pool, NULL, (gint) CLAMP (g_get_num_processors (), 1u, 8u), FALSE, NULL);

		g_once_init_leave (&pool, (gsize) made);
	}
	return (GThreadPool *) pool;
}

static void
work_in_pool (gpointer motion,
              gpointer data)
{
	LrgGroomMotion *self = motion;

	(void) data;
	TAKES_OVER (self);
	work (self);
	HANDS_OVER (self);
	g_mutex_lock (&self->lock);
	self->done = TRUE;
	g_cond_signal (&self->is_done);
	g_mutex_unlock (&self->lock);
}

static void
begin_work (LrgGroomMotion *self)
{
	self->done = FALSE;
	self->working = TRUE;
	HANDS_OVER (self);
	if (!g_thread_pool_push (workers (), self, NULL))
	{
		self->working = FALSE;
		work (self);
	}
}

/* on the thread of the level: what was worked out is there */
static void
finish (LrgGroomMotion *self)
{
	if (self->working)
	{
		g_mutex_lock (&self->lock);
		while (!self->done)
			g_cond_wait (&self->is_done, &self->lock);
		g_mutex_unlock (&self->lock);
		TAKES_OVER (self);
		self->working = FALSE;
	}
	drop_laters (self);
	if (!self->fresh)
		return;
	self->fresh = FALSE;
	memcpy (self->shown, self->carry, (gsize) self->n * self->m * 4 * GROOM_CARRY_ROWS * sizeof (gfloat));
	self->shown_touches = self->touches;
	self->shown_stamp = self->stamp;
	if (self->rods_asked)
		place_rods (self);
}

void
_lrg_groom_motion_set_apart (LrgGroomMotion *self,
                             gboolean        apart)
{
	self->apart_from = apart;
}

/* whether anything presses on it */
static gboolean
is_touched (LrgGroomMotion *self)
{
	guint i, t;

	for (i = 0; i < self->spots.n; i++)
		for (t = 0; t < self->spots.many[i]; t++)
			if (self->spots.over[(gsize) i * GROOM_TOUCHES + t] < ABOVE_GUIDES - 0.0005f)
				return TRUE;
	return FALSE;
}

static void
settle (LrgGroomMotion *self)
{
	gboolean           near_now;
	const GroomFrame   frame = frame_of (self);
	LrgCoatWater      *water = self->water;
	const gdouble      bath = self->bath;
	g_autofree gfloat *hold = g_new (gfloat, self->n);
	GroomLaws          laws;
	guint              i;

	/* dry, in still air: that is how it was combed */
	self->water = NULL;
	self->under = FALSE;
	find_laws (self, &laws);
	_lrg_groom_solve_place (self->solve, &frame, &laws, &self->field);
	lrg_soft_rods_jump_frame (self->rods, 0, self->matrix);
	_lrg_groom_solve_learn (self->solve, &laws);
	take_water (self, &laws, hold);
	look_round (self, &frame, 1.0 / 60.0);
	near_now = look_closer (self, &frame, &frame, NULL, 1.0f / 60.0f) || is_touched (self);
	drop_laters (self);
	for (i = 1; near_now && i < self->m; i++)
	{
		/* twice: on a slope it slides a little */
		_lrg_groom_solve_drape (self->solve, &laws, i, &self->spots);
		look_round (self, &frame, 1.0 / 60.0);
		(void) look_closer (self, &frame, &frame, NULL, 1.0f / 60.0f);
		drop_laters (self);
	}
	for (i = 0; i < 90; i++)
	{
		take_wind (self, &laws, hold, TRUE);
		/* what is near is where it is all the while */
		look_round (self, &frame, 1.0 / 60.0);
		near_now = look_closer (self, &frame, &frame, NULL, 1.0f / 60.0f) || is_touched (self);
		drop_laters (self);
		if (!near_now && i > 3 && self->solve->fastest < 0.002f)
			break;
		_lrg_groom_solve_step (self->solve, &frame, &laws, &self->field, &self->spots, 1.0f / 60.0f);
		if (i < 60)
		{
			guint k;

			/* it is laid there, and does not fall there */
			for (k = 0; k < self->n * self->m; k++)
				self->solve->v[k] = gv_scale (self->solve->v[k], 0.7f);
		}
	}
	for (i = 0; i < self->n * self->m; i++)
		self->solve->v[i] = gv (0.0f, 0.0f, 0.0f);
	read_guides (self, self->rests);
	_lrg_groom_solve_learn (self->solve, &laws);
	self->settled = TRUE;
	/* it was laid as it had grown: what was cut off is cut off again */
	if (self->n_rods != self->n)
		self->n_rods = 0;
	self->asleep = FALSE;
	self->water = water;
	self->bath = bath;
}

void
lrg_groom_motion_step (LrgGroomMotion *self,
                       const gfloat   *matrix,
                       gdouble         dt)
{
	const gint64       start = g_get_monotonic_time ();
	g_autofree gfloat *hold = NULL;
	GroomFrame         frame;
	GroomLaws          laws;
	gfloat             moved, turned = 0.0f;
	gboolean           calm, jumped = FALSE, was_under;
	GroomFrame         last;
	guint              i, below = 0;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self) && matrix != NULL);
	finish (self);
	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return;
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	dt = MIN (dt, 0.1);
	moved = fabsf (matrix[12] - self->matrix[12]) + fabsf (matrix[13] - self->matrix[13]) + fabsf (matrix[14] - self->matrix[14]);
	for (i = 0; i < 12; i++)
		turned = MAX (turned, fabsf (matrix[i] - self->matrix[i]));
	last = frame_of (self);
	memcpy (self->matrix, matrix, sizeof self->matrix);
	if (!lrg_math3d_invert (self->matrix, self->inverse))
		lrg_math3d_identity (self->inverse);
	if (!self->settled)
	{
		settle (self);
		moved = turned = 0.0f;
	}
	frame = frame_of (self);
	/* put elsewhere, or turned round by more than 25 degrees between two pictures */
	if (moved > 1.0f || turned > 0.42f * self->solve->frame.scale)
	{
		_lrg_groom_solve_jump (self->solve, &frame);
		lrg_soft_rods_jump_frame (self->rods, 0, matrix);
		jumped = TRUE;
	}
	look_at_rods (self, dt);
	/* what others see of it from now on */
	_lrg_groom_solve_publish (self->solve);
	was_under = self->under;
	for (i = 0; i < self->n * self->m; i++)
		below += self->solve->x[i].y + self->solve->origin[1] < self->bath;
	self->under = below * 2 > self->n * self->m;
	find_laws (self, &laws);
	/* Hair rests when it does not move beside the head, which may sway a little, and nothing
	 * near it does.  It goes with the head then, and only now and then somebody looks. */
	calm = !jumped && moved < SWAYS * (gfloat) dt && turned < 6.0f * SWAYS * (gfloat) dt && was_under == self->under && !self->under && self->water == NULL && self->n_rods == self->n &&
	       self->blows == NULL && self->wind[0] == 0.0f && self->wind[1] == 0.0f && self->wind[2] == 0.0f;
	if (self->asleep)
	{
		gfloat leans = 0.0f;

		for (i = 0; i < 12; i++)
			leans = MAX (leans, fabsf (self->matrix[i] - self->fell[i]));
		if (!calm || self->moving || leans > 0.06f || (self->watch != NULL && self->watch (self, self->spots.low, self->spots.high, self->watch_data)))
		{
			/* from where the head was a step ago */
			_lrg_groom_solve_jump (self->solve, &last);
			self->asleep = FALSE;
			self->solve->quiet = 0;
		}
	}
	else
	{
		self->solve->quiet = calm && !self->moving && self->solve->busy < STILL ? self->solve->quiet + 1 : 0;
		if (self->solve->quiet > AWAKE)
		{
			self->asleep = TRUE;
			self->dozed = 0;
			memcpy (self->fell, self->matrix, sizeof self->fell);
		}
	}
	if (self->asleep)
	{
		_lrg_groom_solve_jump (self->solve, &frame);
		if (++self->dozed % LOOKS != 0)
		{
			self->took = (g_get_monotonic_time () - start) / 1000.0;
			self->worked = 0.0;
			return;
		}
	}
	/* from afar every other time: in between what was near goes on as it went */
	if (self->is_far && !self->asleep && self->spots.n > 0 && self->thinned == self->thin && (++self->skipped & 1u) != 0)
	{
		for (i = 0; i < self->spots.n; i++)
			for (below = 0; below < self->spots.many[i]; below++)
			{
				GroomTouch *touch = &self->spots.touches[(gsize) i * GROOM_TOUCHES + below];

				touch->at = gv_mad (touch->at, touch->velocity, (gfloat) dt);
			}
	}
	else
		look_round (self, &frame, dt);
	/* what hardly moves is as well off with half the parts */
	if (self->solve->busy < 0.12f && moved < 2e-3f && turned < 5e-3f)
		laws.parts = MAX (laws.parts / 2, MIN (laws.parts, 4u));
	if (!self->asleep)
	{
		hold = g_new (gfloat, self->n);
		take_water (self, &laws, hold);
		take_wind (self, &laws, hold, FALSE);
		self->stamp++;
	}
	self->coming = frame;
	self->laws = laws;
	self->dt = (gfloat) dt;
	self->thin_now = self->thin;
	if (self->apart_from)
		begin_work (self);
	else
		work (self);
	self->took = (g_get_monotonic_time () - start) / 1000.0;
	if (!self->working)
		finish (self);
}

const gfloat *
lrg_groom_motion_get_shifts (LrgGroomMotion *self,
                             guint          *n_guides,
                             guint          *n_nodes)
{
	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), NULL);
	g_return_val_if_fail (n_guides != NULL && n_nodes != NULL, NULL);
	finish (self);
	*n_guides = self->n;
	*n_nodes = self->m;
	return self->shifts;
}

void
lrg_groom_motion_get_guides (LrgGroomMotion *self,
                             guint           strand,
                             guint8         *guides,
                             gfloat         *weights)
{
	g_return_if_fail (LRG_IS_GROOM_MOTION (self) && guides != NULL && weights != NULL);
	g_return_if_fail (strand < self->n_strands);
	memcpy (guides, self->guides + (gsize) strand * 4, 4);
	memcpy (weights, self->weights + (gsize) strand * 4, 4 * sizeof (gfloat));
}

/* Where place @p of a strand goes, @t of the way to its tip, and how it is turned there.  Keep
 * in step with the vertex shader of LrgGroomComponent. */
static GroomV3
carry_place (LrgGroomMotion *self,
             const guint8   *who,
             const gfloat   *much,
             gfloat          t,
             GroomV3         p,
             gfloat          amount,
             GroomQ         *out_turn)
{
	const gsize  all = (gsize) self->n * self->m;
	const gfloat f = CLAMP (t, 0.0f, 1.0f) * (gfloat) (self->m - 1);
	const guint  at = MIN ((guint) f, self->m - 2);
	const gfloat q = f - (gfloat) at;
	GroomV3      d = gv (0.0f, 0.0f, 0.0f), rest = gv (0.0f, 0.0f, 0.0f), was = p, u, went[4], here[4];
	gfloat       turn[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, w[4], skin[4], own[4], l, sum = 0.0f;
	guint        k, c, s;

	/* It goes with those of its guides that went the way of the nearest.  Between one before a
	 * shoulder and one behind it there is no hair, but the shoulder. */
	for (k = 0; k < 4; k++)
	{
		const gfloat *a = self->carry + ((gsize) who[k] * self->m + at) * 4, *o = a + 8 * all;

		went[k] = gv_mix (gv_load (a), gv_load (a + 4), q);
		here[k] = gv_mix (gv_load (o), gv_load (o + 4), q);
		w[k] = much[k] * (1.0f - groom_smooth (PARTS_FROM, PARTS_TO, gv_len (gv_sub (went[k], went[0]))));
		sum += w[k];
	}
	for (k = 0; k < 4; k++)
	{
		const gfloat *r = self->carry + (all + (gsize) who[k] * self->m + at) * 4;

		w[k] /= MAX (sum, 1e-6f);
		d = gv_mad (d, went[k], w[k]);
		rest = gv_mad (rest, here[k], w[k]);
		for (c = 0; c < 4; c++)
			turn[c] += w[k] * (r[c] + q * (r[4 + c] - r[c]));
	}
	l = sqrtf (turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]);
	for (c = 0; c < 4; c++)
		turn[c] /= MAX (l, 1e-6f);
	for (c = 0; c < 3; c++)
		turn[c] *= amount;
	/* turned with its lock, about the middle of that */
	u = gv (turn[0], turn[1], turn[2]);
	{
		const GroomV3 off = gv_sub (p, rest);

		p = gv_add (p, gv_scale (gv_cross (u, gv_add (gv_cross (u, off), gv_scale (off, turn[3]))), 2.0f));
	}
	p = gv_mad (p, d, amount);
	out_turn->x = turn[0];
	out_turn->y = turn[1];
	out_turn->z = turn[2];
	out_turn->w = turn[3];
	/* off what is near, as far as what a guide met there says anything about here */
	if (self->touches && t > 0.0f)
	{
		const gfloat grows = MIN (t / 0.12f, 1.0f) * amount;

		for (s = 0; s < 2; s++)
			for (k = 0; k < 4; k++)
			{
				const gfloat counts = grows * (1.0f - groom_smooth (COUNTS_FROM, COUNTS_TO, gv_len (gv_sub (p, gv_add (here[k], went[k])))));

				for (c = 0; c < 2 && w[k] > 0.02f && counts > 0.0f; c++)
				{
					const gfloat *ball = self->carry + (((gsize) (3 + s) * self->n + who[k]) * self->m + at + c) * 4;
					const GroomV3 way = gv_sub (p, gv_load (ball));
					const gfloat  far = gv_len (way), deep = ball[3] + LRG_GROOM_MOTION_ABOVE - far;

					if (ball[3] > 0.0f && deep > 0.0f && far > 1e-6f)
						p = gv_mad (p, way, counts * deep / far);
				}
			}
	}
	/* and out of the skin, as far as it was at rest, or a little above */
	if (_lrg_groom_field_at (&self->field, p, skin) && skin[3] < LRG_GROOM_MOTION_ABOVE)
	{
		const gfloat keep = _lrg_groom_field_at (&self->field, was, own) ? MIN (own[3], LRG_GROOM_MOTION_ABOVE) : LRG_GROOM_MOTION_ABOVE;

		if (skin[3] < keep)
			p = gv_mad (p, gv_unit_or (gv_load (skin), gv (0.0f, 1.0f, 0.0f)), keep - skin[3]);
	}
	/* under a hat it stays where that presses it */
	if (self->worn.data != NULL)
	{
		const gfloat held = held_at (self, was);

		p = gv_mix (p, was, held);
		out_turn->x *= 1.0f - held;
		out_turn->y *= 1.0f - held;
		out_turn->z *= 1.0f - held;
	}
	return p;
}

gboolean
lrg_groom_motion_move_mesh (LrgGroomMotion *self,
                            LrgMeshData    *mesh,
                            LrgGroomDetail  detail,
                            gfloat          amount)
{
	g_autofree guint *vertices = NULL;
	g_autofree gsize *indices = NULL;
	const gfloat     *uvs;
	gfloat           *p, *n;
	guint             units, i, v;

	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self) && mesh != NULL, FALSE);
	finish (self);
	units = _lrg_groom_coat_get_units (self->coat, self->layer, detail, &vertices, &indices);
	if (units == 0 || vertices[units] != lrg_mesh_data_get_n_vertices (mesh) || lrg_mesh_data_get_tangents (mesh, NULL) == NULL)
		return FALSE;
	uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	p = lrg_mesh_data_edit_positions (mesh);
	n = lrg_mesh_data_edit_normals (mesh);
	amount = CLAMP (amount, 0.0f, 1.0f);
	for (i = 0; i < units && amount > 0.0f; i++)
		for (v = vertices[i]; v < vertices[i + 1]; v++)
		{
			GroomQ turn;

			gv_store (p + (gsize) v * 3, carry_place (self, self->guides + (gsize) i * 4, self->weights + (gsize) i * 4, uvs[(gsize) v * 2],
			                                          gv_load (p + (gsize) v * 3), amount, &turn));
			gv_store (n + (gsize) v * 3, gq_turn (turn, gv_load (n + (gsize) v * 3)));
		}
	return TRUE;
}

void
lrg_groom_motion_get_report (LrgGroomMotion       *self,
                             LrgGroomMotionReport *report)
{
	g_autofree gfloat *now = NULL;
	guint              i, j;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self) && report != NULL);
	finish (self);
	memset (report, 0, sizeof *report);
	report->guides = self->n;
	report->nodes = self->n * self->m;
	report->strands = self->n_strands;
	report->asleep = self->asleep;
	report->milliseconds = self->apart_from ? self->took + self->worked : self->took;
	if (!self->settled)
		return;
	now = g_new (gfloat, (gsize) self->n * self->m * 3);
	read_guides (self, now);
	for (i = 0; i < self->n; i++)
	{
		const gfloat *a = now + (gsize) i * self->m * 3;
		const guint   nodes = self->solve->many[i];
		gdouble       is = 0.0, was = 0.0;

		for (j = 1; j < nodes; j++)
		{
			gfloat skin[4];

			is += gv_len (gv_sub (gv_load (a + j * 3), gv_load (a + j * 3 - 3)));
			was += self->solve->length[(gsize) i * self->m + j - 1] / self->solve->frame.scale;
			if (_lrg_groom_field_at (&self->field, gv_load (a + j * 3), skin))
				report->inside = MAX (report->inside, -skin[3]);
		}
		report->stretch = MAX (report->stretch, is / MAX (was, 1e-9) - 1.0);
		report->lag += gv_len (gv_sub (gv_load (a + (nodes - 1) * 3), gv_load (self->rests + ((gsize) i * self->m + nodes - 1) * 3))) / self->n;
	}
}
