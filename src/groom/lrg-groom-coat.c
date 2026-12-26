/* lrg-groom-coat.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomCoat: posing, meshes, card textures, instances, wind.
 */

#include "lrg-groom-component-private.h"
#include "lrg-groom-private.h"
#include "lrg-groom-wear-private.h"
#include "lrg-hair-style-private.h"
#include "lrg-groom-live-private.h"
#include <raylib.h>
#include "../scene/lrg-mesh-data-bytes-private.h"
#include "../graphics/lrg-gpu-thread-private.h"

struct _LrgGroomCoat
{
	GObject      parent_instance;

	LrgMeshData *skin;     /* what it is rooted in, in this pose */
	GPtrArray   *layers;   /* GroomCoatLayer */
	guint64      serial;   /* only equal coats from files have the same */
	LrgAssetKey *key;      /* what it was made from, NULL when that is not known */
};

G_DEFINE_FINAL_TYPE (LrgGroomCoat, lrg_groom_coat, G_TYPE_OBJECT)

/* simplified hair keeps one strand in this many, wider */
#define SIMPLE_STRANDS (6)
#define SIMPLE_SEGMENTS (6)

/* a card stands for this many strands */
#define CARD_STRANDS (10)
#define CARD_SEGMENTS (10)

void
_lrg_groom_coat_layer_free (GroomCoatLayer *layer)
{
	if (layer == NULL)
		return;
	g_free (layer->name);
	g_free (layer->strands);
	g_free (layer->points);
	g_free (layer->ups);
	g_free (layer->cover);
	g_free (layer->looks);
	g_clear_pointer (&layer->ties, g_array_unref);
	g_clear_object (&layer->feather);
	g_clear_object (&layer->texture);
	g_free (layer);
}

static void
lrg_groom_coat_finalize (GObject *object)
{
	LrgGroomCoat *self = LRG_GROOM_COAT (object);

	g_clear_pointer (&self->skin, lrg_mesh_data_free);
	g_clear_pointer (&self->layers, g_ptr_array_unref);
	g_clear_pointer (&self->key, lrg_asset_key_free);
	G_OBJECT_CLASS (lrg_groom_coat_parent_class)->finalize (object);
}

static void
lrg_groom_coat_class_init (LrgGroomCoatClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_groom_coat_finalize;
}

static void
lrg_groom_coat_init (LrgGroomCoat *self)
{
	static GMutex  lock;
	static guint64 last = 0;

	g_mutex_lock (&lock);
	self->serial = ++last;
	g_mutex_unlock (&lock);
}

/* The number of the strands of a layer: the same as long as they and their
 * colours cannot have changed, 0 when a texture somebody may edit colours
 * them. */
guint64
_lrg_groom_coat_get_layer_serial (LrgGroomCoat *self,
                                  guint         layer)
{
	GroomCoatLayer *l = layer < self->layers->len ? (GroomCoatLayer *) g_ptr_array_index (self->layers, layer) : NULL;

	return l != NULL && l->texture == NULL ? self->serial : 0;
}

/* like lrg_groom_coat_tint_skin(), with the means */
void
_lrg_groom_coat_get_tint (LrgGroomCoat *self,
                          gfloat       *out)
{
	guint i, k, v;

	out[0] = out[1] = out[2] = out[3] = 0.0f;
	for (i = 0; i < self->layers->len; i++)
	{
		GroomCoatLayer *l = (GroomCoatLayer *) g_ptr_array_index (self->layers, i);
		const gfloat   *tint = l->feather != NULL ? l->feather->middle_color : l->root_color;
		gdouble         sum = 0.0;
		gfloat          share, whole;

		if (l->cover == NULL || l->n_cover == 0)
			continue;
		for (v = 0; v < l->n_cover; v++)
			sum += (gdouble) l->cover[v];
		share = CLAMP ((gfloat) (sum / l->n_cover), 0.0f, 1.0f);
		whole = share + out[3] * (1.0f - share);
		if (whole <= 0.0f)
			continue;
		for (k = 0; k < 3; k++)
			out[k] = (tint[k] * 0.8f * share + out[k] * out[3] * (1.0f - share)) / whole;
		out[3] = whole;
	}
}

/* takes @layers */
LrgGroomCoat *
_lrg_groom_coat_new (const LrgMeshData *skin,
                     GPtrArray         *layers)
{
	LrgGroomCoat *self = (LrgGroomCoat *) g_object_new (LRG_TYPE_GROOM_COAT, NULL);

	self->skin = lrg_mesh_data_copy (skin);
	self->layers = layers;
	return self;
}

static GroomCoatLayer *
get_layer (LrgGroomCoat *self,
           guint         layer)
{
	return layer < self->layers->len ? (GroomCoatLayer *) g_ptr_array_index (self->layers, layer) : NULL;
}

guint
lrg_groom_coat_get_n_layers (LrgGroomCoat *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), 0);
	return self->layers->len;
}

const gchar *
lrg_groom_coat_get_layer_name (LrgGroomCoat *self,
                               guint         layer)
{
	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	g_return_val_if_fail (layer < self->layers->len, NULL);
	return get_layer (self, layer)->name;
}

LrgGroomKind
lrg_groom_coat_get_layer_kind (LrgGroomCoat *self,
                               guint         layer)
{
	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), LRG_GROOM_KIND_HAIR);
	g_return_val_if_fail (layer < self->layers->len, LRG_GROOM_KIND_HAIR);
	return (LrgGroomKind) get_layer (self, layer)->kind;
}

guint
lrg_groom_coat_get_n_strands (LrgGroomCoat *self,
                              guint         layer)
{
	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), 0);
	g_return_val_if_fail (layer < self->layers->len, 0);
	return get_layer (self, layer)->n_strands;
}

const gfloat *
lrg_groom_coat_get_strand (LrgGroomCoat *self,
                           guint         layer,
                           guint         strand,
                           gsize        *n_floats)
{
	GroomCoatLayer *l;

	if (n_floats != NULL)
		*n_floats = 0;
	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	l = get_layer (self, layer);
	if (l == NULL || strand >= l->n_strands)
		return NULL;
	if (n_floats != NULL)
		*n_floats = (gsize) l->n_points * 3;
	return &l->points[(gsize) strand * l->n_points].x;
}

/* ==========================================================================
 * Pose
 * ========================================================================== */

typedef struct
{
	GroomV3 origin;
	GroomV3 along;
	GroomV3 up;
	GroomV3 side;
} Frame;

/* The frame of the skin at a point: the smooth normal and the triangle's
 * first edge. */
static Frame
skin_frame (const LrgMeshData *skin,
            guint              triangle,
            gfloat             u,
            gfloat             v)
{
	const gfloat  *pos = lrg_mesh_data_get_positions (skin, NULL);
	const guint32 *idx = lrg_mesh_data_get_indices (skin, NULL) + (gsize) triangle * 3;
	GroomV3        a = gv_load (pos + (gsize) idx[0] * 3);
	GroomV3        b = gv_load (pos + (gsize) idx[1] * 3);
	GroomV3        c = gv_load (pos + (gsize) idx[2] * 3);
	GroomV3        face = gv_unit_or (gv_cross (gv_sub (b, a), gv_sub (c, a)), gv (0.0f, 1.0f, 0.0f));
	gfloat         n[4];
	Frame          f;

	f.origin = gv_mad (gv_mad (gv_scale (a, 1.0f - u - v), b, u), c, v);
	f.up = face;
	if (lrg_mesh_data_interpolate (skin, LRG_MESH_ATTRIBUTE_NORMAL, triangle, u, v, n) &&
	    lrg_mesh_data_has_attribute (skin, LRG_MESH_ATTRIBUTE_NORMAL))
		f.up = gv_unit_or (gv_load (n), face);
	f.along = gv_unit_or (gv_reject (gv_sub (b, a), f.up), gv_perp (f.up));
	f.side = gv_cross (f.along, f.up);
	return f;
}

/* from one frame to another, as a direction */
static GroomV3
turn_between (const Frame *from,
              const Frame *to,
              GroomV3      d)
{
	return gv_add (gv_add (gv_scale (to->along, gv_dot (d, from->along)), gv_scale (to->up, gv_dot (d, from->up))),
	               gv_scale (to->side, gv_dot (d, from->side)));
}

typedef struct
{
	const LrgMeshData *rest;
	const LrgMeshData *posed;
	GroomCoatLayer    *layer;
} PoseJob;

static void
pose_range (guint    first,
            guint    end,
            gpointer data)
{
	PoseJob *job = (PoseJob *) data;
	guint    i;
	guint    j;

	for (i = first; i < end; i++)
	{
		GroomStrand *s = &job->layer->strands[i];
		Frame        from = skin_frame (job->rest, s->triangle, s->u, s->v);
		Frame        to = skin_frame (job->posed, s->triangle, s->u, s->v);
		gsize        at = (gsize) i * job->layer->n_points;

		s->root = gv_add (to.origin, turn_between (&from, &to, gv_sub (s->root, from.origin)));
		s->normal = turn_between (&from, &to, s->normal);
		for (j = 0; j < job->layer->n_points; j++)
		{
			GroomV3 *p = &job->layer->points[at + j];

			*p = gv_add (to.origin, turn_between (&from, &to, gv_sub (*p, from.origin)));
			if (job->layer->looks != NULL)
				gv_store (job->layer->looks + (at + j) * 4, turn_between (&from, &to, gv_load (job->layer->looks + (at + j) * 4)));
			if (job->layer->ups != NULL)
				job->layer->ups[at + j] = turn_between (&from, &to, job->layer->ups[at + j]);
		}
	}
}

static GroomCoatLayer *
copy_layer (const GroomCoatLayer *from)
{
	GroomCoatLayer *to = (GroomCoatLayer *) g_memdup2 (from, sizeof *from);
	gsize           n = (gsize) from->n_strands * from->n_points;

	to->name = g_strdup (from->name);
	to->strands = g_new (GroomStrand, MAX (from->n_strands, 1));
	to->points = g_new (GroomV3, MAX (n, 1));
	if (n > 0)
	{
		memcpy (to->strands, from->strands, from->n_strands * sizeof (GroomStrand));
		memcpy (to->points, from->points, n * sizeof (GroomV3));
	}
	if (from->ups != NULL)
	{
		to->ups = g_new (GroomV3, MAX (n, 1));
		if (n > 0)
			memcpy (to->ups, from->ups, n * sizeof (GroomV3));
	}
	if (from->ties != NULL)
		g_array_ref (to->ties);
	if (from->looks != NULL)
		to->looks = (gfloat *) g_memdup2 (from->looks, MAX (n, 1) * 4 * sizeof (gfloat));
	if (from->cover != NULL)
		to->cover = (gfloat *) g_memdup2 (from->cover, MAX (from->n_cover, 1) * sizeof (gfloat));
	if (from->feather != NULL)
		g_object_ref (to->feather);   /* a private copy nobody edits */
	if (from->texture != NULL)
		g_object_ref (to->texture);
	return to;
}

LrgGroomCoat *
_lrg_groom_coat_copy (LrgGroomCoat *self)
{
	GPtrArray *layers = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_groom_coat_layer_free);
	guint      i;

	for (i = 0; i < self->layers->len; i++)
		g_ptr_array_add (layers, copy_layer (get_layer (self, i)));
	return _lrg_groom_coat_new (self->skin, layers);
}

LrgGroomCoat *
lrg_groom_coat_pose (LrgGroomCoat       *self,
                     const LrgMeshData  *skin,
                     GError            **error)
{
	GPtrArray     *layers;
	const guint32 *a;
	const guint32 *b;
	gsize          n_a = 0;
	gsize          n_b = 0;
	guint          i;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self) && skin != NULL, NULL);
	a = lrg_mesh_data_get_indices (self->skin, &n_a);
	b = lrg_mesh_data_get_indices (skin, &n_b);
	if (n_a != n_b || lrg_mesh_data_get_n_vertices (self->skin) != lrg_mesh_data_get_n_vertices (skin) ||
	    (n_a > 0 && memcmp (a, b, n_a * sizeof *a) != 0))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		             "The posed skin does not have the vertices and triangles the coat grew on");
		return NULL;
	}
	layers = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_groom_coat_layer_free);
	for (i = 0; i < self->layers->len; i++)
	{
		PoseJob job;

		job.rest = self->skin;
		job.posed = skin;
		job.layer = copy_layer (get_layer (self, i));
		_lrg_groom_parallel (job.layer->n_strands, 1024, pose_range, &job);
		g_ptr_array_add (layers, job.layer);
	}
	return _lrg_groom_coat_new (skin, layers);
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/* where along a strand, and the frame there */
static void
sample_line (const GroomV3 *points,
             const GroomV3 *ups,
             guint          n,
             gfloat         t,
             GroomV3       *p,
             GroomV3       *along,
             GroomV3       *up)
{
	gfloat  f = t * (gfloat) (n - 1);
	gint    i = CLAMP ((gint) floorf (f), 0, (gint) n - 2);
	gfloat  q = f - (gfloat) i;       /* beyond 0 .. 1 off the ends */
	gfloat  c = CLAMP (q, 0.0f, 1.0f);
	GroomV3 seg = gv_sub (points[i + 1], points[i]);
	GroomV3 before = i > 0 ? gv_sub (points[i + 1], points[i - 1]) : seg;
	GroomV3 after = i + 2 < (gint) n ? gv_sub (points[i + 2], points[i]) : seg;

	*p = gv_mad (points[i], seg, q);
	*along = gv_unit_or (gv_mix (gv_unit_or (before, seg), gv_unit_or (after, seg), c), gv (0.0f, 1.0f, 0.0f));
	*up = gv_unit_or (gv_reject (gv_mix (ups[i], ups[i + 1], c), *along), gv_perp (*along));
}

typedef struct
{
	const LrgMeshData *skin;
	GroomCoatLayer    *layer;
	LrgGroomDetail     detail;
	guint              n_strands;     /* the first this many */
	guint              segs;
	guint              sides;         /* tubes; cards have none */
	gfloat             widen;
	gfloat             card_width;

	/* feathers: a mesh per variant, where its vertices start for a strand */
	GPtrArray         *protos;
	guint             *first_vertex;  /* per strand */
	gsize             *first_index;

	gfloat            *positions;
	gfloat            *normals;
	gfloat            *uvs;
	gfloat            *uv2;
	gfloat            *colors;
	gfloat            *tangents;
	guint16           *joints;
	gfloat            *weights;
	guint32           *indices;

	/* for a layer with a texture: how far a vertex is along its barb */
	GPtrArray         *proto_barbs;
	gfloat            *barbs;
} MeshJob;

static void
put_common (MeshJob           *job,
            gsize              v,
            const GroomStrand *s,
            GroomV3            p,
            GroomV3            n,
            GroomV3            along,
            gfloat             w,
            gfloat             t)
{
	gv_store (job->positions + v * 3, p);
	gv_store (job->normals + v * 3, n);
	gv_store (job->tangents + v * 4, gv_unit_or (gv_reject (along, n), gv_perp (n)));
	job->tangents[v * 4 + 3] = w;
	t = CLAMP (t, 0.0f, 1.2f);
	job->uv2[v * 2] = s->length * t * t * job->layer->flex;
	job->uv2[v * 2 + 1] = groom_rnd (s->key, 60);
}

/* how the body of hair looks at a place of a strand; 1 and @n where nobody knows */
static gfloat
body_at (const GroomCoatLayer *l,
         guint                 strand,
         guint                 at,
         gfloat                q,
         gfloat                much,
         GroomV3              *n)
{
	const gfloat *look;

	if (l->looks == NULL)
		return 1.0f;
	look = l->looks + ((gsize) strand * l->n_points + at) * 4;
	*n = gv_unit_or (gv_mix (*n, gv_mix (gv_load (look), gv_load (look + 4), q), much), *n);
	return 1.0f + l->body * (look[3] + (look[7] - look[3]) * q - 1.0f);
}

static void
put_skin (MeshJob           *job,
          const GroomStrand *s,
          gsize              first,
          gsize              n)
{
	guint16 joints[4] = { 0, 0, 0, 0 };
	gfloat  weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	gsize   i;

	if (job->joints == NULL)
		return;
	lrg_mesh_data_interpolate_skin (job->skin, s->triangle, s->u, s->v, joints, weights);
	for (i = first; i < first + n; i++)
	{
		memcpy (job->joints + i * 4, joints, sizeof joints);
		memcpy (job->weights + i * 4, weights, sizeof weights);
	}
}

static void
tube_range (guint    first,
            guint    end,
            gpointer data)
{
	MeshJob        *job = (MeshJob *) data;
	GroomCoatLayer *l = job->layer;
	guint           ring = job->sides;
	guint           per = (job->segs + 1) * ring;
	guint           i;
	guint           j;
	guint           k;

	for (i = first; i < end; i++)
	{
		const GroomStrand *s = &l->strands[i];
		const GroomV3     *line = l->points + (gsize) i * l->n_points;
		gsize              v = (gsize) i * per;
		guint32           *idx = job->indices + (gsize) i * job->segs * ring * 6;
		gfloat             turn = 6.2831853f * groom_rnd (s->key, 61);
		GroomV3            before = gv (0.0f, 0.0f, 0.0f);
		GroomV3            side = gv (0.0f, 0.0f, 0.0f);

		put_skin (job, s, v, per);
		for (j = 0; j <= job->segs; j++)
		{
			gfloat  t = (gfloat) j / (gfloat) job->segs;
			gfloat  r = 0.5f * s->width * job->widen * (1.0f + (l->tip_width - 1.0f) * powf (t, l->taper));
			GroomV3 p;
			GroomV3 along;
			GroomV3 b;
			gfloat  f = t * (gfloat) (l->n_points - 1);
			guint   at = MIN ((guint) f, l->n_points - 2);

			/* the tube follows the strand's points; its frame is carried on */
			p = gv_mix (line[at], line[at + 1], f - (gfloat) at);
			along = gv_unit_or (gv_sub (line[MIN (at + 1 + (f > (gfloat) at ? 1U : 0U), l->n_points - 1)],
			                            line[at > 0 ? at - 1 : 0]), s->normal);
			if (j == 0)
				side = gv_perp (along);
			else
				side = gv_unit_or (gv_reject (gv_carry (side, before, along), along), gv_perp (along));
			before = along;
			b = gv_cross (along, side);
			for (k = 0; k < ring; k++)
			{
				gfloat  a = turn + 6.2831853f * (gfloat) k / (gfloat) ring;
				GroomV3 out = gv_add (gv_scale (side, cosf (a)), gv_scale (b, sinf (a)));
				gsize   w = v + j * ring + k;
				guint   c;

				GroomV3 n = gv_unit_or (gv_mix (out, s->normal, l->soften), out);
				gfloat  light = body_at (l, i, at, f - (gfloat) at, 0.78f * l->body, &n);

				put_common (job, w, s, gv_mad (p, out, r), n, along, 1.0f, t);
				job->uvs[w * 2] = s->lay.x > 0.0f ? t * s->lay.x : t;
				job->uvs[w * 2 + 1] = (gfloat) k / (gfloat) ring;
				for (c = 0; c < 3; c++)
					job->colors[w * 4 + c] = (l->root_color[c] + (l->tip_color[c] - l->root_color[c]) * t) * s->color[c] * light;
				job->colors[w * 4 + 3] = 1.0f;
				if (j < job->segs)
				{
					guint32 q[4];

					q[0] = (guint32) w;
					q[1] = (guint32) (v + j * ring + (k + 1) % ring);
					q[2] = q[1] + ring;
					q[3] = q[0] + ring;
					*idx++ = q[0];
					*idx++ = q[1];
					*idx++ = q[2];
					*idx++ = q[0];
					*idx++ = q[2];
					*idx++ = q[3];
				}
			}
		}
	}
}

/* flat strips lying on the coat, bent a little across */
static void
hair_card_range (guint    first,
                 guint    end,
                 gpointer data)
{
	MeshJob        *job = (MeshJob *) data;
	GroomCoatLayer *l = job->layer;
	guint           per = (job->segs + 1) * 3;
	guint           i;
	guint           j;
	guint           k;

	for (i = first; i < end; i++)
	{
		const GroomStrand *s = &l->strands[i];
		const GroomV3     *line = l->points + (gsize) i * l->n_points;
		gsize              v = (gsize) i * per;
		guint32           *idx = job->indices + (gsize) i * job->segs * 12;
		GroomV3            up = s->normal;
		GroomV3            before = s->normal;
		gfloat             row = (gfloat) s->variant;

		put_skin (job, s, v, per);
		for (j = 0; j <= job->segs; j++)
		{
			gfloat  t = (gfloat) j / (gfloat) job->segs;
			gfloat  f = t * (gfloat) (l->n_points - 1);
			guint   at = MIN ((guint) f, l->n_points - 2);
			GroomV3 p = gv_mix (line[at], line[at + 1], f - (gfloat) at);
			GroomV3 along = gv_unit_or (gv_sub (line[MIN (at + 1 + (f > (gfloat) at ? 1U : 0U), l->n_points - 1)],
			                                    line[at > 0 ? at - 1 : 0]), s->normal);
			GroomV3 side;
			gfloat  half = 0.5f * job->card_width * (0.75f + 0.25f * groom_rnd (s->key, 62));

			up = j == 0 ? gv_unit_or (gv_reject (up, along), gv_perp (along)) :
			     gv_unit_or (gv_reject (gv_carry (up, before, along), along), up);
			before = along;
			side = gv_cross (along, up);
			for (k = 0; k < 3; k++)
			{
				gfloat  x = 1.0f - (gfloat) k;     /* +side first: the top of the image */
				gsize   w = v + j * 3 + k;
				GroomV3 n = gv_unit_or (gv_mad (up, side, 0.45f * x), up);
				GroomV3 q = gv_mad (gv_mad (p, side, half * x), up, -0.22f * half * x * x);
				gfloat  light;
				guint   c;

				/* the broad strips take more of the skin's normal than hairs do */
				n = gv_unit_or (gv_mix (n, s->normal, 0.5f + 0.5f * l->soften), n);
				light = body_at (l, i, at, f - (gfloat) at, 0.7f * l->body, &n);
				put_common (job, w, s, q, n, along, -1.0f, t);
				job->uvs[w * 2] = t;
				job->uvs[w * 2 + 1] = (row + 0.02f + 0.96f * 0.5f * (gfloat) k) / (gfloat) l->variants;
				for (c = 0; c < 3; c++)
					job->colors[w * 4 + c] = s->color[c] * light;
				job->colors[w * 4 + 3] = 1.0f;
				if (j < job->segs && k < 2)
				{
					guint32 a = (guint32) w;

					/* the strip runs along `along`, k towards -side: facing up */
					*idx++ = a + 1;
					*idx++ = a;
					*idx++ = a + 3;
					*idx++ = a + 1;
					*idx++ = a + 3;
					*idx++ = a + 4;
				}
			}
		}
	}
}

static void
feather_range (guint    first,
               guint    end,
               gpointer data)
{
	MeshJob        *job = (MeshJob *) data;
	GroomCoatLayer *l = job->layer;
	guint           i;
	guint           k;

	for (i = first; i < end; i++)
	{
		const GroomStrand *s = &l->strands[i];
		const LrgMeshData *proto = (const LrgMeshData *) g_ptr_array_index (job->protos, s->variant);
		const GroomV3     *line = l->points + (gsize) i * l->n_points;
		const GroomV3     *ups = l->ups + (gsize) i * l->n_points;
		const gfloat      *pos = lrg_mesh_data_get_positions (proto, NULL);
		const gfloat      *nrm = lrg_mesh_data_get_normals (proto, NULL);
		const gfloat      *uv = lrg_mesh_data_get_uvs (proto, NULL);
		const gfloat      *col = lrg_mesh_data_get_colors (proto, NULL);
		gsize              n_idx = 0;
		const guint32     *idx = lrg_mesh_data_get_indices (proto, &n_idx);
		guint              n = lrg_mesh_data_get_n_vertices (proto);
		gsize              v0 = job->first_vertex[i];
		guint32           *out = job->indices + job->first_index[i];
		gboolean           mirrored = s->width < 0.0f;
		gfloat             curve = l->feather->curve;

		put_skin (job, s, v0, n);
		for (k = 0; k < n; k++)
		{
			gfloat  x = pos[k * 3] * (mirrored ? -1.0f : 1.0f);
			gfloat  y = pos[k * 3 + 1];
			/* the spine already bends: only the bend across stays */
			gfloat  z = pos[k * 3 + 2] + curve * y * y - s->camber * x * x;
			GroomV3 local = gv ((mirrored ? -1.0f : 1.0f) * nrm[k * 3] + 2.0f * s->camber * x * nrm[k * 3 + 2],
			                    nrm[k * 3 + 1] - 2.0f * curve * y * nrm[k * 3 + 2], nrm[k * 3 + 2]);
			GroomV3 p;
			GroomV3 along;
			GroomV3 up;
			GroomV3 side;
			GroomV3 normal;
			guint   c;

			sample_line (line, ups, l->n_points, y, &p, &along, &up);
			side = gv_cross (along, up);
			p = gv_mad (gv_mad (p, side, x * s->length * fabsf (s->width)), up, z * s->length);
			normal = gv_unit_or (gv_add (gv_add (gv_scale (side, local.x), gv_scale (along, local.y)),
			                             gv_scale (up, local.z)), up);
			/* calmer barbs: towards the vane's own facing, never across it */
			if (local.z > 0.0f)
				normal = gv_unit_or (gv_mix (normal, up, l->soften), up);
			put_common (job, v0 + k, s, p, normal, along, mirrored ? 1.0f : -1.0f, y);
			job->uvs[(v0 + k) * 2] = uv[k * 2];
			job->uvs[(v0 + k) * 2 + 1] = uv[k * 2 + 1];
			if (job->detail == LRG_GROOM_DETAIL_CARD)
				job->uvs[(v0 + k) * 2 + 1] = ((gfloat) s->variant + uv[k * 2 + 1]) / (gfloat) l->variants;
			if (job->barbs != NULL)
				job->barbs[v0 + k] = ((const gfloat *) g_ptr_array_index (job->proto_barbs, s->variant))[k];
			for (c = 0; c < 3; c++)
				job->colors[(v0 + k) * 4 + c] = col[k * 4 + c] * s->color[c];
			job->colors[(v0 + k) * 4 + 3] = 1.0f;
		}
		for (k = 0; k + 2 < n_idx; k += 3)
		{
			out[k] = (guint32) v0 + idx[k];
			out[k + 1] = (guint32) v0 + idx[k + (mirrored ? 2 : 1)];
			out[k + 2] = (guint32) v0 + idx[k + (mirrored ? 1 : 2)];
		}
	}
}

static GPtrArray *
build_protos (GroomCoatLayer *l,
              LrgGroomDetail  detail)
{
	GPtrArray *protos = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_mesh_data_free);
	guint      i;

	for (i = 0; i < l->variants; i++)
		g_ptr_array_add (protos, lrg_feather_build (l->feather, l->seed + i, detail));
	return protos;
}

/* locks as wide as it takes to close the coat: short strands need the
 * cards side by side, long ones cover each other */
static gfloat
hair_card_width (const GroomCoatLayer *l,
                 guint                 n_cards)
{
	gdouble spacing = sqrt (l->area / MAX (n_cards, 1));
	gdouble mean = 0.0;
	guint   i;

	for (i = 0; i < n_cards; i++)
		mean += l->strands[i].length / n_cards;
	return (gfloat) (CLAMP (3.5 * spacing / MAX (mean, 1e-9), 2.1, 2.8) * spacing);
}

void
lrg_groom_coat_set_layer_texture (LrgGroomCoat         *self,
                                  guint                 layer,
                                  LrgProceduralTexture *texture)
{
	GroomCoatLayer *l;

	g_return_if_fail (LRG_IS_GROOM_COAT (self));
	g_return_if_fail (texture == NULL || LRG_IS_PROCEDURAL_TEXTURE (texture));
	l = get_layer (self, layer);
	g_return_if_fail (l != NULL);

	if (g_set_object (&l->texture, texture))
		g_clear_pointer (&self->key, lrg_asset_key_free);
}

LrgProceduralTexture *
lrg_groom_coat_get_layer_texture (LrgGroomCoat *self,
                                  guint         layer)
{
	GroomCoatLayer *l;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	l = get_layer (self, layer);
	g_return_val_if_fail (l != NULL, NULL);

	return l->texture;
}

guint
_lrg_groom_coat_get_card_triangles (LrgGroomCoat *self,
                                    guint         layer)
{
	const GroomCoatLayer *l = get_layer (self, layer);

	/* two halves of two triangles for each segment */
	return l == NULL || l->kind == LRG_GROOM_KIND_FEATHERS ? 0 : MIN (l->n_points - 1, CARD_SEGMENTS) * 4;
}

static LrgMeshData *
build_layer (LrgGroomCoat   *self,
             GroomCoatLayer *l,
             LrgGroomDetail  detail)
{
	LrgMeshData           *mesh = lrg_mesh_data_new ();
	g_autoptr(GPtrArray)   protos = NULL;
	g_autofree guint      *first_vertex = NULL;
	g_autofree gsize      *first_index = NULL;
	g_autofree gfloat     *positions = NULL;
	g_autofree guint32    *indices = NULL;
	g_autofree gfloat     *barbs = NULL;
	g_autoptr(GPtrArray)   proto_barbs = NULL;
	gboolean               paint = l->texture != NULL && detail != LRG_GROOM_DETAIL_CARD;
	MeshJob                job;
	GroomRangeFunc         func;
	guint64                n_vertices = 0;
	guint64                n_indices = 0;
	guint                  i;

	memset (&job, 0, sizeof job);
	job.skin = self->skin;
	job.layer = l;
	job.detail = detail;
	job.n_strands = l->n_strands;
	job.widen = 1.0f;
	if (l->kind == LRG_GROOM_KIND_FEATHERS)
	{
		func = feather_range;
		protos = build_protos (l, detail);
		first_vertex = g_new (guint, MAX (l->n_strands, 1));
		first_index = g_new (gsize, MAX (l->n_strands, 1));
		for (i = 0; i < l->n_strands; i++)
		{
			const LrgMeshData *proto = (const LrgMeshData *) g_ptr_array_index (protos, l->strands[i].variant);

			first_vertex[i] = (guint) MIN (n_vertices, GROOM_MAX_VERTICES);
			first_index[i] = (gsize) n_indices;
			n_vertices += lrg_mesh_data_get_n_vertices (proto);
			n_indices += (guint64) lrg_mesh_data_get_n_triangles (proto) * 3;
		}
		job.protos = protos;
		job.first_vertex = first_vertex;
		job.first_index = first_index;
	}
	else if (detail == LRG_GROOM_DETAIL_CARD)
	{
		func = hair_card_range;
		job.n_strands = (l->n_strands + CARD_STRANDS - 1) / CARD_STRANDS;
		job.segs = MIN (l->n_points - 1, CARD_SEGMENTS);
		job.card_width = hair_card_width (l, job.n_strands);
		n_vertices = (guint64) job.n_strands * (job.segs + 1) * 3;
		n_indices = (guint64) job.n_strands * job.segs * 12;
	}
	else
	{
		func = tube_range;
		job.segs = l->n_points - 1;
		job.sides = l->sides;
		if (detail == LRG_GROOM_DETAIL_SIMPLE)
		{
			job.n_strands = (l->n_strands + SIMPLE_STRANDS - 1) / SIMPLE_STRANDS;
			job.segs = MIN ((job.segs + 1) / 2, SIMPLE_SEGMENTS);
			job.sides = 3;
			job.widen = 0.9f * SIMPLE_STRANDS;
		}
		n_vertices = (guint64) job.n_strands * (job.segs + 1) * job.sides;
		n_indices = (guint64) job.n_strands * job.segs * job.sides * 6;
	}
	if (n_vertices > GROOM_MAX_VERTICES || n_vertices == 0)
	{
		if (n_vertices > 0)
			g_warning ("A coat of %" G_GUINT64_FORMAT " vertices is more than a mesh can hold", n_vertices);
		return mesh;
	}

	positions = g_new0 (gfloat, (gsize) n_vertices * 3);
	lrg_mesh_data_add_vertices (mesh, positions, (gsize) n_vertices * 3);
	g_clear_pointer (&positions, g_free);
	job.positions = lrg_mesh_data_edit_positions (mesh);
	job.normals = lrg_mesh_data_edit_normals (mesh);
	job.uvs = lrg_mesh_data_edit_uvs (mesh);
	job.uv2 = lrg_mesh_data_edit_uv2 (mesh);
	job.colors = lrg_mesh_data_edit_colors (mesh);
	job.tangents = lrg_mesh_data_edit_tangents (mesh);
	if (lrg_mesh_data_has_attribute (self->skin, LRG_MESH_ATTRIBUTE_JOINTS) &&
	    lrg_mesh_data_has_attribute (self->skin, LRG_MESH_ATTRIBUTE_WEIGHTS))
	{
		job.joints = lrg_mesh_data_edit_joints (mesh);
		job.weights = lrg_mesh_data_edit_weights (mesh);
	}
	indices = g_new (guint32, (gsize) n_indices);
	job.indices = indices;
	if (paint && protos != NULL)
	{
		proto_barbs = g_ptr_array_new_with_free_func (g_free);
		for (i = 0; i < protos->len; i++)
			g_ptr_array_add (proto_barbs, _lrg_feather_barbs ((const LrgMeshData *) g_ptr_array_index (protos, i)));
		barbs = g_new (gfloat, (gsize) n_vertices);
		job.proto_barbs = proto_barbs;
		job.barbs = barbs;
	}
	_lrg_groom_parallel (job.n_strands, func == feather_range ? 16 : 256, func, &job);
	lrg_mesh_data_add_indices (mesh, indices, (gsize) n_indices);
	if (paint)
	{
		g_autofree gfloat *shaft = g_new (gfloat, (gsize) n_vertices);
		g_autofree gfloat *random = g_new (gfloat, (gsize) n_vertices);
		gsize              v;

		for (v = 0; v < n_vertices; v++)
		{
			shaft[v] = job.uvs[v * 2];
			random[v] = job.uv2[v * 2 + 1];
		}
		_lrg_groom_paint (mesh, l->texture, barbs, shaft, random);
	}
	return mesh;
}

GroomCoatLayer *
_lrg_groom_coat_peek_layer (LrgGroomCoat *self,
                            guint         layer)
{
	return get_layer (self, layer);
}

/* as build_layer() lays them out */
guint
_lrg_groom_coat_get_units (LrgGroomCoat   *self,
                           guint           layer,
                           LrgGroomDetail  detail,
                           guint         **out_vertices,
                           gsize         **out_indices)
{
	GroomCoatLayer *l = get_layer (self, layer);
	guint           n, segs, ring, i;

	*out_vertices = NULL;
	*out_indices = NULL;
	if (l == NULL)
		return 0;
	n = l->n_strands;
	if (l->kind == LRG_GROOM_KIND_FEATHERS)
	{
		g_autoptr(GPtrArray) protos = build_protos (l, detail);

		*out_vertices = g_new0 (guint, n + 1);
		*out_indices = g_new0 (gsize, n + 1);
		for (i = 0; i < n; i++)
		{
			const LrgMeshData *proto = (const LrgMeshData *) g_ptr_array_index (protos, l->strands[i].variant);

			(*out_vertices)[i + 1] = (*out_vertices)[i] + lrg_mesh_data_get_n_vertices (proto);
			(*out_indices)[i + 1] = (*out_indices)[i] + (gsize) lrg_mesh_data_get_n_triangles (proto) * 3;
		}
		return n;
	}
	segs = l->n_points - 1;
	ring = l->sides;
	if (detail == LRG_GROOM_DETAIL_CARD)
	{
		n = (n + CARD_STRANDS - 1) / CARD_STRANDS;
		segs = MIN (segs, CARD_SEGMENTS);
		ring = 3;
	}
	else if (detail == LRG_GROOM_DETAIL_SIMPLE)
	{
		n = (n + SIMPLE_STRANDS - 1) / SIMPLE_STRANDS;
		segs = MIN ((segs + 1) / 2, SIMPLE_SEGMENTS);
		ring = 3;
	}
	*out_vertices = g_new0 (guint, n + 1);
	*out_indices = g_new0 (gsize, n + 1);
	for (i = 0; i <= n; i++)
	{
		(*out_vertices)[i] = i * (segs + 1) * ring;
		(*out_indices)[i] = (gsize) i * segs * (detail == LRG_GROOM_DETAIL_CARD ? 12 : ring * 6);
	}
	return n;
}

const LrgMeshData *
_lrg_groom_coat_peek_skin (LrgGroomCoat *coat)
{
	return coat->skin;
}

LrgMeshData *
lrg_groom_coat_layer_to_wet_mesh (LrgGroomCoat   *self,
                                  guint           layer,
                                  LrgGroomDetail  detail,
                                  LrgCoatWater   *water)
{
	LrgMeshData       *mesh;
	GroomLocks        *locks;
	g_autofree guint  *vertices = NULL;
	g_autofree gsize  *indices = NULL;
	const gfloat      *uvs;
	gfloat            *p, *n, *c;
	guint              units, i;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	g_return_val_if_fail (LRG_IS_COAT_WATER (water), NULL);
	mesh = lrg_groom_coat_layer_to_mesh (self, layer, detail);
	if (mesh == NULL || lrg_mesh_data_get_n_vertices (mesh) == 0)
		return mesh;
	units = _lrg_groom_coat_get_units (self, layer, detail, &vertices, &indices);
	locks = _lrg_groom_locks_new (self, layer, units, water);
	uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	p = lrg_mesh_data_edit_positions (mesh);
	n = lrg_mesh_data_edit_normals (mesh);
	c = lrg_mesh_data_edit_colors (mesh);
	for (i = 0; i < units; i++)
	{
		const gsize v = vertices[i];
		GroomWet    wet;

		_lrg_groom_wet_at (water, locks->cell[i], &wet);
		_lrg_groom_wet_strand (get_layer (self, layer), i, locks, &wet, vertices[i + 1] - vertices[i], uvs + v * 2, p + v * 3, n + v * 3, c + v * 4);
	}
	_lrg_groom_locks_free (locks);
	return mesh;
}

LrgMeshData *
lrg_groom_coat_layer_to_mesh (LrgGroomCoat   *self,
                              guint           layer,
                              LrgGroomDetail  detail)
{
	LrgMeshData    *mesh;
	GroomCoatLayer *l;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	l = get_layer (self, layer);
	if (l == NULL)
		return NULL;
	mesh = build_layer (self, l, detail);
	if (lrg_mesh_data_get_n_triangles (mesh) > 0)
		lrg_mesh_data_set_submesh (mesh, 0, l->name, 0);
	lrg_mesh_data_set_material_slot_name (mesh, 0, l->name);
	return mesh;
}

LrgMeshData *
lrg_groom_coat_to_mesh (LrgGroomCoat   *self,
                        LrgGroomDetail  detail)
{
	LrgMeshData *mesh;
	guint        i;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	/* the same mesh, without a second copy of it in memory */
	if (self->layers->len == 1)
		return lrg_groom_coat_layer_to_mesh (self, 0, detail);
	mesh = lrg_mesh_data_new ();
	for (i = 0; i < self->layers->len; i++)
	{
		GroomCoatLayer        *l = get_layer (self, i);
		g_autoptr(LrgMeshData) part = build_layer (self, l, detail);
		gsize                  n = 0;
		const guint32         *idx = lrg_mesh_data_get_indices (part, &n);
		g_autofree guint32    *moved = g_new (guint32, MAX (n, 1));
		guint32                first = lrg_mesh_data_get_n_vertices (mesh);
		gsize                  k;

		/* the slots are the layers, by number: two layers of one name stay
		 * apart, and an empty one keeps its place */
		if ((guint64) first + lrg_mesh_data_get_n_vertices (part) > GROOM_MAX_VERTICES)
		{
			g_warning ("Layer '%s' does not fit in the mesh; build the layers one by one", l->name != NULL ? l->name : "");
			lrg_mesh_data_set_material_slot_name (mesh, i, l->name);
			continue;
		}
		for (k = 0; k < n; k++)
			moved[k] = idx[k] + first;
		lrg_mesh_data_set_indices (part, NULL, 0);
		lrg_mesh_data_append (mesh, part, NULL);
		if (n > 0)
			lrg_mesh_data_begin_submesh (mesh, l->name, i);
		lrg_mesh_data_set_material_slot_name (mesh, i, l->name);
		if (n > 0)
			lrg_mesh_data_add_indices (mesh, moved, n);
	}
	return mesh;
}

LrgInstanceSet *
lrg_groom_coat_layer_to_instances (LrgGroomCoat   *self,
                                   guint           layer,
                                   LrgGroomDetail  detail)
{
	LrgInstanceSet       *set;
	GroomCoatLayer       *l;
	g_autoptr(GPtrArray)  protos = NULL;
	guint                 i;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	l = get_layer (self, layer);
	if (l == NULL || l->kind != LRG_GROOM_KIND_FEATHERS)
		return NULL;
	protos = build_protos (l, detail);
	set = lrg_instance_set_new ();
	for (i = 0; i < protos->len; i++)
	{
		LrgMeshData *proto = (LrgMeshData *) g_ptr_array_index (protos, i);

		if (detail == LRG_GROOM_DETAIL_CARD)
		{
			gfloat *uv = lrg_mesh_data_edit_uvs (proto);
			guint   k;

			for (k = 0; k < lrg_mesh_data_get_n_vertices (proto); k++)
				uv[k * 2 + 1] = ((gfloat) i + uv[k * 2 + 1]) / (gfloat) l->variants;
		}
		else if (l->texture != NULL)
			_lrg_feather_paint (proto, l->texture, l->seed + i);
		lrg_instance_set_add_prototype (set, proto);
	}
	for (i = 0; i < l->n_strands; i++)
	{
		const GroomStrand *s = &l->strands[i];
		const GroomV3     *line = l->points + (gsize) i * l->n_points;
		const GroomV3     *ups = l->ups + (gsize) i * l->n_points;
		GroomV3            along = gv_unit_or (gv_sub (line[l->n_points - 1], line[0]), gv_perp (s->normal));
		GroomV3            up = gv_unit_or (gv_reject (ups[l->n_points / 2], along), gv_perp (along));
		GroomV3            side = gv_cross (along, up);
		guint              k;
		gfloat             m[16];
		gfloat             color[4];

		memset (m, 0, sizeof m);
		gv_store (m, gv_scale (side, s->length * s->width));
		gv_store (m + 4, gv_scale (along, s->length));
		gv_store (m + 8, gv_scale (up, s->length));
		gv_store (m + 12, line[0]);
		m[15] = 1.0f;
		/* a texture has the last word, as on the mesh */
		for (k = 0; k < 3; k++)
			color[k] = l->texture != NULL ? 1.0f : s->color[k];
		color[3] = 1.0f;
		lrg_instance_set_add (set, m, color, s->variant);
	}
	return set;
}

/* ==========================================================================
 * Card textures and materials
 * ========================================================================== */

/* A lock of hair in the unit rectangle, x -0.5 .. 0.5 and y 0 .. 1. */
static LrgMeshData *
build_lock (const GroomCoatLayer *l,
            guint32               seed,
            gfloat                thickness)
{
	enum { STRANDS = 44, SEGS = 14 };
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;
	guint        j;

	for (i = 0; i < STRANDS; i++)
	{
		guint32 key = lrg_hash_mix (seed ^ (i * 0x9e3779b9U));
		gfloat  x0 = (((gfloat) i + groom_rnd (key, 1)) / STRANDS - 0.5f) * 0.94f;
		gfloat  end = 1.0f - 0.45f * groom_rnd (key, 2) * groom_rnd (key, 2);
		gfloat  depth = groom_rnd (key, 3);
		gfloat  shade = 0.7f + 0.3f * depth + 0.25f * l->soften * groom_rnd2 (key, 4);
		gfloat  start = l->root_spread * groom_rnd (key, 7);
		guint   row = 0;

		end = MAX (end, start + 0.1f);
		for (j = 0; j <= SEGS; j++)
		{
			gfloat t = start + (1.0f - start) * (gfloat) j / SEGS;
			gfloat x = x0 * (1.0f - 0.35f * t * t) + 0.035f * sinf (4.0f * t + 6.28f * groom_rnd (key, 5)) * t +
			           0.1f * groom_rnd2 (key, 6) * t * t;
			gfloat w = 0.5f * thickness * (1.0f + (l->tip_width - 1.0f) * powf (t, l->taper));
			gfloat color[4];
			gfloat up[3] = { 0.0f, 0.0f, 1.0f };
			gfloat y = start > 0.0f ? start + (end - start) * (gfloat) j / SEGS : t * end;
			guint  a;
			guint  c;

			/* one that begins on the card grows out of a point */
			if (start > 0.0f)
				w *= MIN (0.3f + (gfloat) j * 0.35f, 1.0f);

			for (c = 0; c < 3; c++)
				color[c] = (l->root_color[c] + (l->tip_color[c] - l->root_color[c]) * t) * shade;
			color[3] = 1.0f;
			a = lrg_mesh_data_add_vertex (mesh, x - w, y, depth);
			lrg_mesh_data_add_vertex (mesh, x + w, y, depth);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, a, color);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, a + 1, color);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, a, up);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, a + 1, up);
			if (j > 0)
				lrg_mesh_data_add_quad (mesh, row, row + 1, a + 1, a);
			row = a;
		}
	}
	return mesh;
}

GrlImage *
lrg_groom_coat_bake_texture (LrgGroomCoat *self,
                             guint         layer,
                             guint         width,
                             guint         row_height)
{
	const guint        s = GROOM_SUPERSAMPLE;
	const gfloat       bounds[4] = { -0.5f, 0.5f, 0.0f, 1.0f };
	GroomCoatLayer    *l;
	g_autofree guint8 *rgba = NULL;
	gfloat             thickness;
	guint              i;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	l = get_layer (self, layer);
	if (l == NULL)
		return NULL;
	width = CLAMP (width, 16, 4096);
	row_height = CLAMP (row_height, 8, MIN (4096 / MIN (l->variants, 512), GROOM_MAX_ROW));
	if (l->kind == LRG_GROOM_KIND_FEATHERS)
		return _lrg_feather_bake_atlas (l->feather, l->seed, l->variants, width, row_height, l->texture, NULL);

	/* strands no thinner than a texture can show */
	thickness = 0.03f;
	if (l->n_strands > 0)
		thickness = l->strands[0].width / hair_card_width (l, (l->n_strands + CARD_STRANDS - 1) / CARD_STRANDS);
	thickness = CLAMP (thickness, 1.4f / (gfloat) row_height, 0.12f);
	rgba = g_new0 (guint8, (gsize) width * row_height * l->variants * 4);
	for (i = 0; i < l->variants; i++)
	{
		g_autoptr(LrgMeshData) lock = build_lock (l, l->seed + i, thickness);
		g_autofree gfloat     *samples = g_new0 (gfloat, (gsize) width * s * row_height * s * 4);

		_lrg_groom_raster (lock, bounds, samples, width * s, row_height * s);
		_lrg_groom_resolve (samples, width, row_height, rgba + (gsize) i * row_height * width * 4, width * 4);
	}
	return grl_image_new_from_pixels ((gint) width, (gint) (row_height * l->variants),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
}

/* The picture on the cards of a layer. */
static GrlImage *
bake_cards (LrgGroomCoat *self,
            guint         layer)
{
	const GroomCoatLayer *l = get_layer (self, layer);

	if (l == NULL)
		return NULL;
	return lrg_groom_coat_bake_texture (self, layer, 512, l->kind == LRG_GROOM_KIND_FEATHERS ? 256 : 128);
}

LrgMaterial *
_lrg_groom_coat_make_material (LrgGroomCoat   *self,
                               guint           layer,
                               LrgGroomDetail  detail,
                               GrlImage       *cards)
{
	const GroomCoatLayer *l = get_layer (self, layer);
	LrgMaterial          *material;

	if (l == NULL)
		return NULL;
	material = lrg_material_new ();
	lrg_material_set_name (material, l->name);
	lrg_material_set_roughness (material, l->roughness);
	lrg_material_set_double_sided (material, TRUE);
	lrg_material_set_cull_mode (material, LRG_MATERIAL_CULL_NONE);
	if (detail == LRG_GROOM_DETAIL_CARD)
	{
		lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
		lrg_material_set_alpha_cutoff (material, 0.35f);
		if (cards != NULL && IsWindowReady ())
		{
			g_autoptr(GrlTexture) texture = grl_texture_new_from_image (cards);

			if (texture != NULL)
			{
				grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_BILINEAR);
				lrg_material_set_texture (material, LRG_MATERIAL_SLOT_ALBEDO, texture);
			}
		}
	}
	return material;
}

LrgMaterial *
lrg_groom_coat_create_material (LrgGroomCoat   *self,
                                guint           layer,
                                LrgGroomDetail  detail)
{
	g_autoptr(GrlImage) cards = NULL;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	if (get_layer (self, layer) == NULL)
		return NULL;
	if (detail == LRG_GROOM_DETAIL_CARD && IsWindowReady ())
		cards = bake_cards (self, layer);
	return _lrg_groom_coat_make_material (self, layer, detail, cards);
}

gboolean
lrg_groom_coat_tint_skin (LrgGroomCoat *self,
                          LrgMeshData  *skin)
{
	return _lrg_groom_coat_tint_skin_from (self, skin, 0.0f);
}

gboolean
_lrg_groom_coat_tint_skin_from (LrgGroomCoat *self,
                                LrgMeshData  *skin,
                                gfloat        from)
{
	gfloat *colors;
	guint   n;
	guint   i;
	guint   v;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self) && skin != NULL, FALSE);
	n = lrg_mesh_data_get_n_vertices (skin);
	if (n != lrg_mesh_data_get_n_vertices (self->skin))
		return FALSE;
	colors = lrg_mesh_data_edit_colors (skin);
	for (i = 0; i < self->layers->len; i++)
	{
		GroomCoatLayer *l = get_layer (self, i);
		GroomV3         tint = gv_load (l->root_color);

		if (l->cover == NULL)
			continue;
		if (l->feather != NULL)
			tint = gv_load (l->feather->middle_color);
		tint = gv_scale (tint, 0.8f);
		for (v = 0; v < n; v++)
			gv_store (colors + (gsize) v * 4, gv_mix (gv_load (colors + (gsize) v * 4), tint,
			                                              MAX (l->cover[v] - from, 0.0f) / (1.0f - from)));
	}
	return TRUE;
}

/* ==========================================================================
 * Wind
 * ========================================================================== */

gboolean
lrg_groom_sway_mesh (LrgMeshData       *mesh,
                     const LrgMeshData *rest,
                     const gfloat      *wind,
                     gfloat             gusts,
                     gfloat             time)
{
	const gfloat *from;
	const gfloat *uv2;
	gfloat       *to;
	guint         n;
	guint         i;

	g_return_val_if_fail (mesh != NULL && wind != NULL, FALSE);
	n = lrg_mesh_data_get_n_vertices (mesh);
	uv2 = lrg_mesh_data_get_uv2 (mesh, NULL);
	if (uv2 == NULL || (rest != NULL && lrg_mesh_data_get_n_vertices (rest) != n))
		return FALSE;
	from = lrg_mesh_data_get_positions (rest != NULL ? rest : mesh, NULL);
	to = lrg_mesh_data_edit_positions (mesh);
	for (i = 0; i < n; i++)
	{
		/* keep in step with the vertex stage in lrg-groom-component.c */
		GroomV3 p = gv_load (from + (gsize) i * 3);
		gfloat  phase = uv2[i * 2 + 1] * 6.2831853f;
		gfloat  g = 1.0f + gusts * (0.6f * sinf (time * 2.1f + phase * 0.35f + p.x * 1.7f + p.z * 1.3f) +
		                            0.4f * sinf (time * 5.3f + phase));
		GroomV3 w = gv_scale (gv_load (wind), g);

		p = gv_mad (p, w, uv2[i * 2] / sqrtf (1.0f + gv_dot (w, w)));
		gv_store (to + (gsize) i * 3, p);
	}
	return TRUE;
}

/* ==========================================================================
 * Coats from files, and the asset cache
 * ========================================================================== */

/* go up when the same groom grows, or is drawn, differently than before */
#define COAT_VERSION (3)
#define CARDS_VERSION (2)

/* the numbers of a layer that are no arrays, in this order */
#define N_SCALARS (16)

/* The coat without what the groom file says anyway: names and feathers.  An
 * empty mesh carries the lists. */
static GBytes *
coat_to_bytes (LrgGroomCoat *self)
{
	static const gchar *const names[6] = { "scalars", "strands", "points", "ups", "cover", "looks" };
	g_autoptr(LrgMeshData)    empty = lrg_mesh_data_new ();
	g_autoptr(GPtrArray)      strings = g_ptr_array_new_with_free_func (g_free);
	g_autofree guint32       *scalars = g_new0 (guint32, (gsize) MAX (self->layers->len, 1) * N_SCALARS);
	g_autoptr(GArray)         lists = g_array_new (FALSE, FALSE, sizeof (LrgMeshNumbers));
	guint                     i;
	guint                     k;

	G_STATIC_ASSERT (sizeof (GroomStrand) % 4 == 0 && sizeof (GroomV3) == 12);
	for (i = 0; i < self->layers->len; i++)
	{
		const GroomCoatLayer *l = get_layer (self, i);
		guint32              *s = scalars + (gsize) i * N_SCALARS;
		const gsize           n = (gsize) l->n_strands * l->n_points * 3;
		LrgMeshNumbers        list[6];
		const guint           lists_n = l->looks != NULL ? 6 : 5;

		s[0] = (guint32) l->kind;
		s[1] = l->n_strands;
		s[2] = l->n_points;
		s[3] = l->n_cover;
		s[4] = l->variants;
		s[5] = l->seed;
		s[6] = l->sides;
		s[7] = l->ups != NULL;
		memcpy (s + 8, &l->area, sizeof l->area);
		list[0].numbers = s;
		list[0].n = N_SCALARS;
		list[1].numbers = (const guint32 *) (gconstpointer) l->strands;
		list[1].n = (gsize) l->n_strands * (sizeof (GroomStrand) / 4);
		list[2].numbers = (const guint32 *) (gconstpointer) l->points;
		list[2].n = n;
		list[3].numbers = (const guint32 *) (gconstpointer) l->ups;
		list[3].n = l->ups != NULL ? n : 0;
		list[4].numbers = (const guint32 *) (gconstpointer) l->cover;
		list[4].n = l->cover != NULL ? l->n_cover : 0;
		list[5].numbers = (const guint32 *) (gconstpointer) l->looks;
		list[5].n = (gsize) l->n_strands * l->n_points * 4;
		for (k = 0; k < lists_n; k++)
		{
			list[k].name = g_strdup_printf ("%u.%s", i, names[k]);
			g_ptr_array_add (strings, (gpointer) list[k].name);
		}
		g_array_append_vals (lists, list, lists_n);
	}
	return _lrg_mesh_data_encode_plain (empty, (const LrgMeshNumbers *) (gconstpointer) lists->data, lists->len);
}

/* The list @name of layer @i with exactly @n numbers, or NULL. */
static gpointer
take_list (GHashTable  *lists,
           guint        i,
           const gchar *name,
           gsize        n)
{
	g_autofree gchar *key = g_strdup_printf ("%u.%s", i, name);
	const GArray     *list = (const GArray *) g_hash_table_lookup (lists, key);

	return list != NULL && list->len == n ? g_memdup2 (list->data, MAX (n, 1) * 4) : NULL;
}

static gboolean
all_finite (const gfloat *values,
            gsize         n)
{
	gsize i;

	for (i = 0; i < n; i++)
		if (!isfinite (values[i]))
			return FALSE;
	return TRUE;
}

/* NULL for bytes that are not a coat of @groom on @skin. */
static LrgGroomCoat *
coat_from_bytes (GBytes            *bytes,
                 LrgGroom          *groom,
                 const LrgMeshData *skin)
{
	g_autoptr(GHashTable)  lists = NULL;
	g_autoptr(LrgMeshData) empty = _lrg_mesh_data_decode (bytes, NULL, &lists, NULL);
	g_autoptr(GPtrArray)   layers = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_groom_coat_layer_free);
	const guint            n_triangles = lrg_mesh_data_get_n_triangles (skin);
	guint                  i;
	guint                  k;

	if (empty == NULL)
		return NULL;
	for (i = 0; i < lrg_groom_get_n_layers (groom); i++)
	{
		LrgGroomLayer      *from = lrg_groom_get_layer (groom, i);
		g_autofree guint32 *s = NULL;
		GroomCoatLayer     *l;
		gsize               n;

		if (from == NULL || !from->enabled)
			continue;
		k = layers->len;
		s = (guint32 *) take_list (lists, k, "scalars", N_SCALARS);
		if (s == NULL || s[0] != (guint32) from->kind || s[2] < 2 || s[2] > 4096 || s[4] != from->variants ||
		    s[6] != from->sides || (s[3] != 0 && s[3] != lrg_mesh_data_get_n_vertices (skin)) ||
		    (s[7] != 0) != (from->kind == LRG_GROOM_KIND_FEATHERS))
			return NULL;
		l = g_new0 (GroomCoatLayer, 1);
		g_ptr_array_add (layers, l);
		l->name = g_strdup (from->name);
		l->kind = from->kind;
		l->n_strands = s[1];
		l->n_points = s[2];
		l->n_cover = s[3];
		l->variants = s[4];
		l->seed = s[5];
		l->sides = s[6];
		memcpy (&l->area, s + 8, sizeof l->area);
		if (from->kind == LRG_GROOM_KIND_FEATHERS)
			l->feather = from->feather != NULL ? lrg_feather_copy (from->feather) : lrg_feather_new ();
		l->tip_width = from->tip_width;
		l->root_spread = from->root_spread;
		l->taper = from->taper;
		memcpy (l->root_color, from->root_color, sizeof l->root_color);
		memcpy (l->tip_color, from->tip_color, sizeof l->tip_color);
		l->soften = from->soften;
		l->body = from->body;
		l->roughness = from->roughness;
		l->flex = from->flex;
		l->hold = from->hold;
		l->tied = from->tied;
		memcpy (l->tie_at, from->tie_at, sizeof l->tie_at);
		l->ties = _lrg_groom_layer_copy_ties (from);
		n = (gsize) l->n_strands * l->n_points * 3;
		l->strands = (GroomStrand *) take_list (lists, k, "strands", (gsize) l->n_strands * (sizeof (GroomStrand) / 4));
		l->points = (GroomV3 *) take_list (lists, k, "points", n);
		if (s[7] != 0)
			l->ups = (GroomV3 *) take_list (lists, k, "ups", n);
		if (l->body > 0.0f && l->kind != LRG_GROOM_KIND_FEATHERS && l->n_strands > 0)
		{
			l->looks = (gfloat *) take_list (lists, k, "looks", n / 3 * 4);
			if (l->looks == NULL || !all_finite (l->looks, n / 3 * 4))
				return NULL;
		}
		if (l->n_cover > 0)
			l->cover = (gfloat *) take_list (lists, k, "cover", l->n_cover);
		if (l->strands == NULL || l->points == NULL || (s[7] != 0 && l->ups == NULL) ||
		    (l->n_cover > 0 && l->cover == NULL) || !isfinite (l->area) ||
		    !all_finite ((const gfloat *) l->points, n) || (l->ups != NULL && !all_finite ((const gfloat *) l->ups, n)) ||
		    (l->cover != NULL && !all_finite (l->cover, l->n_cover)))
			return NULL;
		for (n = 0; n < l->n_strands; n++)
		{
			const GroomStrand *strand = &l->strands[n];

			if (strand->triangle >= n_triangles || strand->variant >= l->variants || strand->tie > (l->ties != NULL ? l->ties->len : 0u) || !isfinite (strand->u) ||
			    !isfinite (strand->v) || !all_finite (&strand->root.x, 3) || !all_finite (&strand->normal.x, 3) ||
			    !isfinite (strand->length) || !isfinite (strand->width) || !isfinite (strand->camber) ||
			    !all_finite (strand->color, 3) || !all_finite (&strand->lay.x, 3))
				return NULL;
		}
	}
	return _lrg_groom_coat_new (skin, (GPtrArray *) g_steal_pointer (&layers));
}

LrgGroomCoat *
_lrg_groom_grow_file (const gchar       *path,
                      const LrgMeshData *skin,
                      GError           **error)
{
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autoptr(LrgAssetKey)  key = lrg_asset_key_new ("groom", COAT_VERSION);
	g_autoptr(LrgMeshData)  combed = NULL;
	g_autoptr(LrgHairStyle) style = NULL;
	g_autoptr(LrgGroom)     groom = NULL;
	g_autoptr(GBytes)       ground = NULL;
	g_autoptr(GBytes)       bytes = NULL;
	LrgGroomCoat           *coat = NULL;
	GError                 *problem = NULL;
	gboolean                known, is_style = FALSE;

	/* "style:bob" or "my.hair.yaml#bob": hair laid on this head */
	style = _lrg_hair_style_new_for_path (path, &is_style, &problem);
	if (style != NULL)
		groom = lrg_hair_style_to_groom (style, skin, &combed, &problem);
	else if (!is_style)
		groom = lrg_groom_new_from_file (path, &problem);
	if (groom == NULL)
	{
		g_propagate_error (error, problem);
		return NULL;
	}
	if (combed != NULL)
		skin = combed;
	ground = _lrg_mesh_data_encode_plain (skin, NULL, 0);
	lrg_asset_key_add_data (key, g_bytes_get_data (ground, NULL), g_bytes_get_size (ground));
	if (is_style)
	{
		g_autofree gchar *text = lrg_groom_save_to_data (groom, NULL, NULL);

		known = text != NULL;
		if (known)
			lrg_asset_key_add_data (key, text, strlen (text));
	}
	else
		known = lrg_asset_key_add_file (key, path);
	if (known)
		bytes = lrg_asset_cache_load (cache, key);
	if (bytes != NULL)
		coat = coat_from_bytes (bytes, groom, skin);
	if (coat == NULL)
	{
		coat = lrg_groom_grow (groom, skin, error);
		if (coat == NULL)
			return NULL;
		if (known)
		{
			g_autoptr(GBytes) made = coat_to_bytes (coat);

			(void) lrg_asset_cache_store (cache, key, made);
		}
	}
	if (known)
	{
		g_autofree gchar *digest = lrg_asset_key_to_string (key);

		/* out of the way of those that are counted */
		digest[16] = '\0';
		coat->serial = g_ascii_strtoull (digest, NULL, 16) | (G_GUINT64_CONSTANT (1) << 63);
		coat->key = (LrgAssetKey *) g_steal_pointer (&key);
	}
	return coat;
}

static LrgAssetKey *
layer_key (LrgGroomCoat   *self,
           guint           layer,
           LrgGroomDetail  detail)
{
	g_autofree gchar *coat = NULL;
	LrgAssetKey      *key;

	if (self->key == NULL)
		return NULL;
	coat = lrg_asset_key_to_string (self->key);
	key = lrg_asset_key_new ("groom-mesh", CARDS_VERSION);
	lrg_asset_key_add_string (key, coat);
	lrg_asset_key_add_number (key, layer);
	lrg_asset_key_add_number (key, detail);
	return key;
}

gchar *
_lrg_groom_coat_get_layer_name (LrgGroomCoat   *self,
                                guint           layer,
                                LrgGroomDetail  detail)
{
	g_autoptr(LrgAssetKey) key = layer_key (self, layer, detail);

	return key != NULL ? lrg_asset_key_to_string (key) : NULL;
}

LrgMeshData *
_lrg_groom_coat_prepare_layer (LrgGroomCoat    *self,
                               guint            layer,
                               LrgGroomDetail   detail,
                               GrlImage       **out_cards)
{
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autoptr(LrgAssetKey)  key = layer_key (self, layer, detail);
	g_autoptr(GBytes)       bytes = key != NULL ? lrg_asset_cache_load (cache, key) : NULL;
	g_autoptr(GBytes)       made = NULL;
	g_autoptr(GHashTable)   lists = NULL;
	LrgMeshData            *mesh = bytes != NULL ? _lrg_mesh_data_decode (bytes, NULL, &lists, NULL) : NULL;
	LrgMeshNumbers          list[2];
	guint32                 size[2] = { 0, 0 };

	*out_cards = NULL;
	if (mesh != NULL)
	{
		const GArray *shape = (const GArray *) g_hash_table_lookup (lists, "size");
		const GArray *pixels = (const GArray *) g_hash_table_lookup (lists, "pixels");

		if (shape != NULL && shape->len == 2 && pixels != NULL)
			memcpy (size, shape->data, sizeof size);
		if (size[0] > 0 && size[0] <= 8192 && size[1] > 0 && size[1] <= 8192 && pixels->len == size[0] * size[1])
			*out_cards = grl_image_new_from_pixels ((gint) size[0], (gint) size[1], GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
			                                        (const guint8 *) pixels->data);
		if (*out_cards != NULL || detail != LRG_GROOM_DETAIL_CARD || lrg_mesh_data_get_n_triangles (mesh) == 0)
			return mesh;
		lrg_mesh_data_free (mesh);
	}
	mesh = lrg_groom_coat_layer_to_mesh (self, layer, detail);
	if (detail == LRG_GROOM_DETAIL_CARD && lrg_mesh_data_get_n_triangles (mesh) > 0)
		*out_cards = bake_cards (self, layer);
	if (key == NULL)
		return mesh;
	list[0].name = "size";
	list[0].numbers = size;
	list[0].n = 2;
	list[1].name = "pixels";
	list[1].numbers = size;
	list[1].n = 0;
	if (*out_cards != NULL)
	{
		const Image *image = (const Image *) grl_image_get_handle (*out_cards);

		size[0] = (guint32) image->width;
		size[1] = (guint32) image->height;
		list[1].numbers = (const guint32 *) image->data;
		list[1].n = (gsize) size[0] * size[1];
	}
	made = _lrg_mesh_data_encode_plain (mesh, list, 2);
	(void) lrg_asset_cache_store (cache, key, made);
	return mesh;
}
