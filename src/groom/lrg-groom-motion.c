/* lrg-groom-motion.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Guides are single hairs of their true thickness, weight and stiffness, so that they
 * fall, swing and hang as hair does; how it looks at rest is that of the groom.  What
 * is handed on to the other strands is only how far a guide is from where it rests: at
 * rest nothing is added, and nothing changes when somebody comes near.
 */

#include "config.h"

#include "lrg-groom-private.h"
#include "lrg-groom-live-private.h"
#include "lrg-groom-motion-private.h"
#include "../core/lrg-math3d.h"
#include "../soft/lrg-soft-thing.h"
#include "../substance/lrg-stuff.h"
#include "../substance/lrg-substance.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"

#define PART    "strands"
#define FEWEST  (5u)      /* nodes of a guide */
#define MOST    (14u)
#define FIELD   (64u)     /* cells of the distance field along its longest side */
#define BALLS    (40u)     /* most of them in a skin */
#define SMALLEST (0.006f)  /* m, of a ball worth having */
#define CELLS   (40u)     /* most cells of the density along a side */
#define WATER   (998.0)
#define WATER_THICK (1.0e-3)   /* Pa s */
#define AIR_THICK   (1.8e-5)

typedef enum
{
	K_WIND,
	K_PUSH,
	K_PUSH_FROM,
	K_RUB,
	K_TAKES,
	K_SUBSTEPS,
	K_DAMPING,
	K_COMB,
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
	{ "keeps-apart", "m/s2", 15.0, 0.0, 1000.0, "how hard hair that is pressed together to twice its density pushes apart (a guess)" },
	{ "keeps-apart-from", "1", 1.1, 0.1, 100.0, "density by that at rest from which on it does (a guess)" },
	{ "rubs", "s", 0.12, 0.001, 1e6, "in which hairs that slide past each other come to the same speed (a guess)" },
	{ "takes-along", "1", 3.0, 0.0, 100.0, "water that goes along with a hair under water, by the room it takes itself; 1 for one alone (a guess)" },
	{ "substeps", "1", 4.0, 1.0, 16.0, "parts of a step; with fewer than 4 hair gets into a head that turns fast" },
	{ "damping", "1", 1.0, 0.0, 100.0, "how fast its bending dies away, by its material" },
	{ "comb-holds", "1", 1.0, 0.0, 1.0, "how much a coat at rest looks as it was grown; 0: as it hangs by itself, on whatever is below" },
	{ "goes-round", "1", 1.0, 0.0, 1.0, "how much what blows goes round the skin, as it does round a ball, and is slow behind it (how slow is a guess); 0: it blows through" }
};

/* a ball that lies in the skin and touches it */
typedef struct
{
	gfloat           at[3];
	gfloat           radius;
	guint            collider;
	gboolean         there;
	LrgPhysicsShape *shape;
} Ball;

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
	gfloat          longest;
	gdouble         shadows;      /* m2 of hair on a m2 of skin, seen from the side */
	gdouble         k[N_K];

	LrgSoftWorld   *world;
	LrgSoftRods    *rods;
	guint          *strand;       /* number of each guide in the rods */
	gfloat         *combed;       /* 3 a node, as it was grown, in the space of the skin */
	gfloat         *rests;        /* the same where the guides come to rest */
	gfloat         *shifts;       /* 4 a node */
	guint8         *guides;       /* 4 a strand */
	gfloat         *weights;

	gboolean        settled;
	gfloat          matrix[16];

	GArray         *colliders;    /* numbers in the world */
	GArray         *balls;        /* Ball: the skin for the guides */
	GroomField3     field;
	gfloat          thick;        /* m, how deep the skin is at its deepest */
	LrgSoftAirFunc  blows;        /* somebody else's, nullable */
	gpointer        blows_data;
	GDestroyNotify  blows_destroy;
	gfloat          inverse[16];  /* of the matrix, for this step */

	LrgCoatWater   *water;
	guint          *cell;         /* of the water, by guide */
	gfloat         *wet_shown;    /* what of it the rods know, 3 a guide */
	gfloat          wind[3];
	gdouble         bath;
	gfloat          flow[3];
	gboolean        under;        /* most of it, in the last step */

	gfloat         *force;
	gfloat         *at_rest;      /* density at each node at rest */
	gfloat          dense;        /* and where it is dense, the mean of the denser half */
	gboolean        has_rest;
	gfloat         *grid;         /* density and momentum, 4 a cell corner */
	gsize           grid_size;
	guint           stamp;        /* another one after each step that moved something */
	gdouble         took;
	gboolean        is_far;       /* half the parts of a step do */
	LrgGroomGroundFunc ground;    /* nullable */
	LrgGroomGroundFunc bed;       /* nullable */
	gpointer        ground_data;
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
} FieldJob;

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
            const LrgMeshData *skin)
{
	g_autoptr(LrgMeshSurface) surface = NULL;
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
	_lrg_groom_parallel (f->n[2], 2, field_range, &job);
}

/* gradient and distance at @p; FALSE beyond the field */
static gboolean
field_at (const GroomField3 *f,
          GroomV3            p,
          gfloat            *out)
{
	const gfloat q[3] = { (p.x - f->low[0]) / f->cell, (p.y - f->low[1]) / f->cell, (p.z - f->low[2]) / f->cell };
	guint        i[3], k, c;
	gfloat       t[3];

	if (f->data == NULL)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		if (!(q[k] >= 0.0f && q[k] < (gfloat) (f->n[k] - 1)))
			return FALSE;
		i[k] = (guint) q[k];
		t[k] = q[k] - (gfloat) i[k];
	}
	memset (out, 0, 4 * sizeof *out);
	for (c = 0; c < 8; c++)
	{
		const gfloat  w = ((c & 1) ? t[0] : 1.0f - t[0]) * ((c & 2) ? t[1] : 1.0f - t[1]) * ((c & 4) ? t[2] : 1.0f - t[2]);
		const gfloat *v = f->data + 4 * (((gsize) (i[2] + (c >> 2)) * f->n[1] + i[1] + ((c >> 1) & 1)) * f->n[0] + i[0] + (c & 1));

		for (k = 0; k < 4; k++)
			out[k] += w * v[k];
	}
	return TRUE;
}

const gfloat *
_lrg_groom_motion_get_rests (LrgGroomMotion *self,
                             guint          *n_guides,
                             guint          *n_nodes)
{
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
		const GroomStrand *s = &l->strands[i];
		const GroomV3     *line = l->points + (gsize) i * l->n_points;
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

static void drop_balls (LrgGroomMotion *self);
static void go_round   (const gfloat *points, gfloat *velocities, guint n_floats, gpointer data);

static void
lrg_groom_motion_dispose (GObject *object)
{
	LrgGroomMotion *self = LRG_GROOM_MOTION (object);

	if (self->world != NULL && self->rods != NULL)
		(void) lrg_soft_world_remove (self->world, LRG_SOFT_THING (self->rods));
	if (self->blows_destroy != NULL)
		self->blows_destroy (self->blows_data);
	self->blows = NULL;
	self->blows_destroy = NULL;
	drop_balls (self);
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
	g_array_unref (self->balls);
	field_clear (&self->field);
	g_free (self->strand);
	g_free (self->combed);
	g_free (self->rests);
	g_free (self->shifts);
	g_free (self->guides);
	g_free (self->weights);
	g_free (self->cell);
	g_free (self->wet_shown);
	g_free (self->force);
	g_free (self->at_rest);
	g_free (self->grid);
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
	self->colliders = g_array_new (FALSE, FALSE, sizeof (guint));
	self->balls = g_array_new (FALSE, TRUE, sizeof (Ball));
	self->bath = -G_MAXDOUBLE;
	lrg_math3d_identity (self->matrix);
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
	self->m = CLAMP ((guint) (longest / 0.03f) + 2, FEWEST, MOST);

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
	self->force = g_new0 (gfloat, (gsize) self->n * self->m * 3);
	self->at_rest = g_new0 (gfloat, (gsize) self->n * self->m);
	self->cell = g_new0 (guint, self->n);
	self->wet_shown = g_new0 (gfloat, (gsize) self->n * 3);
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
	lrg_soft_world_set_friction (self->world, 0.3, 0.2);
	lrg_soft_world_set_air_func (self->world, go_round, self, NULL);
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
_lrg_groom_motion_get_stamp (LrgGroomMotion *self)
{
	return self->stamp;
}

/* where a ball is in the world */
static void
ball_matrix (LrgGroomMotion *self,
             const Ball     *ball,
             gfloat         *m)
{
	lrg_math3d_identity (m);
	lrg_math3d_transform_point (self->matrix, ball->at, m + 12);
}

/* The skin is somewhere else at once: one that was moved there would sweep all hair away
 * on its way. */
static void
place_skin (LrgGroomMotion *self)
{
	guint i;

	for (i = 0; i < self->balls->len; i++)
	{
		Ball  *ball = &g_array_index (self->balls, Ball, i);
		gfloat m[16];

		if (ball->there)
			(void) lrg_soft_world_remove_collider (self->world, ball->collider);
		ball_matrix (self, ball, m);
		ball->collider = lrg_soft_world_add_collider (self->world, ball->shape, m);
		ball->there = TRUE;
	}
}

static void
move_skin (LrgGroomMotion *self)
{
	guint i;

	for (i = 0; i < self->balls->len; i++)
	{
		const Ball *ball = &g_array_index (self->balls, Ball, i);
		gfloat      m[16];

		ball_matrix (self, ball, m);
		(void) lrg_soft_world_move_collider (self->world, ball->collider, m);
	}
}

/* How much of the directions round @p the skin covers, from within: 1 inside something
 * closed, 0 outside (the solid angles of its triangles, Van Oosterom and Strackee 1983).
 * Below the open neck of a head the nearest skin says "inside", and this does not. */
static gdouble
covered (const LrgMeshData *skin,
         GroomV3            p)
{
	const gfloat  *v = lrg_mesh_data_get_positions (skin, NULL);
	gsize          n, i;
	const guint32 *t = lrg_mesh_data_get_indices (skin, &n);
	gdouble        sum = 0.0;

	for (i = 0; i + 2 < n; i += 3)
	{
		const GroomV3 a = gv_sub (gv_load (v + (gsize) t[i] * 3), p), b = gv_sub (gv_load (v + (gsize) t[i + 1] * 3), p), c = gv_sub (gv_load (v + (gsize) t[i + 2] * 3), p);
		const gdouble la = gv_len (a), lb = gv_len (b), lc = gv_len (c);

		sum += 2.0 * atan2 (gv_dot (a, gv_cross (b, c)), la * lb * lc + gv_dot (a, b) * lc + gv_dot (b, c) * la + gv_dot (c, a) * lb);
	}
	return sum / (4.0 * G_PI);
}

static GroomV3
corner_of (const GroomField3 *f,
           gsize              i)
{
	return gv (f->low[0] + (gfloat) (i % f->n[0]) * f->cell, f->low[1] + (gfloat) (i / f->n[0] % f->n[1]) * f->cell,
	           f->low[2] + (gfloat) (i / f->n[0] / f->n[1]) * f->cell);
}

/* Fills the inside of the skin with balls, each where it reaches farthest out of those
 * before and is itself large.  A head and a collar take two dozen, and a ball costs next to
 * nothing to touch. */
static void
make_balls (LrgGroomMotion    *self,
            const LrgMeshData *skin)
{
	const GroomField3 *f = &self->field;
	const gsize        n = (gsize) f->n[0] * f->n[1] * f->n[2];
	g_autofree gfloat *room = NULL, *worth = NULL;
	const gfloat       under = 0.002f;     /* below the skin, so that no root is in one */
	guint              turn, k;
	gsize              i;

	if (f->data == NULL)
		return;
	room = g_new (gfloat, n);
	worth = g_new (gfloat, n);
	for (i = 0; i < n; i++)
	{
		const GroomV3 at = corner_of (f, i);
		gfloat        nearest = G_MAXFLOAT;

		room[i] = -f->data[i * 4 + 3];
		worth[i] = 0.0f;
		if (!(room[i] > SMALLEST))
			continue;
		/* hair that grows below a collar does not begin in what the collar fills */
		for (k = 0; k < self->n; k++)
			room[i] = MIN (room[i], gv_len (gv_sub (gv_load (self->combed + (gsize) k * self->m * 3), at)) + 0.5f * under);
		/* only where hair could come */
		for (k = 0; k < self->n * self->m; k++)
			nearest = MIN (nearest, gv_len (gv_sub (gv_load (self->combed + (gsize) k * 3), at)));
		if (room[i] > SMALLEST && nearest < room[i] + 0.06f)
			worth[i] = room[i];
	}
	for (turn = 0; turn < 8 * BALLS && self->balls->len < BALLS; turn++)
	{
		gsize   best = 0;
		Ball    ball;
		GroomV3 at;

		for (i = 1; i < n; i++)
			if (worth[i] > worth[best])
				best = i;
		if (!(worth[best] > 0.006f))
			break;
		at = corner_of (f, best);
		if (covered (skin, at) < 0.6)
		{
			worth[best] = 0.0f;
			continue;
		}
		memset (&ball, 0, sizeof ball);
		gv_store (ball.at, at);
		ball.radius = room[best] - under;
		ball.shape = lrg_physics_shape_new_sphere (ball.radius);
		g_array_append_val (self->balls, ball);
		/* what is left of the others: as far as they reach out of this one */
		for (i = 0; i < n; i++)
			if (worth[i] > 0.0f)
				worth[i] = MIN (worth[i], gv_len (gv_sub (corner_of (f, i), at)) + room[i] - room[best]);
		worth[best] = 0.0f;
	}
}

static void
drop_balls (LrgGroomMotion *self)
{
	guint i;

	for (i = 0; i < self->balls->len; i++)
	{
		Ball *ball = &g_array_index (self->balls, Ball, i);

		if (ball->there && self->world != NULL)
			(void) lrg_soft_world_remove_collider (self->world, ball->collider);
		g_object_unref (ball->shape);
	}
	g_array_set_size (self->balls, 0);
}

void
lrg_groom_motion_set_skin (LrgGroomMotion    *self,
                           const LrgMeshData *skin)
{
	gsize i;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	drop_balls (self);
	field_clear (&self->field);
	self->settled = FALSE;
	if (skin == NULL || lrg_mesh_data_get_n_vertices (skin) == 0)
		return;
	field_make (&self->field, skin);
	self->thick = 0.0f;
	for (i = 0; self->field.data != NULL && i < (gsize) self->field.n[0] * self->field.n[1] * self->field.n[2]; i++)
		self->thick = MAX (self->thick, -self->field.data[i * 4 + 3]);
	make_balls (self, skin);
	place_skin (self);
}

guint
lrg_groom_motion_add_collider (LrgGroomMotion  *self,
                               LrgPhysicsShape *shape,
                               const gfloat    *matrix)
{
	guint number;

	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), 0);
	g_return_val_if_fail (shape != NULL && matrix != NULL, 0);
	number = lrg_soft_world_add_collider (self->world, shape, matrix);
	g_array_append_val (self->colliders, number);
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
	return collider < self->colliders->len && lrg_soft_world_move_collider (self->world, g_array_index (self->colliders, guint, collider), matrix);
}

void
lrg_groom_motion_set_owner (LrgGroomMotion *self,
                            GObject        *thing)
{
	guint i;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self));
	g_return_if_fail (thing == NULL || G_IS_OBJECT (thing));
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
	if (!g_set_object (&self->water, water))
		return;
	l = _lrg_groom_coat_peek_layer (self->coat, self->layer);
	for (i = 0; i < self->n; i++)
	{
		gfloat root[3];

		gv_store (root, l->strands[i].root);
		self->cell[i] = water != NULL ? lrg_condition_surface_find_cell (lrg_coat_water_get_surface (water), root) : 0;
		self->wet_shown[i * 3] = -1.0f;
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
	self->bath = isnan (level) ? -G_MAXDOUBLE : level;
	if (flow != NULL)
		memcpy (self->flow, flow, sizeof self->flow);
	else
		memset (self->flow, 0, sizeof self->flow);
}

/* ==========================================================================
 * Steps
 * ========================================================================== */

/* What water makes of each guide: weight, softness.  Returns by how much less the wind
 * takes hold of it, the mean. */
static gdouble
take_water (LrgGroomMotion *self)
{
	const gdouble line = self->density * G_PI * self->radius * self->radius;
	const gdouble pushed = WATER * G_PI * self->radius * self->radius;
	gdouble       hold = 0.0;
	guint         i;

	for (i = 0; i < self->n; i++)
	{
		LrgCoatLook look = { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f };
		gfloat     *shown = self->wet_shown + (gsize) i * 3;

		if (self->water != NULL)
			lrg_coat_water_get_look (self->water, self->cell[i], &look);
		/* a coat that has fallen together shows half as much (a guess) */
		hold += 1.0 - 0.5 * look.clump;
		if (fabsf (shown[0] - look.heavy) < 0.01f && fabsf (shown[1] - look.soft) < 0.01f && shown[2] == (self->under ? 1.0f : 0.0f))
			continue;
		{
			/* under water a hair takes as much water along as it is large */
			const gfloat more = (gfloat) (line * (look.heavy - 1.0) + (self->under ? self->k[K_TAKES] * pushed : 0.0));

			(void) lrg_soft_rods_set_extra_mass (self->rods, self->strand[i], &more, 1);
			(void) lrg_soft_rods_set_softness (self->rods, self->strand[i], MAX (look.soft, 0.05f), 1.0 - 0.4 * (1.0 - CLAMP (look.soft, 0.0f, 1.0f)));
		}
		shown[0] = look.heavy;
		shown[1] = look.soft;
		shown[2] = self->under ? 1.0f : 0.0f;
	}
	return hold / self->n;
}

/* Hair on hair (after Petrovic, Henne and Anderson 2005): each node adds itself and its
 * speed to a grid; where it is denser than at rest they are pushed apart, and all are
 * drawn to the speed round them. */
static void
push_apart (LrgGroomMotion *self,
            const gfloat   *p,
            const gfloat   *v,
            guint           n,
            gboolean        only_rest)
{
	const gdouble line = self->density * G_PI * self->radius * self->radius;
	gfloat        lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	const GroomCoatLayer *l = _lrg_groom_coat_peek_layer (self->coat, self->layer);
	gfloat        cell;
	guint         d[3], i, k, c;
	gsize         size;

	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], p[i * 3 + k]);
			hi[k] = MAX (hi[k], p[i * 3 + k]);
		}
	/* as wide as there are three guides in it */
	cell = (gfloat) MAX (1.8 * sqrt (l->area / self->n), 0.004);
	for (k = 0; k < 3; k++)
		cell = MAX (cell, (hi[k] - lo[k]) / (gfloat) (CELLS - 3));
	for (k = 0; k < 3; k++)
	{
		lo[k] -= cell;
		d[k] = MIN ((guint) ((hi[k] - lo[k]) / cell) + 3, CELLS);
	}
	size = (gsize) d[0] * d[1] * d[2] * 4;
	if (size > self->grid_size)
	{
		g_free (self->grid);
		self->grid = g_new (gfloat, size);
		self->grid_size = size;
	}
	memset (self->grid, 0, size * sizeof (gfloat));
	for (i = 0; i < n; i++)
	{
		const gfloat q[3] = { (p[i * 3] - lo[0]) / cell, (p[i * 3 + 1] - lo[1]) / cell, (p[i * 3 + 2] - lo[2]) / cell };
		const guint  a[3] = { MIN ((guint) q[0], d[0] - 2), MIN ((guint) q[1], d[1] - 2), MIN ((guint) q[2], d[2] - 2) };

		for (c = 0; c < 8; c++)
		{
			const gfloat w = ((c & 1) ? q[0] - a[0] : 1.0f - q[0] + a[0]) * ((c & 2) ? q[1] - a[1] : 1.0f - q[1] + a[1]) * ((c & 4) ? q[2] - a[2] : 1.0f - q[2] + a[2]);
			gfloat      *g = self->grid + 4 * (((gsize) (a[2] + (c >> 2)) * d[1] + a[1] + ((c >> 1) & 1)) * d[0] + a[0] + (c & 1));

			g[0] += w;
			for (k = 0; k < 3; k++)
				g[k + 1] += w * v[i * 3 + k];
		}
	}
	for (i = 0; i < n; i++)
	{
		const gfloat q[3] = { (p[i * 3] - lo[0]) / cell, (p[i * 3 + 1] - lo[1]) / cell, (p[i * 3 + 2] - lo[2]) / cell };
		const guint  a[3] = { MIN ((guint) q[0], d[0] - 2), MIN ((guint) q[1], d[1] - 2), MIN ((guint) q[2], d[2] - 2) };
		gfloat       rho = 0.0f, mean[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 0.0f, 0.0f };
		gfloat       heavy = MAX (self->wet_shown[(i / self->m) * 3], 1.0f);
		gdouble      steep, push;

		for (c = 0; c < 8; c++)
		{
			const gfloat  x = (c & 1) ? q[0] - a[0] : 1.0f - q[0] + a[0], y = (c & 2) ? q[1] - a[1] : 1.0f - q[1] + a[1], z = (c & 4) ? q[2] - a[2] : 1.0f - q[2] + a[2];
			const gfloat *g = self->grid + 4 * (((gsize) (a[2] + (c >> 2)) * d[1] + a[1] + ((c >> 1) & 1)) * d[0] + a[0] + (c & 1));

			rho += x * y * z * g[0];
			for (k = 0; k < 3; k++)
				mean[k] += x * y * z * g[k + 1];
			up[0] += ((c & 1) ? 1.0f : -1.0f) * y * z * g[0];
			up[1] += ((c & 2) ? 1.0f : -1.0f) * x * z * g[0];
			up[2] += ((c & 4) ? 1.0f : -1.0f) * x * y * g[0];
		}
		if (only_rest)
		{
			self->at_rest[i] = rho;
			continue;
		}
		if (i % self->m == 0)
			continue;
		steep = sqrt (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
		push = self->k[K_PUSH] * CLAMP (rho / MAX (MAX (self->at_rest[i], self->dense), 1e-3f) - self->k[K_PUSH_FROM], 0.0, 1.0);
		for (k = 0; k < 3; k++)
		{
			gdouble a_k = CLAMP ((mean[k] / MAX (rho, 1e-6f) - v[i * 3 + k]) / self->k[K_RUB], -100.0, 100.0);

			if (steep > 1e-6)
				a_k -= push * up[k] / steep;
			self->force[i * 3 + k] += (gfloat) (line * heavy * a_k);
		}
	}
}

/* The width the solver has to take a hair for, so that it feels @share of what a round bar
 * feels in something that is @thick (Pa s) and @dense, at @speed.  The solver's own law
 * goes by air, and a thinner bar has more drag by its width. */
static gdouble
width_for (LrgGroomMotion *self,
           gdouble         share,
           gdouble         dense,
           gdouble         thick,
           gdouble         speed)
{
	const gdouble by = dense * MAX (speed, 0.05) * 2.0 * self->radius;
	const gdouble wanted = share * (1.0 + 10.0 / pow (MAX (by / thick, 1e-3), 2.0 / 3.0));
	gdouble       low = -30.0, high = 10.0;
	guint         i;

	for (i = 0; i < 40; i++)
	{
		const gdouble w = exp (0.5 * (low + high));

		if (w * (1.0 + 10.0 / pow (MAX (by * w / AIR_THICK, 1e-3), 2.0 / 3.0)) < wanted)
			low = log (w);
		else
			high = log (w);
	}
	return exp (0.5 * (low + high));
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
		if (!field_at (f, gv_load (near_by), skin))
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

static void
one_step (LrgGroomMotion *self,
          gdouble         dt,
          gboolean        settling)
{
	const gfloat *p, *v;
	guint         n = 0, i, below = 0;
	gdouble       hold, reaches;
	gboolean      was = self->under;

	if (!lrg_math3d_invert (self->matrix, self->inverse))
		lrg_math3d_identity (self->inverse);
	p = lrg_soft_thing_get_points (LRG_SOFT_THING (self->rods), &n);
	v = lrg_soft_thing_get_velocities (LRG_SOFT_THING (self->rods), NULL);
	/* somebody cut a guide: its rest is not ours any more */
	n = MIN (n / 3, self->n * self->m);
	memset (self->force, 0, (gsize) self->n * self->m * 3 * sizeof (gfloat));
	for (i = 0; i < n; i++)
		below += p[i * 3 + 1] < self->bath;
	self->under = below * 2 > n;
	hold = take_water (self);
	for (i = 0; self->under && i < n; i++)
		if (p[i * 3 + 1] < self->bath)
			self->force[i * 3 + 1] += (gfloat) (WATER * G_PI * self->radius * self->radius * 9.81);
	if (!settling && self->has_rest)
		push_apart (self, p, v, n, FALSE);
	(void) lrg_soft_rods_set_force (self->rods, self->force, self->n * self->m * 3);
	/* hair stands behind hair.  A coat feels the wind as a body of its size does, and that
	 * is shared by all its hairs */
	reaches = settling ? 1.0 : MIN (self->k[K_WIND] / MAX (self->shadows, 1e-6), 1.0);
	if (self->under)
	{
		/* in water it opens, and more of it goes through: the root of that (a guess) */
		lrg_soft_world_set_air (self->world, WATER, NULL);
		lrg_soft_rods_set_drag (self->rods, width_for (self, sqrt (reaches), WATER, WATER_THICK, gv_len (gv_load (self->flow))));
	}
	else
	{
		lrg_soft_world_set_air (self->world, 1.2, NULL);
		lrg_soft_rods_set_drag (self->rods, reaches > 0.0 ? width_for (self, reaches * hold, 1.2, AIR_THICK, gv_len (gv_load (self->wind))) : 0.0);
	}
	if (was != self->under || self->wind[0] != 0.0f || self->wind[1] != 0.0f || self->wind[2] != 0.0f)
		lrg_soft_thing_wake (LRG_SOFT_THING (self->rods));
	lrg_soft_world_step (self->world, dt);
}

/* where the guides are now, in the space of the skin */
static void
read_guides (LrgGroomMotion *self,
             gfloat         *out)
{
	const gfloat *p = lrg_soft_thing_get_points (LRG_SOFT_THING (self->rods), NULL);
	gfloat        inverse[16];
	guint         i, j;

	if (!lrg_math3d_invert (self->matrix, inverse))
		return;
	for (i = 0; i < self->n; i++)
	{
		guint first = 0, many = 0;

		if (!lrg_soft_rods_get_strand (self->rods, self->strand[i], &first, &many) || many == 0)
			continue;
		/* a guide that was cut has fewer nodes; what follows beyond hangs on its last one */
		for (j = 0; j < self->m; j++)
			lrg_math3d_transform_point (inverse, p + (gsize) (first + MIN (j, many - 1)) * 3, out + ((gsize) i * self->m + j) * 3);
	}
}

void
_lrg_groom_motion_set_ground (LrgGroomMotion     *self,
                              LrgGroomGroundFunc  seen,
                              LrgGroomGroundFunc  bed,
                              gpointer            data)
{
	self->ground = seen;
	self->bed = bed;
	self->ground_data = data;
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

guint
_lrg_groom_motion_put_ball (LrgGroomMotion  *self,
                            guint            number,
                            LrgPhysicsShape *shape,
                            const gfloat    *position,
                            gboolean         jumped)
{
	gfloat m[16];

	lrg_math3d_identity (m);
	memcpy (m + 12, position, 3 * sizeof *m);
	if (number != 0 && !jumped && lrg_soft_world_move_collider (self->world, number, m))
		return number;
	if (number != 0)
		(void) lrg_soft_world_remove_collider (self->world, number);
	return lrg_soft_world_add_collider (self->world, shape, m);
}

void
_lrg_groom_motion_take_ball (LrgGroomMotion *self,
                             guint           number)
{
	if (number != 0)
		(void) lrg_soft_world_remove_collider (self->world, number);
}

/* Guides that got into a pillow are put on it, each piece as long as it is.  They are at rest
 * then: hair that lies on cloth does not slide. */
static void
lie_on_bed (LrgGroomMotion *self)
{
	const gfloat *p = lrg_soft_thing_get_points (LRG_SOFT_THING (self->rods), NULL);
	guint         i, j, k, turn;

	for (i = 0; i < self->n; i++)
	{
		gfloat   line[3 * MOST];
		guint    first = 0, many = 0;
		gboolean any = FALSE;

		if (!lrg_soft_rods_get_strand (self->rods, self->strand[i], &first, &many) || many < 2 || many > MOST)
			continue;
		memcpy (line, p + 3 * (gsize) first, 3 * many * sizeof (gfloat));
		for (turn = 0; turn < 3; turn++)
		{
			gboolean pushed = FALSE;

			for (j = 1; j < many; j++)
			{
				gfloat push[3];

				if (!self->bed (line + 3 * j, LRG_GROOM_MOTION_ABOVE, push, self->ground_data))
					continue;
				pushed = any = TRUE;
				for (k = 0; k < 3; k++)
					line[3 * j + k] += push[k];
			}
			if (!pushed)
				break;
			/* from the root on, as long as it was grown */
			for (j = 1; j < many; j++)
			{
				const gfloat *c = self->combed + 3 * ((gsize) i * self->m + j);
				const gfloat  length = gv_len (gv_sub (gv_load (c), gv_load (c - 3)));
				const GroomV3 from = gv_load (line + 3 * j - 3), way = gv_sub (gv_load (line + 3 * j), from);

				gv_store (line + 3 * j, gv_mad (from, way, length / MAX (gv_len (way), 1e-6f)));
			}
		}
		if (any)
			(void) lrg_soft_rods_place (self->rods, self->strand[i], line, many);
	}
}

/* what is seen lies on what the guides lie on: balls have gaps between them */
static void
lift_shifts (LrgGroomMotion *self)
{
	gfloat inverse[16];
	guint  i, k;

	if (!lrg_math3d_invert (self->matrix, inverse))
		return;
	for (i = 0; i < self->n * self->m; i++)
	{
		gfloat *shift = self->shifts + (gsize) i * 4;
		gfloat  at[3], world[3], push[3], own[3];

		if (i % self->m == 0)
			continue;
		for (k = 0; k < 3; k++)
			at[k] = self->combed[(gsize) i * 3 + k] + shift[k];
		lrg_math3d_transform_point (self->matrix, at, world);
		if (!self->ground (world, LRG_GROOM_MOTION_ABOVE, push, self->ground_data))
			continue;
		lrg_math3d_transform_direction (inverse, push, own);
		for (k = 0; k < 3; k++)
			shift[k] += own[k];
	}
}

static void
set_quality (LrgGroomMotion *self)
{
	const guint parts = (guint) (self->k[K_SUBSTEPS] + 0.5);

	lrg_soft_world_set_quality (self->world, self->is_far ? MAX (parts / 2, 1) : parts, 60);
}

void
_lrg_groom_motion_set_far (LrgGroomMotion *self,
                           gboolean        is_far)
{
	if (self->is_far == is_far)
		return;
	self->is_far = is_far;
	if (self->settled)
		set_quality (self);
}

static void
settle (LrgGroomMotion *self)
{
	const gfloat     *p;
	g_autofree gfloat *world = g_new (gfloat, (gsize) self->m * 3);
	LrgCoatWater     *water = self->water;
	const gdouble     bath = self->bath;
	const gfloat      wind[3] = { self->wind[0], self->wind[1], self->wind[2] };
	guint             i, j, n;

	/* dry, in still air: that is how it was combed */
	self->water = NULL;
	self->bath = -G_MAXDOUBLE;
	memset (self->wind, 0, sizeof self->wind);
	lrg_soft_rods_jump_frame (self->rods, 0, self->matrix);
	for (i = 0; i < self->n; i++)
	{
		for (j = 0; j < self->m; j++)
			lrg_math3d_transform_point (self->matrix, self->combed + ((gsize) i * self->m + j) * 3, world + (gsize) j * 3);
		(void) lrg_soft_rods_place (self->rods, self->strand[i], world, self->m);
	}
	place_skin (self);
	lrg_soft_world_set_laws (self->world, 1.0, 0.0, 0.0);
	lrg_soft_world_set_quality (self->world, 4, 60);
	for (i = 0; i < 240; i++)
		one_step (self, 1.0 / 60.0, TRUE);
	read_guides (self, self->rests);
	p = lrg_soft_thing_get_points (LRG_SOFT_THING (self->rods), &n);
	push_apart (self, p, lrg_soft_thing_get_velocities (LRG_SOFT_THING (self->rods), NULL), MIN (n / 3, self->n * self->m), TRUE);
	{
		gfloat mean = 0.0f, sum = 0.0f;
		guint  over = 0;

		for (i = 0; i < self->n * self->m; i++)
			mean += self->at_rest[i] / (gfloat) (self->n * self->m);
		for (i = 0; i < self->n * self->m; i++)
			if (self->at_rest[i] > mean)
			{
				sum += self->at_rest[i];
				over++;
			}
		self->dense = sum / (gfloat) MAX (over, 1);
	}
	self->has_rest = TRUE;
	self->settled = TRUE;
	self->water = water;
	self->bath = bath;
	memcpy (self->wind, wind, sizeof wind);
	for (i = 0; i < self->n; i++)
		self->wet_shown[i * 3] = -1.0f;
	/* a rod that settles does not yield: hair is too thin for that */
	lrg_soft_world_set_laws (self->world, self->k[K_DAMPING], 0.0, 0.0);
	set_quality (self);
}

void
lrg_groom_motion_step (LrgGroomMotion *self,
                       const gfloat   *matrix,
                       gdouble         dt)
{
	const gint64       start = g_get_monotonic_time ();
	g_autofree gfloat *now = NULL;
	gfloat             moved;
	guint              i, k;

	g_return_if_fail (LRG_IS_GROOM_MOTION (self) && matrix != NULL);
	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return;
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	moved = fabsf (matrix[12] - self->matrix[12]) + fabsf (matrix[13] - self->matrix[13]) + fabsf (matrix[14] - self->matrix[14]);
	memcpy (self->matrix, matrix, sizeof self->matrix);
	if (!self->settled)
		settle (self);
	else if (moved > 1.0f)
	{
		lrg_soft_rods_jump_frame (self->rods, 0, matrix);
		place_skin (self);
	}
	else
	{
		lrg_soft_rods_set_frame (self->rods, 0, matrix);
		move_skin (self);
	}
	one_step (self, MIN (dt, 0.1), FALSE);
	if (self->bed != NULL)
		lie_on_bed (self);
	now = g_new0 (gfloat, (gsize) self->n * self->m * 3);
	read_guides (self, now);
	/* At rest a strand is where it was combed, though left alone it hangs otherwise: a comb
	 * and what lies below hold it.  Once it has gone a few centimetres that is over, and
	 * it is where the solver has it. */
	for (i = 0; i < self->n * self->m; i++)
	{
		const GroomV3 off = gv_sub (gv_load (now + (gsize) i * 3), gv_load (self->rests + (gsize) i * 3));
		const gfloat  loose = MAX (groom_smooth (0.004f, 0.05f, gv_len (off)), 1.0f - (gfloat) self->k[K_COMB]);

		for (k = 0; k < 3; k++)
			self->shifts[i * 4 + k] = i % self->m == 0 ? 0.0f :
			                          now[i * 3 + k] - self->rests[i * 3 + k] + loose * (self->rests[i * 3 + k] - self->combed[i * 3 + k]);
	}
	if (self->ground != NULL)
		lift_shifts (self);
	self->stamp++;
	self->took = (g_get_monotonic_time () - start) / 1000.0;
}

const gfloat *
lrg_groom_motion_get_shifts (LrgGroomMotion *self,
                             guint          *n_guides,
                             guint          *n_nodes)
{
	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self), NULL);
	g_return_val_if_fail (n_guides != NULL && n_nodes != NULL, NULL);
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

/* Keep in step with the vertex shader of LrgGroomComponent. */
static GroomV3
shift_at (LrgGroomMotion *self,
          guint           strand,
          gfloat          t)
{
	const guint8 *who = self->guides + (gsize) strand * 4;
	const gfloat *much = self->weights + (gsize) strand * 4;
	const gfloat  f = CLAMP (t, 0.0f, 1.0f) * (gfloat) (self->m - 1);
	const guint   at = MIN ((guint) f, self->m - 2);
	GroomV3       sum = gv (0.0f, 0.0f, 0.0f);
	guint         k;

	for (k = 0; k < 4; k++)
	{
		const gfloat *a = self->shifts + ((gsize) who[k] * self->m + at) * 4;

		sum = gv_mad (sum, gv_mix (gv_load (a), gv_load (a + 4), f - (gfloat) at), much[k]);
	}
	return sum;
}

gboolean
lrg_groom_motion_move_mesh (LrgGroomMotion *self,
                            LrgMeshData    *mesh,
                            LrgGroomDetail  detail,
                            gfloat          amount)
{
	g_autofree guint *vertices = NULL;
	g_autofree gsize *indices = NULL;
	const gfloat     *uvs, *tangents;
	gfloat           *p, *n;
	guint             units, i, v;

	g_return_val_if_fail (LRG_IS_GROOM_MOTION (self) && mesh != NULL, FALSE);
	units = _lrg_groom_coat_get_units (self->coat, self->layer, detail, &vertices, &indices);
	if (units == 0 || vertices[units] != lrg_mesh_data_get_n_vertices (mesh) || lrg_mesh_data_get_tangents (mesh, NULL) == NULL)
		return FALSE;
	uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	tangents = lrg_mesh_data_get_tangents (mesh, NULL);
	p = lrg_mesh_data_edit_positions (mesh);
	n = lrg_mesh_data_edit_normals (mesh);
	amount = CLAMP (amount, 0.0f, 1.0f);
	for (i = 0; i < units; i++)
	{
		for (v = vertices[i]; v < vertices[i + 1]; v++)
		{
			const gfloat  t = uvs[(gsize) v * 2];
			const GroomV3 way = gv_load (tangents + (gsize) v * 4);
			const GroomV3 d = gv_scale (shift_at (self, i, t), amount);
			const GroomV3 e = gv_scale (gv_sub (shift_at (self, i, t + 0.05f), shift_at (self, i, t - 0.05f)), amount / (0.1f * MAX (self->longest, 1e-4f)));
			GroomV3       q = gv_add (gv_load (p + (gsize) v * 3), d);
			gfloat        skin[4];

			/* out of the skin and a little above, only as far as the motion moved it */
			if (field_at (&self->field, q, skin) && skin[3] < LRG_GROOM_MOTION_ABOVE)
				q = gv_mad (q, gv_load (skin), MIN (LRG_GROOM_MOTION_ABOVE - skin[3], gv_len (d)));
			gv_store (p + (gsize) v * 3, q);
			gv_store (n + (gsize) v * 3, gv_carry (gv_load (n + (gsize) v * 3), way, gv_unit_or (gv_add (way, e), way)));
		}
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
	memset (report, 0, sizeof *report);
	report->guides = self->n;
	report->nodes = self->n * self->m;
	report->strands = self->n_strands;
	report->asleep = lrg_soft_thing_is_asleep (LRG_SOFT_THING (self->rods));
	report->milliseconds = self->took;
	now = (gfloat *) g_memdup2 (self->combed, (gsize) self->n * self->m * 3 * sizeof (gfloat));
	read_guides (self, now);
	for (i = 0; i < self->n; i++)
	{
		const gfloat *a = now + (gsize) i * self->m * 3, *b = self->combed + (gsize) i * self->m * 3;
		gdouble       is = 0.0, was = 0.0;

		for (j = 1; j < self->m; j++)
		{
			gfloat skin[4];

			is += gv_len (gv_sub (gv_load (a + j * 3), gv_load (a + j * 3 - 3)));
			was += gv_len (gv_sub (gv_load (b + j * 3), gv_load (b + j * 3 - 3)));
			if (field_at (&self->field, gv_load (a + j * 3), skin))
				report->inside = MAX (report->inside, -skin[3]);
		}
		report->stretch = MAX (report->stretch, is / MAX (was, 1e-9) - 1.0);
		/* from where it hangs by itself, not from how it was combed */
		if (self->settled)
			report->lag += gv_len (gv_sub (gv_load (a + (self->m - 1) * 3), gv_load (self->rests + ((gsize) (i + 1) * self->m - 1) * 3))) / self->n;
	}
}
