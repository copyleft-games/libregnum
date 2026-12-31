/* lrg-path-tracer-trace.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: the light transport.
 *
 *   samples     scrambled Sobol points, one stream per pixel
 *   rays        instances (a tree over boxes, then LrgBakeBvh), alpha
 *   surfaces    material maps at a hit
 *   reflection  the layered opaque surface and the dielectric interface
 *   light       lights, glowing triangles and the sky, chosen and weighed
 *   paths       the integrator and the camera
 *
 * The opaque surface is a stack: clear coat over sheen over the specular
 * GGX layer over a matt base that reflects and, when translucent, lets
 * light through.  Each layer takes the share of light its directional
 * albedo says (tables made at start-up) and the rest reaches the layer
 * below, and rough metal gets back what single scattering loses, so a
 * white surface returns exactly the light it receives.
 *
 * Direct light is estimated twice, by aiming at lights and by following
 * the reflection, and both are weighed with the power heuristic.
 *
 * Without caustics (the default) shadow rays go straight through clear
 * glass and water, dimmed by Fresnel and absorption, and the bent paths
 * they stand for are left out.
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-path-tracer-private.h"
#include "../graphics/lrg-decal.h"
#include "../graphics/lrg-light-set-private.h"

#define PT_PI          BAKE_PI
#define PT_INV_PI      (0.31830988618379067154f)
#define PT_FAR         (1e30f)
#define ALPHA_MIN      (0.0009f)   /* GGX alpha of roughness 0.03 */
#define ALPHA_CLEAR    (0.0017f)   /* smoother glass does not blur at all */
#define PT_EPS         (4e-6f)
#define LUT_N          (64)
#define BRUSHED_R      (16)     /* roughness, anisotropy, cosine, turn */
#define BRUSHED_K      (9)
#define BRUSHED_C      (24)
#define BRUSHED_T      (9)
#define MEDIA_MAX      (6)
#define PT_EMIT_MAX    (1u << 24)  /* glowing triangles aimed at */
#define MEDIUM_WATER   (G_MAXUINT - 0xffffu)   /* + the number of the water */
#define WATERS_MAX     (0xffffu)
#define SPRITES_MAX    (128)       /* layers on one ray; the nearest count */
#define AIR_STEPS      (16)
#define DECALS_MAX     (32)        /* on one point */

/* ==========================================================================
 * Samples
 * ========================================================================== */

/* Owen-scrambled Sobol pairs (Burley, "Practical Hash-based Owen
 * Scrambling", 2020): the samples of a pixel are well spread in every pair
 * of dimensions, whatever their number. */
typedef struct
{
	guint32 index;
	guint32 seed;
	guint32 dim;
} Sampler;

static inline guint32
reverse_bits (guint32 x)
{
	x = (x << 16) | (x >> 16);
	x = ((x & 0x00ff00ffu) << 8) | ((x & 0xff00ff00u) >> 8);
	x = ((x & 0x0f0f0f0fu) << 4) | ((x & 0xf0f0f0f0u) >> 4);
	x = ((x & 0x33333333u) << 2) | ((x & 0xccccccccu) >> 2);
	x = ((x & 0x55555555u) << 1) | ((x & 0xaaaaaaaau) >> 1);
	return x;
}

/* A hash in which each bit depends only on lower ones: an Owen scramble of
 * bit-reversed numbers. */
static inline guint32
laine_karras (guint32 x,
              guint32 seed)
{
	x += seed;
	x ^= x * 0x6c50b47cu;
	x ^= x * 0xb82f1e52u;
	x ^= x * 0xc7afe638u;
	x ^= x * 0x8d22f6e6u;
	return x;
}

static inline gfloat
to_unit (guint32 x)
{
	return (gfloat)(x >> 8) * (1.0f / 16777216.0f);
}

static inline void
sample2 (Sampler *p,
         gfloat  *u,
         gfloat  *v)
{
	guint32 h = hash32 (p->seed ^ (p->dim * 0x9e3779b9u));
	guint32 i = reverse_bits (laine_karras (reverse_bits (p->index), h));
	guint32 y = i;

	p->dim++;
	/* the second Sobol dimension: Pascal's triangle modulo 2 */
	y ^= (y & 0xaaaaaaaau) >> 1;
	y ^= (y & 0xccccccccu) >> 2;
	y ^= (y & 0xf0f0f0f0u) >> 4;
	y ^= (y & 0xff00ff00u) >> 8;
	y ^= (y & 0xffff0000u) >> 16;
	*u = to_unit (reverse_bits (laine_karras (i, hash32 (h + 0x51633e2du))));
	*v = to_unit (reverse_bits (laine_karras (y, hash32 (h + 0x68bc21ebu))));
}

static inline gfloat
sample1 (Sampler *p)
{
	gfloat u;
	gfloat v;

	sample2 (p, &u, &v);
	return u;
}

/* ==========================================================================
 * Rays
 * ========================================================================== */

typedef struct
{
	gfloat  o[3];
	gfloat  d[3];
	gfloat  time;
	guint   vis;        /* LrgPathTracerVisibility bits it looks for */
	guint32 salt;       /* random number for blended alpha */
	struct _PtLayers *layers;  /* where sprites on the way are noted; NULL:
	                            * the ray does not see them */
} PtRay;

typedef struct
{
	gfloat   t;
	guint    inst;
	guint    tri;
	gfloat   u;
	gfloat   v;
	gboolean backface;
} PtHit;

/* The sprites a ray went through, in no order.  All of them come from one
 * search, so any number may lie on one spot. */
typedef struct _PtLayers
{
	guint n;
	PtHit hit[SPRITES_MAX];
} PtLayers;

static void
note_layer (PtLayers         *l,
            guint             inst,
            const LrgBakeHit *h)
{
	guint at = l->n;
	guint i;

	if (l->n == SPRITES_MAX)
	{
		/* instead of the farthest one */
		at = 0;
		for (i = 1; i < SPRITES_MAX; i++)
			if (l->hit[i].t > l->hit[at].t)
				at = i;
		if (l->hit[at].t <= h->t)
			return;
	}
	else
		l->n++;
	l->hit[at].t = h->t;
	l->hit[at].inst = inst;
	l->hit[at].tri = h->triangle;
	l->hit[at].u = h->u;
	l->hit[at].v = h->v;
	l->hit[at].backface = h->backface;
}

static inline void
xform_point (const gfloat *m,
             const gfloat *p,
             gfloat       *out)
{
	gfloat x = p[0];
	gfloat y = p[1];
	gfloat z = p[2];

	out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
	out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
	out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
}

static inline void
xform_vector (const gfloat *m,
              const gfloat *p,
              gfloat       *out)
{
	gfloat x = p[0];
	gfloat y = p[1];
	gfloat z = p[2];

	out[0] = m[0] * x + m[4] * y + m[8] * z;
	out[1] = m[1] * x + m[5] * y + m[9] * z;
	out[2] = m[2] * x + m[6] * y + m[10] * z;
}

/* A normal through the inverse matrix (its transpose). */
static inline void
xform_normal (const gfloat *inv,
              const gfloat *n,
              gfloat       *out)
{
	gfloat x = n[0];
	gfloat y = n[1];
	gfloat z = n[2];

	out[0] = inv[0] * x + inv[1] * y + inv[2] * z;
	out[1] = inv[4] * x + inv[5] * y + inv[6] * z;
	out[2] = inv[8] * x + inv[9] * y + inv[10] * z;
}

/* The transform of @in at @time; @m / @inv are scratch space. */
static inline void
inst_transform (const PtInst  *in,
                gfloat         time,
                gfloat        *m,
                gfloat        *inv,
                const gfloat **out_m,
                const gfloat **out_inv)
{
	if (in->motion == NULL)
	{
		*out_m = in->m;
		*out_inv = in->inv;
		return;
	}
	_lrg_pt_motion_at (in->motion, time, m, inv);
	*out_m = m;
	*out_inv = inv;
}

/* --- meshes that change their shape ---------------------------------------- */

/* A corner of a triangle at @time. */
static inline void
mesh_corner (const PtMesh *mesh,
             guint32       vertex,
             gfloat        time,
             gfloat       *out)
{
	const gfloat *p = mesh->pos + (gsize)vertex * 3u;
	gint          k;

	if (mesh->pos_end == NULL)
	{
		memcpy (out, p, 3 * sizeof (gfloat));
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = p[k] + (mesh->pos_end[(gsize)vertex * 3u + (gsize)k] - p[k]) * time;
}

static inline void
mesh_normal (const PtMesh *mesh,
             guint32       vertex,
             gfloat        time,
             gfloat       *out)
{
	const gfloat *p = mesh->nrm + (gsize)vertex * 3u;
	gint          k;

	if (mesh->nrm_end == NULL)
	{
		memcpy (out, p, 3 * sizeof (gfloat));
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = p[k] + (mesh->nrm_end[(gsize)vertex * 3u + (gsize)k] - p[k]) * time;
}

void
_lrg_pt_mesh_build_way (PtMesh *m)
{
	g_autofree gfloat *boxes = g_new (gfloat, (gsize)m->n_tris * 6u);
	guint              t;
	gint               j;
	gint               k;

	for (t = 0; t < m->n_tris; t++)
	{
		gfloat *b = boxes + (gsize)t * 6u;

		b[0] = b[1] = b[2] = G_MAXFLOAT;
		b[3] = b[4] = b[5] = -G_MAXFLOAT;
		for (j = 0; j < 6; j++)
		{
			gfloat p[3];

			mesh_corner (m, m->idx[(gsize)t * 3u + (gsize)(j % 3)], j < 3 ? 0.0f : 1.0f, p);
			for (k = 0; k < 3; k++)
			{
				b[k] = MIN (b[k], p[k]);
				b[3 + k] = MAX (b[3 + k], p[k]);
			}
		}
		for (k = 0; k < 3; k++)
		{
			gfloat pad = 1e-6f * MAX (fabsf (b[k]), fabsf (b[3 + k])) + 1e-9f;

			b[k] -= pad;
			b[3 + k] += pad;
		}
	}
	m->way = _lrg_bake_bvh_build_boxes (boxes, m->n_tris, &m->way_order);
}

/* _lrg_bake_bvh_trace() for a mesh that changes its shape. */
static gboolean
way_trace (const PtMesh *mesh,
           gfloat        time,
           const gfloat *o,
           const gfloat *d,
           gfloat        t_max,
           gboolean      any,
           BvhPassFunc   pass,
           gpointer      data,
           LrgBakeHit   *out)
{
	BvhRay   r;
	guint    stack[BVH_STACK];
	guint    sp = 0;
	gfloat   best = t_max;
	gboolean found = FALSE;

	if (mesh->way == NULL)
		return FALSE;
	ray_init (&r, o, d);
	stack[sp++] = 0;
	while (sp > 0)
	{
		const BvhNode *n = &mesh->way[stack[--sp]];
		gint           i;

		if (slab (&r, n, 0.0f, best) == G_MAXFLOAT)
			continue;
		if (n->count == 0)
		{
			if (sp + 2u <= BVH_STACK)
			{
				stack[sp++] = (guint)n->first + 1u;
				stack[sp++] = (guint)n->first;
			}
			continue;
		}
		for (i = 0; i < n->count; i++)
		{
			guint          tri = mesh->way_order[n->first + i];
			const guint32 *ix = mesh->idx + (gsize)tri * 3u;
			LrgBakeHit     h;
			gfloat         p[3][3];
			gfloat         e1[3];
			gfloat         e2[3];
			gfloat         a[3];
			gfloat         b[3];
			gfloat         c[3];
			gfloat         det;
			gint           k;

			for (k = 0; k < 3; k++)
				mesh_corner (mesh, ix[k], time, p[k]);
			for (k = 0; k < 3; k++)
			{
				e1[k] = p[1][k] - p[0][k];
				e2[k] = p[2][k] - p[0][k];
				c[k] = o[k] - p[0][k];
			}
			/* Moller-Trumbore */
			cross3 (d, e2, a);
			det = dot3 (e1, a);
			if (det == 0.0f || !isfinite (det))
				continue;
			h.u = dot3 (c, a) / det;
			if (h.u < 0.0f || h.u > 1.0f)
				continue;
			cross3 (c, e1, b);
			h.v = dot3 (d, b) / det;
			if (h.v < 0.0f || h.u + h.v > 1.0f)
				continue;
			h.t = dot3 (e2, b) / det;
			if (!(h.t > 0.0f) || h.t >= best)
				continue;
			h.triangle = tri;
			h.backface = det < 0.0f;
			if (pass != NULL && pass (&h, data))
				continue;
			if (any)
				return TRUE;
			best = h.t;
			found = TRUE;
			if (out != NULL)
				*out = h;
		}
	}
	return found;
}

static inline gboolean
mesh_trace (const PtMesh *mesh,
            gfloat        time,
            const gfloat *o,
            const gfloat *d,
            gfloat        t_max,
            gboolean      any,
            BvhPassFunc   pass,
            gpointer      data,
            LrgBakeHit   *out)
{
	if (mesh->pos_end != NULL)
		return way_trace (mesh, time, o, d, t_max, any, pass, data, out);
	return _lrg_bake_bvh_trace (mesh->bvh, o, d, 0.0f, t_max, any, pass, data, out);
}

static inline const PtMat *
inst_material (const PtScene *s,
               const PtInst  *in,
               guint          tri)
{
	guint slot = in->n_mats > 1u && in->mesh->tri_slot != NULL ? in->mesh->tri_slot[tri] : 0u;

	if (slot >= in->n_mats)
		slot = 0;
	return &s->mats[s->inst_mats[in->mats + slot]];
}

static inline void
mesh_uv (const PtMesh *mesh,
         guint         tri,
         gfloat        u,
         gfloat        v,
         gfloat       *out)
{
	const guint32 *ix = mesh->idx + (gsize)tri * 3u;
	gfloat         w = 1.0f - u - v;
	gint           k;

	if (mesh->uv == NULL)
	{
		out[0] = out[1] = 0.0f;
		return;
	}
	for (k = 0; k < 2; k++)
		out[k] = mesh->uv[(gsize)ix[0] * 2u + (guint)k] * w + mesh->uv[(gsize)ix[1] * 2u + (guint)k] * u
		       + mesh->uv[(gsize)ix[2] * 2u + (guint)k] * v;
}

static inline void
mesh_color (const PtMesh *mesh,
            guint         tri,
            gfloat        u,
            gfloat        v,
            gfloat       *out)
{
	const guint32 *ix = mesh->idx + (gsize)tri * 3u;
	gfloat         w = 1.0f - u - v;
	gint           k;

	if (mesh->col == NULL)
	{
		out[0] = out[1] = out[2] = out[3] = 1.0f;
		return;
	}
	for (k = 0; k < 4; k++)
		out[k] = mesh->col[(gsize)ix[0] * 4u + (guint)k] * w + mesh->col[(gsize)ix[1] * 4u + (guint)k] * u
		       + mesh->col[(gsize)ix[2] * 4u + (guint)k] * v;
}

/* Table of the display-to-linear curve of 8-bit values. */
static gfloat linear8[256];

void
_lrg_pt_tex_sample (const PtTexture *t,
                    gfloat           u,
                    gfloat           v,
                    gboolean         color,
                    gfloat          *out)
{
	gfloat        fx;
	gfloat        fy;
	gint          x0;
	gint          y0;
	gint          x1;
	gint          y1;
	const guint8 *p[4];
	gfloat        w[4];
	gint          i;
	gint          k;

	if (t->clamp)
	{
		u = CLAMP (u, 0.5f / (gfloat)t->w, 1.0f - 0.5f / (gfloat)t->w);
		v = CLAMP (v, 0.5f / (gfloat)t->h, 1.0f - 0.5f / (gfloat)t->h);
	}
	/* repeat, bilinear between texel centres */
	u -= floorf (u);
	v -= floorf (v);
	if (!(u >= 0.0f && v >= 0.0f))
		u = v = 0.0f;
	fx = u * (gfloat)t->w - 0.5f;
	fy = v * (gfloat)t->h - 0.5f;
	x0 = (gint)floorf (fx);
	y0 = (gint)floorf (fy);
	fx -= (gfloat)x0;
	fy -= (gfloat)y0;
	x1 = (x0 + 1) % t->w;
	y1 = (y0 + 1) % t->h;
	x0 = (x0 + t->w) % t->w;
	y0 = (y0 + t->h) % t->h;
	p[0] = t->rgba + ((gsize)y0 * (gsize)t->w + (gsize)x0) * 4u;
	p[1] = t->rgba + ((gsize)y0 * (gsize)t->w + (gsize)x1) * 4u;
	p[2] = t->rgba + ((gsize)y1 * (gsize)t->w + (gsize)x0) * 4u;
	p[3] = t->rgba + ((gsize)y1 * (gsize)t->w + (gsize)x1) * 4u;
	w[0] = (1.0f - fx) * (1.0f - fy);
	w[1] = fx * (1.0f - fy);
	w[2] = (1.0f - fx) * fy;
	w[3] = fx * fy;
	out[0] = out[1] = out[2] = out[3] = 0.0f;
	for (i = 0; i < 4; i++)
	{
		for (k = 0; k < 3; k++)
			out[k] += w[i] * (color ? linear8[p[i][k]] : (gfloat)p[i][k] * (1.0f / 255.0f));
		out[3] += w[i] * (gfloat)p[i][3] * (1.0f / 255.0f);
	}
}

static gfloat
surface_alpha (const PtMat  *mat,
               const PtMesh *mesh,
               guint         tri,
               gfloat        u,
               gfloat        v)
{
	gfloat a = mat->alpha;

	if (mesh->col != NULL)
	{
		gfloat c[4];

		mesh_color (mesh, tri, u, v, c);
		a *= c[3];
	}
	if (mat->tex[LRG_MATERIAL_SLOT_ALBEDO] != NULL)
	{
		gfloat uv[2];
		gfloat c[4];

		mesh_uv (mesh, tri, u, v, uv);
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_ALBEDO], uv[0], uv[1], FALSE, c);
		a *= c[3];
	}
	return a;
}

/* The alpha a ray meets: all or nothing for cutouts. */
static gfloat
surface_cover (const PtMat  *mat,
               const PtMesh *mesh,
               guint         tri,
               gfloat        u,
               gfloat        v)
{
	gfloat a;

	if (mat->alpha_mode == PT_ALPHA_NONE)
		return 1.0f;
	a = surface_alpha (mat, mesh, tri, u, v);
	if (mat->alpha_mode == PT_ALPHA_CUTOUT)
		return a < mat->cutoff ? 0.0f : 1.0f;
	return CLAMP (a, 0.0f, 1.0f);
}

/* Colour, metallic and roughness of a point: values, vertex colours and
 * maps. */
static void
surface_base (const PtInst *in,
              const PtMat  *mat,
              guint         tri,
              gfloat        u,
              gfloat        v,
              gfloat       *base,
              gfloat       *metallic,
              gfloat       *roughness)
{
	gfloat uv[2];
	gfloat c[4];
	gint   k;

	mesh_uv (in->mesh, tri, u, v, uv);
	mesh_color (in->mesh, tri, u, v, c);
	for (k = 0; k < 3; k++)
		base[k] = mat->base[k] * in->color[k] * c[k];
	*metallic = mat->metallic;
	*roughness = mat->roughness;
	if (mat->tex[LRG_MATERIAL_SLOT_ALBEDO] != NULL)
	{
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_ALBEDO], uv[0], uv[1], TRUE, c);
		for (k = 0; k < 3; k++)
			base[k] *= c[k];
	}
	if (mat->tex[LRG_MATERIAL_SLOT_METALLIC_GLOSS] != NULL)
	{
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_METALLIC_GLOSS], uv[0], uv[1], FALSE, c);
		*metallic = c[0];
		*roughness = 1.0f - c[3];
	}
	if (mat->tex[LRG_MATERIAL_SLOT_ORM] != NULL)
	{
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_ORM], uv[0], uv[1], FALSE, c);
		*roughness *= c[1];
		*metallic *= c[2];
	}
	/* brighter than white would be a source of light */
	for (k = 0; k < 3; k++)
		base[k] = CLAMP (base[k], 0.0f, 1.0f);
}

/* Whether single-sided drawing leaves out the side that was hit. */
static inline gboolean
is_culled (const PtScene *s,
           const PtMat   *mat,
           gboolean       backface)
{
	return s->v.backface_culling && !mat->two_sided && backface != mat->cull_front;
}

/* Whether the hit is where triangles meet, so that a ray may count as
 * crossing both. */
static inline gboolean
on_edge (const LrgBakeHit *h)
{
	return h->u < 1e-6f || h->v < 1e-6f || h->u + h->v > 1.0f - 1e-6f;
}

/* Whether the ray goes through a hit as if nothing were there. */
static gboolean
passes (const PtScene    *s,
        const PtInst     *in,
        guint             inst,
        const LrgBakeHit *h,
        guint32           salt,
        PtLayers         *layers)
{
	const PtMat *mat = inst_material (s, in, h->triangle);

	if (mat->sprite != PT_SPRITE_NONE)
	{
		if (layers != NULL && surface_alpha (mat, in->mesh, h->triangle, h->u, h->v) > 0.002f)
			note_layer (layers, inst, h);
		return TRUE;
	}
	if (is_culled (s, mat, h->backface))
		return TRUE;
	switch (mat->alpha_mode)
	{
	case PT_ALPHA_CUTOUT:
		return surface_alpha (mat, in->mesh, h->triangle, h->u, h->v) < mat->cutoff;
	case PT_ALPHA_BLEND:
		/* the neighbours at an edge decide alike: one surface, one chance */
		return to_unit (hash32 (salt ^ hash32 (inst * 0x9e3779b9u + (on_edge (h) ? (guint)h->backface : h->triangle))))
		       >= surface_alpha (mat, in->mesh, h->triangle, h->u, h->v);
	case PT_ALPHA_NONE:
	default:
		return FALSE;
	}
}

typedef struct
{
	const PtScene *s;
	const PtInst  *in;
	guint          inst;
	guint32        salt;
	PtLayers      *layers;
} Filter;

static gboolean
filter_hit (const LrgBakeHit *h,
            gpointer          data)
{
	const Filter *f = data;

	return passes (f->s, f->in, f->inst, h, f->salt, f->layers);
}

static gboolean
intersect (const PtScene *s,
           const PtRay   *ray,
           gfloat         t_max,
           PtHit         *hit)
{
	BvhRay   r;
	guint    stack[BVH_STACK];
	guint    sp = 0;
	guint    ni = 0;
	gfloat   best = t_max;
	gboolean found = FALSE;

	if (s->top == NULL)
		return FALSE;
	ray_init (&r, ray->o, ray->d);
	if (slab (&r, &s->top[0], 0.0f, best) == G_MAXFLOAT)
		return FALSE;
	for (;;)
	{
		const BvhNode *n = &s->top[ni];

		if (n->count > 0)
		{
			gint i;

			for (i = 0; i < n->count; i++)
			{
				guint         id = s->top_order[n->first + i];
				const PtInst *in = &s->insts[id];
				gfloat        ma[16];
				gfloat        mb[16];
				const gfloat *m;
				const gfloat *inv;
				gfloat        o[3];
				gfloat        d[3];
				Filter        filter;
				LrgBakeHit    h;

				if ((in->visibility & ray->vis) == 0)
					continue;
				inst_transform (in, ray->time, ma, mb, &m, &inv);
				xform_point (inv, ray->o, o);
				xform_vector (inv, ray->d, d);
				filter.s = s;
				filter.in = in;
				filter.inst = id;
				filter.salt = ray->salt;
				filter.layers = ray->layers;
				if (!mesh_trace (in->mesh, ray->time, o, d, best, FALSE,
				                 (in->flags & PT_INST_FILTER) ? filter_hit : NULL, &filter, &h))
					continue;
				best = h.t;
				hit->t = h.t;
				hit->inst = id;
				hit->tri = h.triangle;
				hit->u = h.u;
				hit->v = h.v;
				hit->backface = h.backface;
				found = TRUE;
			}
			if (sp == 0)
				break;
			ni = stack[--sp];
		}
		else
		{
			guint  c0 = (guint)n->first;
			guint  c1 = c0 + 1u;
			gfloat t0 = slab (&r, &s->top[c0], 0.0f, best);
			gfloat t1 = slab (&r, &s->top[c1], 0.0f, best);

			if (t1 < t0)
			{
				gfloat tt = t0;

				t0 = t1;
				t1 = tt;
				c0 = c1;
				c1 = (guint)n->first;
			}
			if (t0 == G_MAXFLOAT)
			{
				if (sp == 0)
					break;
				ni = stack[--sp];
			}
			else
			{
				ni = c0;
				if (t1 != G_MAXFLOAT && sp < BVH_STACK)
					stack[sp++] = c1;
			}
		}
	}
	return found;
}

/* The reflectance of a dielectric seen from the side with index 1 when the
 * other has @eta; @out_cos_t is the cosine of the bent ray (0 when all is
 * reflected). */
static inline gfloat
fresnel_dielectric (gfloat  cos_i,
                    gfloat  eta,
                    gfloat *out_cos_t)
{
	gfloat sin2 = (1.0f - cos_i * cos_i) / (eta * eta);
	gfloat ct;
	gfloat rs;
	gfloat rp;

	if (sin2 >= 1.0f)
	{
		*out_cos_t = 0.0f;
		return 1.0f;
	}
	ct = sqrtf (1.0f - sin2);
	*out_cos_t = ct;
	rs = (cos_i - eta * ct) / (cos_i + eta * ct);
	rp = (eta * cos_i - ct) / (eta * cos_i + ct);
	return 0.5f * (rs * rs + rp * rp);
}

/* Whether light goes straight through the surface of glass in a medium of
 * index @outside.  Frosting spreads it by about its width times the step of
 * the index: in water a rough ball of ice cannot be told from a clear one,
 * and with no step at all glass_eval() has no direction to give. */
static inline gboolean
glass_is_clear (const PtMat *mat,
                gfloat       alpha,
                gfloat       outside)
{
	return mat->thin || alpha < ALPHA_CLEAR || alpha * fabsf (mat->ior / outside - 1.0f) < 0.5f * ALPHA_CLEAR;
}

/* The index of the water around the point @t along @ray, or 1. */
static gfloat
index_around (const PtScene *s,
              const PtRay   *ray,
              gfloat         t)
{
	guint i;

	for (i = 0; i < s->n_waters; i++)
	{
		gfloat at[3];
		gint   k;

		for (k = 0; k < 3; k++)
			at[k] = ray->o[k] + ray->d[k] * t;
		if (_lrg_pt_water_below (s->waters[i], at))
			return s->waters[i]->ior;
	}
	return 1.0f;
}

/* What a shadow ray gathers in one scene. */
typedef struct
{
	const PtScene *s;
	const PtRay   *ray;
	const PtInst  *in;
	const gfloat  *inv;
	gfloat         open[3];    /* light that met nothing clear */
	gfloat         tr[3];      /* all of it, before absorption in glass */
	gfloat         depth[3];   /* absorption in glass: leaving minus entering */
	gfloat         within[3];  /* and of the bodies the ray ends in */
	guint          n_seen;     /* the last hits on the instance: + front, - back */
	gfloat         seen[8];
} Shade;

/* Dims the light by a surface; FALSE when nothing is left. */
static gboolean
shade_hit (const LrgBakeHit *h,
           gpointer          data)
{
	Shade        *sh = data;
	const PtInst *in = sh->in;
	const PtMat  *mat = inst_material (sh->s, in, h->triangle);
	gfloat        pass[3] = { 0.0f, 0.0f, 0.0f };
	gboolean      clear = FALSE;
	gfloat        a;
	gfloat        at;
	guint         i;
	gint          k;

	if (is_culled (sh->s, mat, h->backface))
		return TRUE;
	a = surface_cover (mat, in->mesh, h->triangle, h->u, h->v);
	if (!(a > 0.0f))
		return TRUE;
	/* a ray along an edge crosses the surface once, not each triangle; the
	 * two sides of a double face are two surfaces */
	at = h->backface ? -h->t : h->t;
	for (i = 0; i < MIN (sh->n_seen, G_N_ELEMENTS (sh->seen)); i++)
		if (fabsf (sh->seen[i] - at) <= 1e-6f * h->t)
			return TRUE;
	sh->seen[sh->n_seen++ % G_N_ELEMENTS (sh->seen)] = at;
	if (!sh->s->v.caustics && mat->transmission > 0.0f)
	{
		gfloat base[3];
		gfloat metallic;
		gfloat roughness;
		gfloat outside = mat->thin ? 1.0f : index_around (sh->s, sh->ray, h->t);

		surface_base (in, mat, h->triangle, h->u, h->v, base, &metallic, &roughness);
		clear = metallic < 1.0f && glass_is_clear (mat, roughness * roughness, outside);
		if (clear)
		{
			const guint32 *ix = in->mesh->idx + (gsize)h->triangle * 3u;
			gfloat         p0[3];
			gfloat         p1[3];
			gfloat         p2[3];
			gfloat         e1[3];
			gfloat         e2[3];
			gfloat         ng[3];
			gfloat         ct;
			gfloat         f;

			mesh_corner (in->mesh, ix[0], sh->ray->time, p0);
			mesh_corner (in->mesh, ix[1], sh->ray->time, p1);
			mesh_corner (in->mesh, ix[2], sh->ray->time, p2);
			for (k = 0; k < 3; k++)
			{
				e1[k] = p1[k] - p0[k];
				e2[k] = p2[k] - p0[k];
			}
			cross3 (e1, e2, ng);
			xform_normal (sh->inv, ng, ng);
			normalize3 (ng);
			f = fresnel_dielectric (MIN (fabsf (dot3 (ng, sh->ray->d)), 1.0f), mat->ior / outside, &ct);
			if (mat->thin)
				f = 2.0f * f / (1.0f + f);
			for (k = 0; k < 3; k++)
			{
				pass[k] = (1.0f - f) * mat->transmission * (1.0f - metallic)
				          * (mat->thin ? base[k] : sqrtf (base[k]));
				/* summed over entering and leaving: the way inside */
				if (!mat->thin)
				{
					sh->depth[k] += mat->sigma[k] * (h->backface ? h->t : -h->t);
					sh->within[k] += mat->sigma[k] * (h->backface ? -1.0f : 1.0f);
				}
			}
		}
	}
	for (k = 0; k < 3; k++)
	{
		sh->open[k] *= 1.0f - a;
		sh->tr[k] *= 1.0f - a + a * pass[k];
	}
	return MAX (sh->tr[0], MAX (sh->tr[1], sh->tr[2])) >= 1e-5f;
}

/* What water leaves of the light on the way; FALSE when it blocks it. */
static gboolean
shade_water (Shade         *sh,
             const PtWater *w,
             gfloat         t_max,
             gboolean       in_water)
{
	const gfloat  *d = sh->ray->d;
	gfloat         enter = -G_MAXFLOAT;
	gfloat         end = G_MAXFLOAT;
	gfloat         from = 0.0f;
	gfloat         way = 0.0f;
	gfloat         o[3];
	gfloat         n[3];
	gfloat         t = 0.0f;
	gboolean       surface;
	gint           k;

	memcpy (o, sh->ray->o, sizeof o);
	if (!_lrg_pt_water_sides (w, o, d, &enter, &end))
	{
		enter = G_MAXFLOAT;
		end = 0.0f;
	}
	end = CLAMP (end, 0.0f, t_max);
	surface = _lrg_pt_water_hit (w, o, d, end, in_water, &t, n);
	if (surface)
		way = in_water ? t : end - t;
	else if (in_water)
		way = end;
	else if (enter > 0.0f && enter < end)
	{
		/* in through an open side, and perhaps up through the surface */
		from = enter;
		for (k = 0; k < 3; k++)
			o[k] += d[k] * from;
		if (_lrg_pt_water_below (w, o))
		{
			surface = _lrg_pt_water_hit (w, o, d, end - from, TRUE, &t, n);
			way = surface ? t : end - from;
		}
	}
	for (k = 0; k < 3; k++)
	{
		if (w->sigma[k] > 0.0f && way > 0.0f)
		{
			sh->tr[k] *= expf (-w->sigma[k] * way);
			sh->open[k] *= expf (-w->sigma[k] * way);
		}
	}
	if (surface)
	{
		gfloat ct;
		gfloat f;

		if (sh->s->v.caustics)
			return FALSE;
		/* seen from the air whichever way the light goes */
		f = fresnel_dielectric (MIN (fabsf (dot3 (n, d)), 1.0f), w->ior, &ct);
		for (k = 0; k < 3; k++)
		{
			sh->tr[k] *= 1.0f - f;
			sh->open[k] = 0.0f;
		}
	}
	return TRUE;
}

/*
 * How much light crosses the segment: @open what met nothing or only
 * holes, @clear what went through clear glass or water.  @in_water: the
 * number of the water the segment starts in, or G_MAXUINT.
 */
static gboolean
shadow (const PtScene *s,
        const PtRay   *ray,
        gfloat         t_max,
        guint          in_water,
        gfloat        *open,
        gfloat        *clear)
{
	BvhRay r;
	Shade  sh;
	guint  stack[BVH_STACK];
	guint  sp = 0;
	guint  w;
	gint   k;

	memset (&sh, 0, sizeof sh);
	sh.s = s;
	sh.ray = ray;
	for (k = 0; k < 3; k++)
		sh.open[k] = sh.tr[k] = 1.0f;
	for (w = 0; w < s->n_waters; w++)
		if (!shade_water (&sh, s->waters[w], t_max, w == in_water))
			return FALSE;

	ray_init (&r, ray->o, ray->d);
	if (s->top != NULL)
		stack[sp++] = 0;
	while (sp > 0)
	{
		const BvhNode *n = &s->top[stack[--sp]];
		gint           i;

		if (slab (&r, n, 0.0f, t_max) == G_MAXFLOAT)
			continue;
		if (n->count == 0)
		{
			if (sp + 2u <= BVH_STACK)
			{
				stack[sp++] = (guint)n->first + 1u;
				stack[sp++] = (guint)n->first;
			}
			continue;
		}
		for (i = 0; i < n->count; i++)
		{
			const PtInst *in = &s->insts[s->top_order[n->first + i]];
			gfloat        ma[16];
			gfloat        mb[16];
			const gfloat *m;
			gfloat        o[3];
			gfloat        d[3];

			if ((in->visibility & LRG_PATH_TRACER_VISIBLE_SHADOW) == 0)
				continue;
			inst_transform (in, ray->time, ma, mb, &m, &sh.inv);
			xform_point (sh.inv, ray->o, o);
			xform_vector (sh.inv, ray->d, d);
			sh.in = in;
			sh.n_seen = 0;
			if (mesh_trace (in->mesh, ray->time, o, d, t_max, TRUE,
			                (in->flags & (PT_INST_FILTER | PT_INST_CLEAR)) ? shade_hit : NULL, &sh, NULL))
				return FALSE;
		}
	}
	for (w = 0; w < s->n_smokes; w++)
	{
		gfloat left = _lrg_pt_smoke_left (s->smokes[w], ray->o, ray->d, t_max);

		for (k = 0; k < 3; k++)
		{
			sh.open[k] *= left;
			sh.tr[k] *= left;
		}
	}
	for (k = 0; k < 3; k++)
	{
		/* a lamp inside coloured glass */
		if (t_max < PT_FAR)
			sh.depth[k] += MAX (sh.within[k], 0.0f) * t_max;
		open[k] = sh.open[k];
		clear[k] = MAX (sh.tr[k] - sh.open[k], 0.0f) * MIN (expf (-sh.depth[k]), 1.0f);
	}
	return TRUE;
}

/* ==========================================================================
 * Reflection tables
 * ========================================================================== */

static gfloat lut_a[LUT_N][LUT_N];      /* [roughness][cosine]: GGX albedo of F0 */
static gfloat lut_b[LUT_N][LUT_N];      /* and of F90 */
static gfloat lut_sheen[LUT_N][LUT_N];

static inline gfloat
lut_read (gfloat       table[LUT_N][LUT_N],
          gfloat       rough,
          gfloat       cosine)
{
	gfloat y = CLAMP (rough, 0.0f, 1.0f) * (gfloat)(LUT_N - 1);
	gfloat x = CLAMP (cosine, 0.0f, 1.0f) * (gfloat)(LUT_N - 1);
	gint   j = MIN ((gint)y, LUT_N - 2);
	gint   i = MIN ((gint)x, LUT_N - 2);

	y -= (gfloat)j;
	x -= (gfloat)i;
	return (table[j][i] * (1.0f - x) + table[j][i + 1] * x) * (1.0f - y)
	       + (table[j + 1][i] * (1.0f - x) + table[j + 1][i + 1] * x) * y;
}

static inline gfloat
ggx_alpha (gfloat rough)
{
	return MAX (rough * rough, ALPHA_MIN);
}

/* sqrt (a^2 + (1 - a^2) c^2) of the Smith terms */
static inline gfloat
smith_root (gfloat a2,
            gfloat c)
{
	return sqrtf (a2 + (1.0f - a2) * c * c);
}

/* A half vector in proportion to the normals visible from @v (local
 * space), by the spherical cap method (Dupuy and Benyoub 2023). */
static inline void
sample_vndf (const gfloat *v,
             gfloat        ax,
             gfloat        ay,
             gfloat        u1,
             gfloat        u2,
             gfloat       *h)
{
	gfloat w[3];
	gfloat phi = 2.0f * PT_PI * u1;
	gfloat z;
	gfloat s;

	w[0] = v[0] * ax;
	w[1] = v[1] * ay;
	w[2] = v[2];
	normalize3 (w);
	z = (1.0f - u2) * (1.0f + w[2]) - w[2];
	s = sqrtf (CLAMP (1.0f - z * z, 0.0f, 1.0f));
	h[0] = (s * cosf (phi) + w[0]) * ax;
	h[1] = (s * sinf (phi) + w[1]) * ay;
	h[2] = MAX (z + w[2], 1e-9f);
	normalize3 (h);
}

static inline gfloat
pow5 (gfloat x)
{
	gfloat y = x * x;

	return y * y * x;
}

/* The Charlie sheen lobe times pi-free visibility (Estevez and Kulla 2017,
 * Neubelt's visibility). */
static inline gfloat
sheen_lobe (gfloat rough,
            gfloat nl,
            gfloat nv,
            gfloat nh)
{
	gfloat a = MAX (rough * rough, 0.005f);
	gfloat s2 = MAX (1.0f - nh * nh, 0.0f);
	gfloat d = (2.0f + 1.0f / a) * powf (s2, 0.5f / a) * (0.5f * PT_INV_PI);

	return d / (4.0f * MAX (nl + nv - nl * nv, 1e-4f));
}

/* What GGX with the widths @ax and @ay returns towards @v (local space): the
 * mean of @n samples over half a turn, or a whole one.  @out_a weighs F0
 * and @out_b F90. */
static void
ggx_albedo (const gfloat *v,
            gfloat        ax,
            gfloat        ay,
            guint         n,
            gboolean      whole_turn,
            gfloat       *out_a,
            gfloat       *out_b)
{
	const gfloat rv = sqrtf (v[0] * v[0] * ax * ax + v[1] * v[1] * ay * ay + v[2] * v[2]);
	gdouble      sa = 0.0;
	gdouble      sb = 0.0;
	guint        i;

	for (i = 0; i < n; i++)
	{
		/* evenly spread points: the turn goes on by the golden ratio */
		gdouble u1 = 0.5 + (gdouble)i * 0.6180339887498949;
		gdouble u2 = ((gdouble)i + 0.5) / (gdouble)n;
		gfloat  h[3];
		gfloat  l[3];
		gfloat  vh;
		gfloat  rl;
		gfloat  w;
		gfloat  fc;

		u1 -= floor (u1);
		sample_vndf (v, ax, ay, (gfloat)(whole_turn ? u1 : 0.5 * u1), (gfloat)u2, h);
		vh = dot3 (v, h);
		l[0] = 2.0f * vh * h[0] - v[0];
		l[1] = 2.0f * vh * h[1] - v[1];
		l[2] = 2.0f * vh * h[2] - v[2];
		if (l[2] <= 0.0f)
			continue;
		/* the weight of a visible-normal sample is G2 / G1 */
		rl = sqrtf (l[0] * l[0] * ax * ax + l[1] * l[1] * ay * ay + l[2] * l[2]);
		w = l[2] * (v[2] + rv) / (v[2] * rl + l[2] * rv);
		fc = pow5 (1.0f - CLAMP (vh, 0.0f, 1.0f));
		sa += (gdouble)((1.0f - fc) * w);
		sb += (gdouble)(fc * w);
	}
	*out_a = (gfloat)(sa / (gdouble)n);
	*out_b = (gfloat)(sb / (gdouble)n);
}

/* One roughness of the tables. */
static void
lut_row (guint    j,
         gpointer data)
{
	gfloat rough = (gfloat)j / (gfloat)(LUT_N - 1);
	gfloat alpha = ggx_alpha (rough);
	gint   i;
	gint   a;
	gint   b;

	for (i = 0; i < LUT_N; i++)
	{
		gfloat  nv = MAX ((gfloat)i / (gfloat)(LUT_N - 1), 1e-3f);
		gfloat  v[3];
		gdouble ss = 0.0;

		v[0] = sqrtf (1.0f - nv * nv);
		v[1] = 0.0f;
		v[2] = nv;
		ggx_albedo (v, alpha, alpha, 256u, FALSE, &lut_a[j][i], &lut_b[j][i]);
		/* sheen: uniform directions */
		for (a = 0; a < 16; a++)
		{
			for (b = 0; b < 16; b++)
			{
				gfloat phi = 2.0f * PT_PI * ((gfloat)a + 0.5f) / 16.0f;
				gfloat z = ((gfloat)b + 0.5f) / 16.0f;
				gfloat s = sqrtf (1.0f - z * z);
				gfloat h[3];

				h[0] = s * cosf (phi) + v[0];
				h[1] = s * sinf (phi) + v[1];
				h[2] = z + v[2];
				normalize3 (h);
				ss += (gdouble)(sheen_lobe (rough, z, nv, h[2]) * z * 2.0f * PT_PI);
			}
		}
		lut_sheen[j][i] = (gfloat)(ss / 256.0);
	}
}

void
_lrg_pt_tables_init (void)
{
	static gsize done = 0;
	gint         i;

	if (!g_once_init_enter (&done))
		return;
	for (i = 0; i < 256; i++)
		linear8[i] = to_linear ((gfloat)i / 255.0f);
	_lrg_pt_parallel (LUT_N, MAX ((guint)g_get_num_processors (), 1u), lut_row, NULL);
	g_once_init_leave (&done, 1);
}

/* --- brushed surfaces ------------------------------------------------------- */

/* The same two numbers by roughness, anisotropy, the root of the cosine, and
 * how far the view leans the way the facets do. */
static gfloat lut_brushed[BRUSHED_R][BRUSHED_K][BRUSHED_C][BRUSHED_T][2];

/* The widths along and across the direction the facets lean. */
static inline void
brushed_widths (gfloat  alpha,
                gfloat  anisotropy,
                gfloat *out_ax,
                gfloat *out_ay)
{
	*out_ax = MAX (alpha * (1.0f + anisotropy), 0.002f);
	*out_ay = MAX (alpha * (1.0f - anisotropy), 0.002f);
}

static void
brushed_row (guint    index,
             gpointer data)
{
	guint  j = index / BRUSHED_K;
	guint  k = index % BRUSHED_K;
	gfloat ax;
	gfloat ay;
	guint  c;
	guint  t;

	brushed_widths (ggx_alpha ((gfloat)j / (gfloat)(BRUSHED_R - 1)), (gfloat)k / (gfloat)(BRUSHED_K - 1), &ax, &ay);
	for (c = 0; c < BRUSHED_C; c++)
	{
		gfloat root = (gfloat)c / (gfloat)(BRUSHED_C - 1);
		gfloat nv = MAX (root * root, 1e-3f);
		gfloat s = sqrtf (1.0f - nv * nv);

		for (t = 0; t < BRUSHED_T; t++)
		{
			gfloat along = (gfloat)t / (gfloat)(BRUSHED_T - 1);
			gfloat v[3];

			v[0] = s * along;
			v[1] = s * sqrtf (1.0f - along * along);
			v[2] = nv;
			ggx_albedo (v, ax, ay, 256u, TRUE, &lut_brushed[j][k][c][t][0], &lut_brushed[j][k][c][t][1]);
		}
	}
}

/* Made when a scene has such a surface: it takes a moment. */
static void
brushed_init (void)
{
	static gsize done = 0;

	if (!g_once_init_enter (&done))
		return;
	_lrg_pt_parallel (BRUSHED_R * BRUSHED_K, MAX ((guint)g_get_num_processors (), 1u), brushed_row, NULL);
	g_once_init_leave (&done, 1);
}

/* @along: the part of the view direction in the direction the facets lean. */
static void
brushed_read (gfloat  rough,
              gfloat  anisotropy,
              gfloat  nv,
              gfloat  along,
              gfloat *out_a,
              gfloat *out_b)
{
	static const gint size[4] = { BRUSHED_R, BRUSHED_K, BRUSHED_C, BRUSHED_T };
	gfloat            x[4];
	gint              at[4];
	gint              i;
	gint              k;

	nv = CLAMP (nv, 0.0f, 1.0f);
	x[0] = rough;
	x[1] = anisotropy;
	x[2] = sqrtf (nv);
	x[3] = along / MAX (sqrtf (1.0f - nv * nv), 1e-6f);
	for (k = 0; k < 4; k++)
	{
		x[k] = CLAMP (x[k], 0.0f, 1.0f) * (gfloat)(size[k] - 1);
		at[k] = MIN ((gint)x[k], size[k] - 2);
		x[k] -= (gfloat)at[k];
	}
	*out_a = *out_b = 0.0f;
	for (i = 0; i < 16; i++)
	{
		const gfloat *cell = lut_brushed[at[0] + (i & 1)][at[1] + ((i >> 1) & 1)][at[2] + ((i >> 2) & 1)]
		                                [at[3] + ((i >> 3) & 1)];
		gfloat        w = 1.0f;

		for (k = 0; k < 4; k++)
			w *= ((i >> k) & 1) != 0 ? x[k] : 1.0f - x[k];
		*out_a += w * cell[0];
		*out_b += w * cell[1];
	}
}

/* ==========================================================================
 * Surfaces
 * ========================================================================== */

typedef struct
{
	const PtMat *mat;
	guint32      layer_bit;
	gboolean     front;         /* the outside was hit */
	gfloat       p[3];
	gfloat       lift[3];       /* p moved onto the smooth surface the facet stands for */
	gfloat       eps;
	gfloat       ng[3];         /* geometric normal on the viewer's side */
	gfloat       n[3];          /* shading normal, same side */
	gfloat       nc[3];         /* the same without the normal map */
	gfloat       base[3];
	gfloat       metallic;
	gfloat       roughness;
	gfloat       emission[3];

	/* the layers */
	gfloat       alpha;
	gfloat       spec0[3];      /* specular reflectance: facing, and what grazing adds */
	gfloat       spec1[3];
	gfloat       under;         /* light that passes coat and sheen */
	gfloat       spec[3];       /* directional albedo of the specular layer */
	gfloat       refl[3];       /* matt reflection */
	gfloat       tran[3];       /* matt transmission */
	gfloat       sheen[3];
	gfloat       coat;
	gfloat       coat_alpha;
	gfloat       coat_boost;
	gfloat       skin[3];       /* light that enters the body, before its colour */
	gfloat       pick[6];       /* chances: coat, sheen, specular, reflection, transmission, body */
	gboolean     brushed;       /* the highlight is stretched: */
	gfloat       tx[3];         /* along this */
	gfloat       ty[3];
	gfloat       ax;
	gfloat       ay;
} Surf;

/* Turns @n so that it does not face away from the viewer. */
static inline void
face_viewer (gfloat       *n,
             const gfloat *wo)
{
	gfloat c = dot3 (n, wo);
	gint   k;

	if (c >= 0.01f)
		return;
	for (k = 0; k < 3; k++)
		n[k] += (0.01f - c) * wo[k];
	normalize3 (n);
}

static inline gfloat
smooth (gfloat a,
        gfloat b,
        gfloat x)
{
	x = CLAMP ((x - a) / (b - a), 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

/* The colour of a decal's map at box coordinates @u, @v. */
static void
decal_texel (const PtDecal *d,
             guint          map,
             gfloat         u,
             gfloat         v,
             gfloat        *out)
{
	const PtTexture *t = d->tex[map];
	gfloat           hx = 0.5f / (gfloat)t->w;
	gfloat           hy = 0.5f / (gfloat)t->h;

	/* never past the edge of the rectangle */
	u = CLAMP (d->rect[0] + u * d->rect[2], d->rect[0] + hx, MAX (d->rect[0] + d->rect[2] - hx, d->rect[0] + hx));
	v = CLAMP (d->rect[1] + v * d->rect[3], d->rect[1] + hy, MAX (d->rect[1] + d->rect[3] - hy, d->rect[1] + hy));
	_lrg_pt_tex_sample (t, u, v, FALSE, out);
}

/* lrg_decal_one() of LRG_DECAL_GLSL. */
static void
paint_decal (const PtDecal *d,
             Surf          *f)
{
	gfloat l[3];
	gfloat col[4];
	gfloat t[4];
	gfloat a;
	gfloat w;
	gint   k;

	if ((d->layers & f->layer_bit) == 0)
		return;
	xform_point (d->inv, f->p, l);
	if (fabsf (l[0]) > 0.5f || fabsf (l[1]) > 0.5f || fabsf (l[2]) > 0.5f)
		return;
	a = d->opacity * smooth (d->fade_end - 1e-4f, d->fade_start, dot3 (f->ng, d->up));
	if (d->depth_fade > 0.0f)
		a *= 1.0f - smooth (1.0f - d->depth_fade, 1.0f, fabsf (l[1]) * 2.0f);
	if (!(a > 0.0f))
		return;
	memcpy (col, d->color, sizeof col);
	if (d->tex[0] != NULL)
	{
		decal_texel (d, 0, l[0] + 0.5f, l[2] + 0.5f, t);
		for (k = 0; k < 4; k++)
			col[k] *= t[k];
	}
	w = CLAMP (a * col[3], 0.0f, 1.0f);
	if (!(w > 0.0f))
		return;
	if (d->channels & LRG_DECAL_CHANNEL_ALBEDO)
	{
		for (k = 0; k < 3; k++)
		{
			gfloat c = to_linear (col[k]);

			if (d->blend == LRG_DECAL_BLEND_MULTIPLY)
				f->base[k] *= 1.0f + (c - 1.0f) * w;
			else if (d->blend == LRG_DECAL_BLEND_ADD)
				f->base[k] += c * w;
			else
				f->base[k] += (c - f->base[k]) * w;
			f->base[k] = CLAMP (f->base[k], 0.0f, 1.0f);
		}
	}
	if ((d->channels & LRG_DECAL_CHANNEL_NORMAL) && d->tex[1] != NULL)
	{
		gfloat n[3];
		gfloat share = CLAMP (w * d->normal_strength, 0.0f, 1.0f);

		decal_texel (d, 1, l[0] + 0.5f, l[2] + 0.5f, t);
		for (k = 0; k < 3; k++)
			n[k] = d->x[k] * (t[0] * 2.0f - 1.0f) - d->z[k] * (t[1] * 2.0f - 1.0f) + d->up[k] * (t[2] * 2.0f - 1.0f);
		if (normalize3 (n) > 1e-6f)
		{
			for (k = 0; k < 3; k++)
				n[k] = f->n[k] + (n[k] - f->n[k]) * share;
			if (normalize3 (n) > 1e-6f)
				memcpy (f->n, n, sizeof n);
		}
	}
	if (d->channels & (LRG_DECAL_CHANNEL_ROUGHNESS | LRG_DECAL_CHANNEL_METALLIC))
	{
		gfloat rough = d->roughness;
		gfloat metal = d->metallic;

		if (d->tex[2] != NULL)
		{
			decal_texel (d, 2, l[0] + 0.5f, l[2] + 0.5f, t);
			rough = t[1];
			metal = t[2];
		}
		if (d->channels & LRG_DECAL_CHANNEL_ROUGHNESS)
			f->roughness += (CLAMP (rough, 0.0f, 1.0f) - f->roughness) * w;
		if (d->channels & LRG_DECAL_CHANNEL_METALLIC)
			f->metallic += (CLAMP (metal, 0.0f, 1.0f) - f->metallic) * w;
	}
}

/* Every decal over the point, in their order. */
static void
paint_decals (const PtScene *s,
              Surf          *f)
{
	guint stack[BVH_STACK];
	guint found[DECALS_MAX];
	guint n_found = 0;
	guint sp = 0;
	guint i;

	if (s->decal_top == NULL)
		return;
	stack[sp++] = 0;
	while (sp > 0)
	{
		const BvhNode *n = &s->decal_top[stack[--sp]];

		if (f->p[0] < n->bmin[0] || f->p[1] < n->bmin[1] || f->p[2] < n->bmin[2]
		    || f->p[0] > n->bmax[0] || f->p[1] > n->bmax[1] || f->p[2] > n->bmax[2])
			continue;
		if (n->count == 0)
		{
			if (sp + 2u <= BVH_STACK)
			{
				stack[sp++] = (guint)n->first + 1u;
				stack[sp++] = (guint)n->first;
			}
			continue;
		}
		for (i = 0; i < (guint)n->count; i++)
		{
			guint          id = s->decal_order[(guint)n->first + i];
			const PtDecal *d = &s->decals[id];
			guint          at;

			if (f->p[0] < d->box[0] || f->p[1] < d->box[1] || f->p[2] < d->box[2]
			    || f->p[0] > d->box[3] || f->p[1] > d->box[4] || f->p[2] > d->box[5])
				continue;
			/* full: the topmost ones count */
			if (n_found == DECALS_MAX)
			{
				if (id < found[0])
					continue;
				memmove (found, found + 1, (DECALS_MAX - 1) * sizeof found[0]);
				n_found--;
			}
			for (at = n_found; at > 0 && found[at - 1u] > id; at--)
				found[at] = found[at - 1u];
			found[at] = id;
			n_found++;
		}
	}
	for (i = 0; i < n_found; i++)
		paint_decal (&s->decals[found[i]], f);
}

/* Fills the material of a hit. */
static void
surface_at (const PtScene *s,
            const PtRay   *ray,
            const PtHit   *hit,
            Surf          *f)
{
	const PtInst  *in = &s->insts[hit->inst];
	const PtMesh  *mesh = in->mesh;
	const PtMat   *mat = inst_material (s, in, hit->tri);
	const guint32 *ix = mesh->idx + (gsize)hit->tri * 3u;
	gfloat         p[3][3];
	gfloat         w[3];
	gfloat         ma[16];
	gfloat         mb[16];
	const gfloat  *m;
	const gfloat  *inv;
	gfloat         e1[3];
	gfloat         e2[3];
	gfloat         po[3];
	gfloat         ng[3];
	gfloat         n[3];
	gfloat         uv[2];
	gfloat         c[4];
	gfloat         wo[3];
	gfloat         big;
	gfloat         dist2;
	gint           j;
	gint           k;

	inst_transform (in, ray->time, ma, mb, &m, &inv);
	w[0] = 1.0f - hit->u - hit->v;
	w[1] = hit->u;
	w[2] = hit->v;
	for (j = 0; j < 3; j++)
		mesh_corner (mesh, ix[j], ray->time, p[j]);
	for (k = 0; k < 3; k++)
	{
		e1[k] = p[1][k] - p[0][k];
		e2[k] = p[2][k] - p[0][k];
		po[k] = p[0][k] * w[0] + p[1][k] * w[1] + p[2][k] * w[2];
		wo[k] = -ray->d[k];
	}
	cross3 (e1, e2, ng);
	xform_normal (inv, ng, f->ng);
	normalize3 (f->ng);
	xform_point (m, po, f->p);
	memcpy (f->lift, f->p, sizeof f->lift);
	big = MAX (fabsf (f->p[0]), MAX (fabsf (f->p[1]), fabsf (f->p[2])));
	big = MAX (big, in->scale * MAX (fabsf (po[0]), MAX (fabsf (po[1]), fabsf (po[2]))));
	f->eps = PT_EPS * MAX (big, 1e-3f);
	f->mat = mat;
	f->layer_bit = in->layer_bit;
	f->front = !hit->backface;

	/* the viewer's side */
	if (hit->backface)
	{
		for (k = 0; k < 3; k++)
		{
			ng[k] = -ng[k];
			f->ng[k] = -f->ng[k];
		}
	}

	if (mesh->nrm != NULL)
	{
		gfloat lift[3] = { 0.0f, 0.0f, 0.0f };
		gfloat vn[3][3];
		gfloat side;
		gfloat reach;

		for (k = 0; k < 3; k++)
			n[k] = 0.0f;
		for (j = 0; j < 3; j++)
		{
			mesh_normal (mesh, ix[j], ray->time, vn[j]);
			for (k = 0; k < 3; k++)
				n[k] += vn[j][k] * w[j];
		}
		side = dot3 (n, ng) < 0.0f ? -1.0f : 1.0f;
		for (k = 0; k < 3; k++)
			n[k] *= side;
		xform_normal (inv, n, f->nc);
		if (normalize3 (f->nc) < 1e-20f)
			memcpy (f->nc, f->ng, sizeof f->nc);
		else if (mat->transmission <= 0.0f)
		{
			/* Hanika 2021: rays start above the facet, on the smooth
			 * surface its vertex normals describe, so that the facets do
			 * not shade each other where the light grazes them */
			for (j = 0; j < 3; j++)
			{
				const gfloat *nv = vn[j];
				gfloat        q[3];
				gfloat        dist;

				for (k = 0; k < 3; k++)
					q[k] = po[k] - p[j][k];
				dist = MIN (dot3 (q, nv) * side, 0.0f);
				for (k = 0; k < 3; k++)
					lift[k] -= w[j] * dist * nv[k] * side;
			}
			/* normals of a box smoothed over its corners would lift far */
			reach = 0.05f * sqrtf (sqrtf (dot3 (ng, ng)));
			dist2 = dot3 (lift, lift);
			if (dist2 > reach * reach)
			{
				reach /= sqrtf (dist2);
				for (k = 0; k < 3; k++)
					lift[k] *= reach;
			}
			for (k = 0; k < 3; k++)
				lift[k] += po[k];
			xform_point (m, lift, f->lift);
		}
	}
	else
		memcpy (f->nc, f->ng, sizeof f->nc);
	mesh_uv (mesh, hit->tri, hit->u, hit->v, uv);
	memcpy (f->n, f->nc, sizeof f->n);

	/* the normal map, in the frame the lit shader uses: the directions the
	 * texture coordinates grow in */
	if (mat->tex[LRG_MATERIAL_SLOT_NORMAL] != NULL && mesh->uv != NULL)
	{
		const gfloat *t0 = mesh->uv + (gsize)ix[0] * 2u;
		const gfloat *t1 = mesh->uv + (gsize)ix[1] * 2u;
		const gfloat *t2 = mesh->uv + (gsize)ix[2] * 2u;
		gfloat        a = t1[0] - t0[0];
		gfloat        b = t1[1] - t0[1];
		gfloat        cc = t2[0] - t0[0];
		gfloat        dd = t2[1] - t0[1];
		gfloat        det = a * dd - b * cc;

		if (fabsf (det) > 1e-20f)
		{
			gfloat tx[4];
			gfloat tv[3];
			gfloat bv[3];

			_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_NORMAL], uv[0], uv[1], FALSE, tx);
			for (k = 0; k < 3; k++)
			{
				tv[k] = (e1[k] * dd - e2[k] * b) / det;
				bv[k] = (e2[k] * a - e1[k] * cc) / det;
			}
			xform_vector (m, tv, tv);
			xform_vector (m, bv, bv);
			a = dot3 (tv, f->nc);
			b = dot3 (bv, f->nc);
			for (k = 0; k < 3; k++)
			{
				tv[k] -= a * f->nc[k];
				bv[k] -= b * f->nc[k];
			}
			normalize3 (tv);
			normalize3 (bv);
			tx[0] = (tx[0] * 2.0f - 1.0f) * mat->normal_scale;
			tx[1] = (tx[1] * 2.0f - 1.0f) * mat->normal_scale;
			tx[2] = tx[2] * 2.0f - 1.0f;
			for (k = 0; k < 3; k++)
				f->n[k] = tv[k] * tx[0] + bv[k] * tx[1] + f->nc[k] * tx[2];
			if (normalize3 (f->n) < 1e-6f)
				memcpy (f->n, f->nc, sizeof f->n);
		}
	}
	if (mat->detail.on)
	{
		/* ripples of the water shader on a river */
		gfloat s2[2];
		gfloat side = f->n[1] < 0.0f ? -1.0f : 1.0f;

		_lrg_pt_detail_slopes (&mat->detail, f->p[0], f->p[2], s2);
		f->n[0] -= side * s2[0];
		f->n[2] -= side * s2[1];
		normalize3 (f->n);
	}
	face_viewer (f->nc, wo);
	face_viewer (f->n, wo);

	f->brushed = FALSE;
	if (mat->anisotropy != 0.0f)
	{
		gfloat t[3] = { 0.0f, 0.0f, 0.0f };

		/* the direction the texture coordinate u grows in, as the lit
		 * shader has it */
		if (mesh->uv != NULL)
		{
			const gfloat *t0 = mesh->uv + (gsize)ix[0] * 2u;
			const gfloat *t1 = mesh->uv + (gsize)ix[1] * 2u;
			const gfloat *t2 = mesh->uv + (gsize)ix[2] * 2u;
			gfloat        b = t1[1] - t0[1];
			gfloat        dd = t2[1] - t0[1];
			gfloat        det = (t1[0] - t0[0]) * dd - b * (t2[0] - t0[0]);

			for (k = 0; k < 3 && fabsf (det) > 1e-20f; k++)
				t[k] = (e1[k] * dd - e2[k] * b) / det;
			xform_vector (m, t, t);
		}
		big = dot3 (t, f->n);
		for (k = 0; k < 3; k++)
			t[k] -= big * f->n[k];
		if (normalize3 (t) < 1e-12f)
		{
			const gfloat up[3] = { fabsf (f->n[1]) < 0.9f ? 0.0f : 1.0f, fabsf (f->n[1]) < 0.9f ? 1.0f : 0.0f, 0.0f };

			cross3 (up, f->n, t);
			normalize3 (t);
		}
		cross3 (f->n, t, f->ty);
		for (k = 0; k < 3; k++)
			f->tx[k] = t[k] * mat->turn[0] + f->ty[k] * mat->turn[1];
		cross3 (f->n, f->tx, f->ty);
		f->brushed = TRUE;
	}

	/* colours and maps */
	surface_base (in, mat, hit->tri, hit->u, hit->v, f->base, &f->metallic, &f->roughness);
	memcpy (f->emission, mat->emission, sizeof f->emission);
	if (mat->tex[LRG_MATERIAL_SLOT_EMISSION] != NULL)
	{
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_EMISSION], uv[0], uv[1], TRUE, c);
		for (k = 0; k < 3; k++)
			f->emission[k] *= c[k];
	}
	if (s->n_decals > 0 && !mat->unlit && mat->transmission <= 0.0f)
	{
		paint_decals (s, f);
		face_viewer (f->n, wo);
	}
}

/* Shares the light out over the layers for the view direction @wo. */
static void
surface_layers (Surf         *f,
                const gfloat *wo)
{
	const PtMat *mat = f->mat;
	gfloat nv = dot3 (f->n, wo);
	gfloat a;
	gfloat b;
	gfloat ess;
	gfloat d0 = (mat->ior - 1.0f) / (mat->ior + 1.0f);
	gfloat top = 0.0f;
	gfloat coat_albedo = 0.0f;
	gfloat sheen_albedo = 0.0f;
	gfloat dielectric;
	gfloat tint[3];
	gfloat sum;
	gint   k;

	if (f->brushed)
		brushed_read (f->roughness, fabsf (mat->anisotropy), nv, fabsf (dot3 (mat->anisotropy > 0.0f ? f->tx : f->ty, wo)),
		              &a, &b);
	else
	{
		a = lut_read (lut_a, f->roughness, nv);
		b = lut_read (lut_b, f->roughness, nv);
	}
	ess = MAX (a + b, 1e-3f);
	d0 *= d0;
	f->alpha = ggx_alpha (f->roughness);
	brushed_widths (f->alpha, mat->anisotropy, &f->ax, &f->ay);
	f->under = 1.0f;

	f->coat = mat->clearcoat;
	if (f->coat > 0.0f)
	{
		gfloat cv = dot3 (f->nc, wo);
		gfloat ca = lut_read (lut_a, mat->clearcoat_roughness, cv);
		gfloat cb = lut_read (lut_b, mat->clearcoat_roughness, cv);

		f->coat_alpha = ggx_alpha (mat->clearcoat_roughness);
		f->coat_boost = 1.0f + 0.04f * (1.0f / MAX (ca + cb, 1e-3f) - 1.0f);
		coat_albedo = f->coat * (0.04f * ca + cb) * f->coat_boost;
		f->under *= 1.0f - coat_albedo;
	}
	for (k = 0; k < 3; k++)
	{
		f->sheen[k] = mat->sheen[k];
		top = MAX (top, f->sheen[k]);
	}
	if (top > 0.0f)
	{
		gfloat e = lut_read (lut_sheen, mat->sheen_roughness, nv);
		gfloat cap = e > 1.0f ? 1.0f / e : 1.0f;

		for (k = 0; k < 3; k++)
			f->sheen[k] *= cap * f->under;
		sheen_albedo = luminance (f->sheen) * e;
		f->under *= 1.0f - top * e * cap;
	}
	/* dielectric and metal are mixed after the fact, each with the light
	 * its facets pass on to each other: 1 / ess - 1 comes back, tinted */
	dielectric = 1.0f + d0 * (1.0f / ess - 1.0f);
	for (k = 0; k < 3; k++)
	{
		gfloat metal = 1.0f + f->base[k] * (1.0f / ess - 1.0f);
		gfloat matt;

		f->spec0[k] = (1.0f - f->metallic) * dielectric * d0 + f->metallic * metal * f->base[k];
		f->spec1[k] = (1.0f - f->metallic) * dielectric * (1.0f - d0) + f->metallic * metal * (1.0f - f->base[k]);
		/* a and b weigh (1 - fc) and fc */
		f->spec[k] = MIN (f->spec0[k] * (a + b) + f->spec1[k] * b, 1.0f);
		matt = f->base[k] * (1.0f - f->metallic) * f->under
		       * (1.0f - MIN ((d0 * a + b) * dielectric, 1.0f));
		f->refl[k] = matt * (1.0f - mat->translucency);
		f->tran[k] = matt * mat->translucency * mat->translucency_color[k];
		f->skin[k] = 0.0f;
	}
	f->pick[5] = 0.0f;
	if (mat->subsurface > 0.0f && f->front)
	{
		/* a part of the matt light goes in instead */
		for (k = 0; k < 3; k++)
		{
			f->skin[k] = (1.0f - f->metallic) * f->under * (1.0f - MIN ((d0 * a + b) * dielectric, 1.0f))
			             * (1.0f - mat->translucency) * mat->subsurface;
			f->refl[k] *= 1.0f - mat->subsurface;
			tint[k] = f->skin[k] * f->base[k];
		}
		f->pick[5] = luminance (tint);
	}

	f->pick[0] = coat_albedo;
	f->pick[1] = sheen_albedo;
	f->pick[2] = luminance (f->spec) * f->under;
	f->pick[3] = luminance (f->refl);
	f->pick[4] = luminance (f->tran);
	sum = f->pick[0] + f->pick[1] + f->pick[2] + f->pick[3] + f->pick[4] + f->pick[5];
	for (k = 0; k < 6; k++)
		f->pick[k] = sum > 1e-9f ? f->pick[k] / sum : (k == 2 ? 1.0f : 0.0f);
}

/* One GGX reflection lobe without Fresnel, times the cosine; the density
 * of sampling it in @pdf and the half vector's cosine to the view. */
static inline gfloat
ggx_lobe (const gfloat *n,
          gfloat        alpha,
          const gfloat *wo,
          const gfloat *wi,
          gfloat       *pdf,
          gfloat       *vh)
{
	gfloat nv = dot3 (n, wo);
	gfloat nl = dot3 (n, wi);
	gfloat a2 = alpha * alpha;
	gfloat h[3];
	gfloat x[3];
	gfloat nh;
	gfloat s2;
	gfloat d;
	gfloat rv;
	gfloat rl;

	*pdf = 0.0f;
	*vh = 1.0f;
	if (nv <= 0.0f || nl <= 0.0f)
		return 0.0f;
	h[0] = wo[0] + wi[0];
	h[1] = wo[1] + wi[1];
	h[2] = wo[2] + wi[2];
	if (normalize3 (h) < 1e-9f)
		return 0.0f;
	*vh = CLAMP (dot3 (wo, h), 0.0f, 1.0f);
	nh = dot3 (n, h);
	/* the squared sine from the cross product: 1 - nh^2 has no digits
	 * left for smooth surfaces */
	cross3 (n, h, x);
	s2 = dot3 (x, x);
	d = nh * nh * a2 + s2;
	d = a2 / (PT_PI * d * d);
	rv = smith_root (a2, nv);
	rl = smith_root (a2, nl);
	*pdf = d / (2.0f * (nv + rv));
	return d * nl / (2.0f * (nv * rl + nl * rv));
}

/* The same for a brushed surface, whose facets lean further one way. */
static gfloat
brushed_lobe (const Surf   *f,
              const gfloat *wo,
              const gfloat *wi,
              gfloat       *pdf,
              gfloat       *vh)
{
	gfloat nv = dot3 (f->n, wo);
	gfloat nl = dot3 (f->n, wi);
	gfloat h[3];
	gfloat q[3];
	gfloat d;
	gfloat rv;
	gfloat rl;

	*pdf = 0.0f;
	*vh = 1.0f;
	if (nv <= 0.0f || nl <= 0.0f)
		return 0.0f;
	h[0] = wo[0] + wi[0];
	h[1] = wo[1] + wi[1];
	h[2] = wo[2] + wi[2];
	if (normalize3 (h) < 1e-9f)
		return 0.0f;
	*vh = CLAMP (dot3 (wo, h), 0.0f, 1.0f);
	q[0] = dot3 (h, f->tx) / f->ax;
	q[1] = dot3 (h, f->ty) / f->ay;
	q[2] = dot3 (h, f->n);
	d = dot3 (q, q);
	d = 1.0f / (PT_PI * f->ax * f->ay * d * d);
	q[0] = dot3 (wo, f->tx) * f->ax;
	q[1] = dot3 (wo, f->ty) * f->ay;
	q[2] = nv;
	rv = sqrtf (dot3 (q, q));
	q[0] = dot3 (wi, f->tx) * f->ax;
	q[1] = dot3 (wi, f->ty) * f->ay;
	q[2] = nl;
	rl = sqrtf (dot3 (q, q));
	*pdf = d / (2.0f * (nv + rv));
	return d * nl / (2.0f * (nv * rl + nl * rv));
}

/*
 * Reflection of light from @wi towards @wo times the cosine, and the
 * density of surface_sample() choosing @wi.
 */
static gfloat
surface_eval (const Surf   *f,
              const gfloat *wo,
              const gfloat *wi,
              gfloat       *out)
{
	gfloat nl = dot3 (f->n, wi);
	gfloat gl = dot3 (f->ng, wi);
	gfloat pdf = 0.0f;
	gfloat p;
	gfloat vh;
	gfloat g;
	gint   k;

	out[0] = out[1] = out[2] = 0.0f;
	if (gl < 0.0f)
	{
		/* through the surface */
		if (nl >= 0.0f)
			return 0.0f;
		for (k = 0; k < 3; k++)
			out[k] = f->tran[k] * -nl * PT_INV_PI;
		return f->pick[4] * -nl * PT_INV_PI;
	}
	if (gl == 0.0f)
		return 0.0f;
	if (nl > 0.0f)
	{
		g = f->brushed ? brushed_lobe (f, wo, wi, &p, &vh) : ggx_lobe (f->n, f->alpha, wo, wi, &p, &vh);
		pdf += f->pick[2] * p + (f->pick[1] + f->pick[3]) * nl * PT_INV_PI;
		if (g > 0.0f)
		{
			gfloat fc = pow5 (1.0f - vh);

			for (k = 0; k < 3; k++)
				out[k] += (f->spec0[k] + f->spec1[k] * fc) * g * f->under;
		}
		for (k = 0; k < 3; k++)
			out[k] += f->refl[k] * nl * PT_INV_PI;
		if (f->pick[1] > 0.0f)
		{
			gfloat h[3];

			for (k = 0; k < 3; k++)
				h[k] = wo[k] + wi[k];
			normalize3 (h);
			g = sheen_lobe (f->mat->sheen_roughness, nl, MAX (dot3 (f->n, wo), 1e-3f), dot3 (f->n, h)) * nl;
			for (k = 0; k < 3; k++)
				out[k] += f->sheen[k] * g;
		}
	}
	if (f->coat > 0.0f)
	{
		g = ggx_lobe (f->nc, f->coat_alpha, wo, wi, &p, &vh);
		pdf += f->pick[0] * p;
		g *= f->coat * f->coat_boost * (0.04f + 0.96f * pow5 (1.0f - vh));
		for (k = 0; k < 3; k++)
			out[k] += g;
	}
	return pdf;
}

/* A direction in proportion to the visible reflection of facets around @n
 * that lean @ax along @t and @ay along @b. */
static void
sample_facets (const gfloat *n,
               const gfloat *t,
               const gfloat *b,
               gfloat        ax,
               gfloat        ay,
               const gfloat *wo,
               gfloat        u1,
               gfloat        u2,
               gfloat       *wi)
{
	gfloat v[3];
	gfloat h[3];
	gfloat hw[3];
	gfloat c;
	gint   k;

	v[0] = dot3 (wo, t);
	v[1] = dot3 (wo, b);
	v[2] = MAX (dot3 (wo, n), 1e-4f);
	sample_vndf (v, ax, ay, u1, u2, h);
	for (k = 0; k < 3; k++)
		hw[k] = t[k] * h[0] + b[k] * h[1] + n[k] * h[2];
	c = 2.0f * dot3 (wo, hw);
	for (k = 0; k < 3; k++)
		wi[k] = c * hw[k] - wo[k];
	normalize3 (wi);
}

/* The same for facets that lean every way alike. */
static void
sample_ggx (const gfloat *n,
            gfloat        alpha,
            const gfloat *wo,
            gfloat        u1,
            gfloat        u2,
            gfloat       *wi)
{
	gfloat t[3];
	gfloat b[3];

	onb (n, t, b);
	sample_facets (n, t, b, alpha, alpha, wo, u1, u2, wi);
}

/* Picks a direction to follow; FALSE when the light is lost. */
static gboolean
surface_sample (const Surf   *f,
                const gfloat *wo,
                gfloat        u1,
                gfloat        u2,
                gfloat        u3,
                gfloat       *wi,
                gfloat       *out_f,
                gfloat       *out_pdf)
{
	const gfloat *n = f->n;
	gfloat        side = 1.0f;

	if (u3 < f->pick[0])
	{
		n = f->nc;
		sample_ggx (n, f->coat_alpha, wo, u1, u2, wi);
	}
	else if ((u3 -= f->pick[0]) < f->pick[2])
	{
		if (f->brushed)
			sample_facets (f->n, f->tx, f->ty, f->ax, f->ay, wo, u1, u2, wi);
		else
			sample_ggx (f->n, f->alpha, wo, u1, u2, wi);
	}
	else if ((u3 -= f->pick[2]) < f->pick[4])
	{
		gfloat back[3];

		side = -1.0f;
		back[0] = -f->n[0];
		back[1] = -f->n[1];
		back[2] = -f->n[2];
		cosine_dir (back, u1, u2, wi);
	}
	else
		cosine_dir (f->n, u1, u2, wi);
	/* a facet may send light under the surface, where it is lost; it is not
	 * light that goes through, and the density there does not count it */
	*out_pdf = 0.0f;
	if (!(side * dot3 (n, wi) > 0.0f) || !(side * dot3 (f->ng, wi) > 0.0f))
		return FALSE;
	*out_pdf = surface_eval (f, wo, wi, out_f);
	return *out_pdf > 0.0f;
}

/* --- the rough dielectric interface --------------------------------------- */

/* Reflection and refraction of light from @wi towards @wo times the
 * cosine; @eta is the index on the far side over the near one (Walter
 * 2007).  The change of radiance with the index is left out: it cancels
 * for every path that leaves the glass again. */
static gfloat
glass_eval (const gfloat *n,
            gfloat        alpha,
            gfloat        eta,
            const gfloat *wo,
            const gfloat *wi,
            const gfloat *tint,
            gfloat       *out)
{
	gfloat nv = dot3 (n, wo);
	gfloat nl = dot3 (n, wi);
	gfloat a2 = alpha * alpha;
	gfloat h[3];
	gfloat x[3];
	gfloat nh;
	gfloat s2;
	gfloat d;
	gfloat vh;
	gfloat lh;
	gfloat f;
	gfloat ct;
	gfloat g1;
	gfloat g2;
	gfloat pdf;
	gfloat e = nl > 0.0f ? 1.0f : eta;
	gint   k;

	out[0] = out[1] = out[2] = 0.0f;
	if (nv <= 0.0f || nl == 0.0f)
		return 0.0f;
	for (k = 0; k < 3; k++)
		h[k] = wo[k] + wi[k] * e;
	if (normalize3 (h) < 1e-9f)
		return 0.0f;
	nh = dot3 (n, h);
	if (nh < 0.0f)
	{
		nh = -nh;
		for (k = 0; k < 3; k++)
			h[k] = -h[k];
	}
	vh = dot3 (wo, h);
	lh = dot3 (wi, h);
	/* facets seen from behind reflect and refract nothing */
	if (vh <= 0.0f || lh * nl <= 0.0f)
		return 0.0f;
	f = fresnel_dielectric (MIN (vh, 1.0f), eta, &ct);
	cross3 (n, h, x);
	s2 = dot3 (x, x);
	d = nh * nh * a2 + s2;
	d = a2 / (PT_PI * d * d);
	g1 = 2.0f * nv / (nv + smith_root (a2, nv));
	g2 = 2.0f * nv * fabsf (nl) / (nv * smith_root (a2, nl) + fabsf (nl) * smith_root (a2, nv));
	if (nl > 0.0f)
	{
		pdf = f * g1 * d / (4.0f * nv);
		out[0] = out[1] = out[2] = f * d * g2 / (4.0f * nv);
		return pdf;
	}
	{
		gfloat den = lh + vh / eta;
		gfloat jac = fabsf (lh) / MAX (den * den, 1e-12f);
		gfloat c = (1.0f - f) * d * g2 * vh * jac / nv;

		for (k = 0; k < 3; k++)
			out[k] = c * tint[k];
		return (1.0f - f) * g1 * d * vh / nv * jac;
	}
}

gfloat *
_lrg_pt_glass_table (gfloat ior)
{
	gfloat *table = g_new (gfloat, 2 * PT_GLASS_N * PT_GLASS_N);
	gint    side;
	gint    i;
	gint    j;
	gint    a;
	gint    b;

	for (side = 0; side < 2; side++)
	{
		gfloat eta = side == 0 ? ior : 1.0f / ior;

		for (j = 0; j < PT_GLASS_N; j++)
		{
			gfloat rough = (gfloat)j / (gfloat)(PT_GLASS_N - 1);
			gfloat alpha = MAX (rough * rough, ALPHA_CLEAR);
			gfloat a2 = alpha * alpha;

			for (i = 0; i < PT_GLASS_N; i++)
			{
				gfloat  nv = MAX ((gfloat)i / (gfloat)(PT_GLASS_N - 1), 1e-3f);
				gfloat  v[3];
				gdouble sum = 0.0;

				v[0] = sqrtf (1.0f - nv * nv);
				v[1] = 0.0f;
				v[2] = nv;
				for (a = 0; a < 12; a++)
				{
					for (b = 0; b < 12; b++)
					{
						gfloat h[3];
						gfloat vh;
						gfloat ct;
						gfloat f;
						gfloat z[2];
						gint   k;

						sample_vndf (v, alpha, alpha, ((gfloat)a + 0.5f) / 12.0f, ((gfloat)b + 0.5f) / 12.0f, h);
						vh = CLAMP (dot3 (v, h), 0.0f, 1.0f);
						f = fresnel_dielectric (vh, eta, &ct);
						/* heights of the reflected and of the bent ray */
						z[0] = 2.0f * vh * h[2] - nv;
						z[1] = -(h[2] * (vh / eta - ct) - nv / eta);
						for (k = 0; k < 2; k++)
						{
							if (z[k] <= 0.0f)
								continue;
							sum += (gdouble)((k == 0 ? f : 1.0f - f) * z[k] * (nv + smith_root (a2, nv))
							                 / (nv * smith_root (a2, z[k]) + z[k] * smith_root (a2, nv)));
						}
					}
				}
				table[(side * PT_GLASS_N + j) * PT_GLASS_N + i] = (gfloat)MAX (sum / 144.0, 0.05);
			}
		}
	}
	return table;
}

/* What the single-scattering model of rough glass must be multiplied by to
 * keep the light its facets pass on to each other. */
static gfloat
glass_boost (const PtMat *mat,
             gboolean     front,
             gfloat       rough,
             gfloat       cosine)
{
	const gfloat *t = mat->glass_table;
	gfloat        y = CLAMP (rough, 0.0f, 1.0f) * (gfloat)(PT_GLASS_N - 1);
	gfloat        x = CLAMP (cosine, 0.0f, 1.0f) * (gfloat)(PT_GLASS_N - 1);
	gint          j = MIN ((gint)y, PT_GLASS_N - 2);
	gint          i = MIN ((gint)x, PT_GLASS_N - 2);

	if (t == NULL)
		return 1.0f;
	t += ((front ? 0 : PT_GLASS_N) + j) * PT_GLASS_N + i;
	y -= (gfloat)j;
	x -= (gfloat)i;
	return 1.0f / ((t[0] * (1.0f - x) + t[1] * x) * (1.0f - y)
	               + (t[PT_GLASS_N] * (1.0f - x) + t[PT_GLASS_N + 1] * x) * y);
}

/* ==========================================================================
 * Sky
 * ========================================================================== */

/* v = 0 is up; u runs around the horizon */
static inline void
sky_uv (const gfloat *d,
        gfloat       *u,
        gfloat       *v)
{
	*u = atan2f (d[2], d[0]) * (0.5f * PT_INV_PI) + 0.5f;
	*v = acosf (CLAMP (d[1], -1.0f, 1.0f)) * PT_INV_PI;
}

static inline void
sky_direction (gfloat  u,
               gfloat  v,
               gfloat *d)
{
	gfloat phi = (u - 0.5f) * 2.0f * PT_PI;
	gfloat theta = v * PT_PI;
	gfloat s = sinf (theta);

	d[0] = s * cosf (phi);
	d[1] = cosf (theta);
	d[2] = s * sinf (phi);
}

static void
sky_radiance (const PtScene *s,
              const gfloat  *d,
              gfloat        *out)
{
	gfloat u;
	gfloat v;
	gint   x0;
	gint   y0;
	gint   x1;
	gint   y1;
	gint   k;

	if (s->env == NULL)
	{
		out[0] = out[1] = out[2] = 0.0f;
		return;
	}
	sky_uv (d, &u, &v);
	u = u * (gfloat)s->env_w - 0.5f;
	v = v * (gfloat)s->env_h - 0.5f;
	x0 = (gint)floorf (u);
	y0 = (gint)floorf (v);
	u -= (gfloat)x0;
	v -= (gfloat)y0;
	x1 = (x0 + 1) % (gint)s->env_w;
	x0 = (x0 + (gint)s->env_w) % (gint)s->env_w;
	y1 = CLAMP (y0 + 1, 0, (gint)s->env_h - 1);
	y0 = CLAMP (y0, 0, (gint)s->env_h - 1);
	for (k = 0; k < 3; k++)
	{
		gfloat a = s->env[((gsize)y0 * s->env_w + (gsize)x0) * 3u + (gsize)k];
		gfloat b = s->env[((gsize)y0 * s->env_w + (gsize)x1) * 3u + (gsize)k];
		gfloat c = s->env[((gsize)y1 * s->env_w + (gsize)x0) * 3u + (gsize)k];
		gfloat e = s->env[((gsize)y1 * s->env_w + (gsize)x1) * 3u + (gsize)k];

		out[k] = (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + e * u) * v;
	}
}

/* The density per solid angle of sky_sample() choosing @d. */
static gfloat
sky_pdf (const PtScene *s,
         const gfloat  *d)
{
	gfloat u;
	gfloat v;
	gfloat st = sqrtf (MAX (1.0f - d[1] * d[1], 0.0f));
	guint  x;
	guint  y;

	if (s->env == NULL || st < 1e-6f)
		return 0.0f;
	sky_uv (d, &u, &v);
	x = MIN ((guint)(MAX (u, 0.0f) * (gfloat)s->env_w), s->env_w - 1u);
	y = MIN ((guint)(MAX (v, 0.0f) * (gfloat)s->env_h), s->env_h - 1u);
	return s->env_pdf[(gsize)y * s->env_w + x] / (2.0f * PT_PI * PT_PI * st);
}

/* The last entry of a rising table (n + 1 values from 0 to 1) not above
 * @u, and where in its step @u lies. */
static guint
cdf_find (const gfloat *cdf,
          guint         n,
          gfloat        u,
          gfloat       *frac)
{
	guint  lo = 0;
	guint  hi = n;
	gfloat w;

	while (lo + 1u < hi)
	{
		guint mid = (lo + hi) / 2u;

		if (cdf[mid] <= u)
			lo = mid;
		else
			hi = mid;
	}
	w = cdf[lo + 1u] - cdf[lo];
	*frac = w > 0.0f ? CLAMP ((u - cdf[lo]) / w, 0.0f, 0.99999f) : 0.5f;
	return lo;
}

static gfloat
sky_sample (const PtScene *s,
            gfloat         u1,
            gfloat         u2,
            gfloat        *d)
{
	gfloat fx;
	gfloat fy;
	guint  y = cdf_find (s->env_marginal, s->env_h, u2, &fy);
	guint  x = cdf_find (s->env_rows + (gsize)y * (s->env_w + 1u), s->env_w, u1, &fx);
	gfloat st;

	sky_direction (((gfloat)x + fx) / (gfloat)s->env_w, ((gfloat)y + fy) / (gfloat)s->env_h, d);
	st = sqrtf (MAX (1.0f - d[1] * d[1], 0.0f));
	if (st < 1e-6f)
		return 0.0f;
	return s->env_pdf[(gsize)y * s->env_w + x] / (2.0f * PT_PI * PT_PI * st);
}

/* ==========================================================================
 * Lights
 * ========================================================================== */

/* The strength of light @l at @p: what a white surface facing it shows. */
static void
light_strength (const PtScene *s,
                const PtLight *l,
                const gfloat  *p,
                gfloat        *out)
{
	gfloat d[3];
	gfloat dist;
	gfloat f;
	gint   k;

	if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
	{
		memcpy (out, l->rad, 3 * sizeof (gfloat));
		return;
	}
	for (k = 0; k < 3; k++)
		d[k] = p[k] - l->pos[k];
	dist = sqrtf (dot3 (d, d));
	f = 1.0f;
	if (l->kind == LRG_LIGHT3D_SPOT && dist > 1e-5f)
		f = lrg_light_set_spot_factor (l->inner_deg, l->outer_deg, dot3 (d, l->dir) / dist);
	if (s->v.inverse_square)
	{
		gfloat r = MAX (dist, MAX (l->radius, 1e-4f));

		f = to_linear (f) / (r * r);
	}
	else
	{
		gfloat fall = MAX (1.0f - dist / l->range, 0.0f);

		f = to_linear (f * fall * fall);
	}
	for (k = 0; k < 3; k++)
		out[k] = l->rad[k] * f;
}

/* The cone in which light @l is seen from @p: its axis, 1 - cos and the
 * squared sine of its half angle, and the distance.  At a lamp's surface
 * that is half of all directions, and it stays so inside: something that
 * reaches into a lamp is lit like something that touches it.  FALSE at a
 * lamp without a size. */
static gboolean
light_cone (const PtLight *l,
            const gfloat  *p,
            gfloat        *axis,
            gfloat        *one_minus_cos,
            gfloat        *sin2,
            gfloat        *dist)
{
	gint k;

	if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
	{
		for (k = 0; k < 3; k++)
			axis[k] = -l->dir[k];
		*sin2 = l->sun_sin2;
		*one_minus_cos = l->sun_sin2 / (1.0f + l->sun_cos);
		*dist = PT_FAR;
		return TRUE;
	}
	for (k = 0; k < 3; k++)
		axis[k] = l->pos[k] - p[k];
	*dist = normalize3 (axis);
	if (*dist <= l->radius && l->radius > 0.0f)
	{
		if (*dist < 1e-6f)
		{
			axis[0] = axis[2] = 0.0f;
			axis[1] = 1.0f;
		}
		*sin2 = *one_minus_cos = 1.0f;
		return TRUE;
	}
	if (*dist < 1e-6f)
		return FALSE;
	*sin2 = l->radius * l->radius / (*dist * *dist);
	*one_minus_cos = *sin2 / (1.0f + sqrtf (1.0f - *sin2));
	return TRUE;
}

/* The chance of each light being picked at @p is in proportion to its
 * strength there; returns the sum. */
static gfloat
light_weights (const PtScene *s,
               const gfloat  *p,
               guint32        layer_bit)
{
	gfloat sum = 0.0f;
	guint  i;

	for (i = 0; i < s->n_lights; i++)
	{
		gfloat c[3];

		if ((s->lights[i].layers & layer_bit) == 0)
			continue;
		light_strength (s, &s->lights[i], p, c);
		sum += luminance (c);
	}
	return sum;
}

static inline gfloat
power_weight (gfloat a,
              gfloat b)
{
	/* scaled so that squares of large densities stay finite */
	gfloat m = MAX (a, b);

	if (!(m > 0.0f))
		return 0.0f;
	a /= m;
	b /= m;
	return a * a / (a * a + b * b);
}

/* A glowing triangle in world space: corners and unit normal; returns its
 * area. */
static gfloat
emitter_triangle (const PtScene   *s,
                  const PtEmitter *e,
                  gfloat           time,
                  gfloat           p[3][3],
                  gfloat          *n)
{
	const PtInst  *in = &s->insts[e->inst];
	const guint32 *ix = in->mesh->idx + (gsize)e->tri * 3u;
	gfloat         ma[16];
	gfloat         mb[16];
	const gfloat  *m;
	const gfloat  *inv;
	gfloat         e1[3];
	gfloat         e2[3];
	gfloat         no[3];
	gfloat         own[3][3];
	gfloat         area;
	gint           j;
	gint           k;

	inst_transform (in, time, ma, mb, &m, &inv);
	for (j = 0; j < 3; j++)
	{
		mesh_corner (in->mesh, ix[j], time, own[j]);
		xform_point (m, own[j], p[j]);
	}
	for (k = 0; k < 3; k++)
	{
		e1[k] = p[1][k] - p[0][k];
		e2[k] = p[2][k] - p[0][k];
	}
	cross3 (e1, e2, n);
	area = 0.5f * normalize3 (n);
	/* a mirroring transform keeps the outside outside */
	for (k = 0; k < 3; k++)
	{
		e1[k] = own[1][k] - own[0][k];
		e2[k] = own[2][k] - own[0][k];
	}
	cross3 (e1, e2, no);
	xform_normal (inv, no, no);
	if (dot3 (no, n) < 0.0f)
	{
		for (k = 0; k < 3; k++)
			n[k] = -n[k];
	}
	return area;
}

/* The state of a path. */
typedef struct
{
	const PtScene *s;
	Sampler        smp;
	PtRay          ray;
	gfloat         thr[3];
	gfloat         sum[3];
	guint          depth;         /* scattering events so far */
	guint          bounces;       /* those at rough surfaces */

	gboolean       unlikely;      /* took the rarer way at clear glass or water */

	/* since the last rough surface */
	gboolean       rough;         /* there was one */
	gfloat         pdf;           /* density of the direction taken there */
	gfloat         at[3];         /* where */
	guint32        layer_bit;
	gboolean       crossed;       /* went through clear glass or water */
	gboolean       mirrored;      /* was reflected by it */
	gboolean       unaimed;       /* went through some that shadow rays end at */
	gboolean       hazed;         /* scattered in smoke, which asked the lamps itself */

	/* the air in front of the camera, and past mirrors and glass */
	gfloat         air_o[3];      /* where this stretch of it begins */
	gfloat         air_way;       /* of the stretches before */
	gfloat         air_left;      /* what the fog has left so far */

	/* the bodies the ray is inside of, innermost last */
	guint          n_media;
	struct
	{
		guint  id;
		gfloat ior;
		gfloat sigma[3];
	}              media[MEDIA_MAX];
} Path;

/* The number of the water the path is in, or G_MAXUINT. */
static inline guint
path_water (const Path *p)
{
	guint id = p->n_media > 0 ? p->media[p->n_media - 1u].id : 0u;

	return id >= MEDIUM_WATER ? id - MEDIUM_WATER : G_MAXUINT;
}

static inline gboolean
path_is_in (const Path *p,
            guint       id)
{
	guint i;

	for (i = 0; i < p->n_media; i++)
		if (p->media[i].id == id)
			return TRUE;
	return FALSE;
}

/* The light the body around the path gives back, or NULL. */
static inline const gfloat *
path_glow (const Path *p)
{
	const PtScene *s = p->s;
	guint          id = p->media[p->n_media - 1u].id;

	if (id >= MEDIUM_WATER)
		return s->water_glow[id - MEDIUM_WATER];
	if (s->insts[id].flags & PT_INST_WATER)
		return s->mats[s->inst_mats[s->insts[id].mats]].glow;
	return NULL;
}

/* Adds light to the picture, limiting outliers. */
static inline void
path_add (Path         *p,
          const gfloat *c,
          gfloat        weight)
{
	gfloat limit = p->bounces <= 1u && !p->mirrored ? p->s->v.clamp_direct : p->s->v.clamp_indirect;
	gfloat v[3];
	gfloat top;
	gint   k;

	for (k = 0; k < 3; k++)
		v[k] = p->thr[k] * c[k] * weight;
	top = MAX (v[0], MAX (v[1], v[2]));
	if (!(top > 0.0f) || !isfinite (top))
		return;
	if (p->depth > 0 && limit > 0.0f && top > limit)
	{
		for (k = 0; k < 3; k++)
			v[k] *= limit / top;
	}
	for (k = 0; k < 3; k++)
		p->sum[k] += v[k];
}

/* The share of light the path carries when it runs into a source that the
 * last rough surface also aimed at with density @aimed. */
static inline gfloat
path_share (const Path *p,
            gfloat      aimed)
{
	if (!p->rough)
		return 1.0f;
	if (p->mirrored)
		return 1.0f;
	if (p->crossed)
		return p->s->v.caustics || p->unaimed ? 1.0f : 0.0f;
	return power_weight (p->pdf, aimed);
}

/* Light of the sky along the ray. */
static void
path_meet_sky (Path *p)
{
	gfloat c[3];

	sky_radiance (p->s, p->ray.d, c);
	path_add (p, c, path_share (p, p->rough ? sky_pdf (p->s, p->ray.d) : 0.0f));
}

/* Light of a glowing surface the ray hit. */
static void
path_meet_emitter (Path        *p,
                   const PtHit *hit,
                   const Surf  *f)
{
	const PtScene *s = p->s;
	const PtInst  *in = &s->insts[hit->inst];
	gfloat         pdf = 0.0f;
	gint32         id;

	if (!(luminance (f->emission) > 0.0f))
		return;
	if (!f->mat->two_sided && f->front == f->mat->cull_front)
		return;
	id = (in->flags & PT_INST_EMISSIVE) && s->emit_of != NULL ? s->emit_of[in->emit_first + hit->tri] : -1;
	if (id >= 0 && p->rough && !p->crossed && !p->mirrored)
	{
		gfloat tri[3][3];
		gfloat n[3];
		gfloat area = emitter_triangle (s, &s->emitters[id], p->ray.time, tri, n);
		gfloat c = fabsf (dot3 (n, p->ray.d));
		gfloat d[3];
		gint   k;

		for (k = 0; k < 3; k++)
			d[k] = f->p[k] - p->at[k];
		if (area > 0.0f && c > 1e-6f)
			pdf = s->emit_pick[id] * dot3 (d, d) / (area * c);
	}
	path_add (p, f->emission, path_share (p, pdf));
}

/* What the surface does with light, for both kinds of surface. */
typedef struct
{
	const Surf *f;
	gboolean    glass;
	gfloat      eta;            /* glass only, like the rest */
	gfloat      boost;
	gfloat      tint[3];
} Scatter;

static inline gfloat
scatter_eval (const Scatter *c,
              const gfloat  *wo,
              const gfloat  *wi,
              gfloat        *out)
{
	if (c->glass)
	{
		/* light must cross the facet when it crosses the smooth surface */
		if ((dot3 (c->f->n, wi) > 0.0f) != (dot3 (c->f->ng, wi) > 0.0f))
		{
			out[0] = out[1] = out[2] = 0.0f;
			return 0.0f;
		}
		{
			gfloat pdf = glass_eval (c->f->n, c->f->alpha, c->eta, wo, wi, c->tint, out);

			out[0] *= c->boost;
			out[1] *= c->boost;
			out[2] *= c->boost;
			return pdf;
		}
	}
	return surface_eval (c->f, wo, wi, out);
}

/* Where a ray leaving the surface along @d starts. */
static inline void
leave (const Surf   *f,
       const gfloat *d,
       gfloat       *o)
{
	gboolean      out = dot3 (f->ng, d) > 0.0f;
	const gfloat *p = out ? f->lift : f->p;
	gfloat        e = out ? f->eps : -f->eps;
	gint          k;

	for (k = 0; k < 3; k++)
		o[k] = p[k] + f->ng[k] * e;
}

/*
 * Aims at the light of one kind of source: direction @wi with density
 * @pdf, radiance @c.  @single: other ways to find the light do not exist.
 */
static void
path_try_light (Path          *p,
                const Scatter *sc,
                const gfloat  *wo,
                const gfloat  *wi,
                gfloat         t_max,
                gfloat         pdf,
                const gfloat  *c,
                gboolean       single)
{
	PtRay    ray;
	gfloat   f[3];
	gfloat   open[3];
	gfloat   clear[3];
	gfloat   follow;
	gfloat   w;
	gint     k;

	if (!(pdf > 0.0f))
		return;
	follow = scatter_eval (sc, wo, wi, f);
	if (!(f[0] + f[1] + f[2] > 0.0f))
		return;
	leave (sc->f, wi, ray.o);
	memcpy (ray.d, wi, sizeof ray.d);
	ray.time = p->ray.time;
	ray.vis = LRG_PATH_TRACER_VISIBLE_SHADOW;
	ray.salt = 0;
	ray.layers = NULL;
	if (!shadow (p->s, &ray, t_max, path_water (p), open, clear))
		return;
	/* following the reflection finds the open part as well */
	w = single ? 1.0f : power_weight (pdf, follow);
	for (k = 0; k < 3; k++)
		f[k] *= c[k] * (open[k] * w + clear[k]);
	path_add (p, f, 1.0f / pdf);
}

static void
path_direct (Path          *p,
             const Scatter *sc,
             const gfloat  *wo)
{
	const PtScene *s = p->s;
	const Surf    *f = sc->f;
	gfloat         u1;
	gfloat         u2;
	gfloat         u3;
	gint           k;

	/* one light, picked by how strong it is here */
	if (s->n_lights > 0)
	{
		gfloat total = light_weights (s, f->p, f->layer_bit);
		gfloat strength[3] = { 0.0f, 0.0f, 0.0f };
		gfloat pick = 0.0f;
		guint  found = G_MAXUINT;
		guint  i;

		u3 = sample1 (&p->smp) * total;
		sample2 (&p->smp, &u1, &u2);
		for (i = 0; i < s->n_lights && total > 0.0f; i++)
		{
			gfloat c[3];
			gfloat w;

			if ((s->lights[i].layers & f->layer_bit) == 0)
				continue;
			light_strength (s, &s->lights[i], f->p, c);
			w = luminance (c);
			if (w <= 0.0f)
				continue;
			found = i;
			pick = w / total;
			memcpy (strength, c, sizeof strength);
			if (u3 < w)
				break;
			u3 -= w;
		}
		if (found != G_MAXUINT)
		{
			const PtLight *l = &s->lights[found];
			gfloat         axis[3];
			gfloat         omc;
			gfloat         sin2;
			gfloat         dist;
			gfloat         c[3];

			if (light_cone (l, f->p, axis, &omc, &sin2, &dist))
			{
				if (omc > 1e-12f)
				{
					gfloat z = 1.0f - u1 * omc;
					gfloat r = sqrtf (MAX (u1 * omc * (1.0f + z), 0.0f));
					gfloat t[3];
					gfloat b[3];
					gfloat wi[3];
					gfloat far_end;

					onb (axis, t, b);
					for (k = 0; k < 3; k++)
					{
						wi[k] = t[k] * r * cosf (2.0f * PT_PI * u2) + b[k] * r * sinf (2.0f * PT_PI * u2)
						      + axis[k] * z;
						c[k] = strength[k] / sin2;
					}
					normalize3 (wi);
					/* up to the light's centre plane: lights are not solid */
					far_end = l->kind == LRG_LIGHT3D_DIRECTIONAL ? PT_FAR : dist * z;
					path_try_light (p, sc, wo, wi, far_end, pick / (2.0f * PT_PI * omc), c, FALSE);
				}
				else
				{
					for (k = 0; k < 3; k++)
						c[k] = strength[k] * PT_PI;
					path_try_light (p, sc, wo, axis, dist * (1.0f - 1e-5f), pick, c, TRUE);
				}
			}
		}
	}

	/* one glowing triangle */
	if (s->n_emitters > 0)
	{
		gfloat           tri[3][3];
		gfloat           n[3];
		gfloat           wi[3];
		gfloat           frac;
		guint            id;
		const PtEmitter *e;
		const PtInst    *in;
		const PtMat     *mat;
		gfloat           area;
		gfloat           root;
		gfloat           bu;
		gfloat           bv;
		gfloat           d2;
		gfloat           dist;
		gfloat           cosine;
		gfloat           c[4];

		u3 = sample1 (&p->smp);
		sample2 (&p->smp, &u1, &u2);
		id = cdf_find (s->emit_cdf, s->n_emitters, u3, &frac);
		e = &s->emitters[id];
		in = &s->insts[e->inst];
		mat = inst_material (s, in, e->tri);
		area = emitter_triangle (s, e, p->ray.time, tri, n);
		root = sqrtf (u1);
		bu = root * (1.0f - u2);
		bv = root * u2;
		for (k = 0; k < 3; k++)
			wi[k] = tri[0][k] * (1.0f - bu - bv) + tri[1][k] * bu + tri[2][k] * bv - f->p[k];
		d2 = dot3 (wi, wi);
		dist = normalize3 (wi);
		cosine = -dot3 (n, wi);
		if (mat->two_sided)
			cosine = fabsf (cosine);
		else if (mat->cull_front)
			cosine = -cosine;
		if (cosine > 1e-6f && dist > 1e-6f && area > 0.0f)
		{
			memcpy (c, mat->emission, 3 * sizeof (gfloat));
			if (mat->tex[LRG_MATERIAL_SLOT_EMISSION] != NULL)
			{
				gfloat uv[2];
				gfloat t[4];

				mesh_uv (in->mesh, e->tri, bu, bv, uv);
				_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_EMISSION], uv[0], uv[1], TRUE, t);
				for (k = 0; k < 3; k++)
					c[k] *= t[k];
			}
			bu = surface_cover (mat, in->mesh, e->tri, bu, bv);
			for (k = 0; k < 3; k++)
				c[k] *= bu;
			path_try_light (p, sc, wo, wi, dist * (1.0f - 1e-4f) - 2.0f * f->eps,
			                s->emit_pick[id] * d2 / (area * cosine), c,
			                (in->visibility & LRG_PATH_TRACER_VISIBLE_INDIRECT) == 0);
		}
	}

	/* one direction of the sky */
	if (s->env != NULL)
	{
		gfloat wi[3];
		gfloat c[3];
		gfloat pdf;

		sample2 (&p->smp, &u1, &u2);
		pdf = sky_sample (s, u1, u2, wi);
		sky_radiance (s, wi, c);
		path_try_light (p, sc, wo, wi, PT_FAR, pdf, c, FALSE);
	}
}

/* ==========================================================================
 * Paths
 * ========================================================================== */

static void
media_push (Path         *p,
            guint         id,
            gfloat        ior,
            const gfloat *sigma)
{
	if (p->n_media == MEDIA_MAX)
		return;
	p->media[p->n_media].id = id;
	p->media[p->n_media].ior = ior;
	memcpy (p->media[p->n_media].sigma, sigma, 3 * sizeof (gfloat));
	p->n_media++;
}

static void
media_pop (Path  *p,
           guint  id)
{
	guint i;

	for (i = p->n_media; i > 0; i--)
	{
		if (p->media[i - 1u].id == id)
		{
			memmove (&p->media[i - 1u], &p->media[i], (p->n_media - i) * sizeof p->media[0]);
			p->n_media--;
			return;
		}
	}
}

/* The index around the body @id: of the innermost other body. */
static gfloat
media_outside (const Path *p,
               guint       id)
{
	guint i;

	for (i = p->n_media; i > 0; i--)
	{
		if (p->media[i - 1u].id != id)
			return p->media[i - 1u].ior;
	}
	return 1.0f;
}

/* A smooth boundary: reflects or bends the ray.  @n faces it. */
static void
path_cross (Path         *p,
            const gfloat *at,
            const gfloat *ng,
            const gfloat *n,
            gfloat        eps,
            guint         id,
            gboolean      entering,
            gfloat        ior,
            const gfloat *sigma,
            const gfloat *tint)
{
	gfloat outside = media_outside (p, id);
	gfloat eta = entering ? ior / outside : outside / ior;
	gfloat c = CLAMP (-dot3 (p->ray.d, n), 0.0f, 1.0f);
	gfloat ct;
	gfloat f = fresnel_dielectric (c, eta, &ct);
	gint   k;

	p->depth++;
	if (sample1 (&p->smp) < f)
	{
		p->unlikely |= f < 0.5f;
		for (k = 0; k < 3; k++)
			p->ray.d[k] += 2.0f * c * n[k];
		/* a bent normal may point the reflection into the surface */
		c = dot3 (p->ray.d, ng);
		if (c < 1e-3f)
		{
			for (k = 0; k < 3; k++)
				p->ray.d[k] += (1e-3f - 2.0f * MIN (c, 0.0f)) * ng[k];
		}
		normalize3 (p->ray.d);
		for (k = 0; k < 3; k++)
			p->ray.o[k] = at[k] + ng[k] * eps;
		p->mirrored = TRUE;
		return;
	}
	p->unlikely |= f > 0.5f;
	for (k = 0; k < 3; k++)
	{
		p->ray.d[k] = p->ray.d[k] / eta + n[k] * (c / eta - ct);
		p->thr[k] *= tint[k];
	}
	c = dot3 (p->ray.d, ng);
	if (c > -1e-3f)
	{
		for (k = 0; k < 3; k++)
			p->ray.d[k] -= (1e-3f + c) * ng[k];
	}
	normalize3 (p->ray.d);
	for (k = 0; k < 3; k++)
		p->ray.o[k] = at[k] - ng[k] * eps;
	p->crossed = TRUE;
	if (entering)
		media_push (p, id, ior, sigma);
	else
		media_pop (p, id);
}

/* A thin clear sheet: reflects or lets pass, with all inner reflections. */
static void
path_cross_thin (Path         *p,
                 const Surf   *f,
                 const gfloat *tint)
{
	gfloat c = CLAMP (-dot3 (p->ray.d, f->n), 0.0f, 1.0f);
	gfloat ct;
	gfloat r = fresnel_dielectric (c, f->mat->ior, &ct);
	gint   k;

	p->depth++;
	r = 2.0f * r / (1.0f + r);
	if (sample1 (&p->smp) < r)
	{
		p->unlikely |= r < 0.5f;
		for (k = 0; k < 3; k++)
			p->ray.d[k] += 2.0f * c * f->n[k];
		c = dot3 (p->ray.d, f->ng);
		if (c < 1e-3f)
		{
			for (k = 0; k < 3; k++)
				p->ray.d[k] += (1e-3f - 2.0f * MIN (c, 0.0f)) * f->ng[k];
		}
		normalize3 (p->ray.d);
		for (k = 0; k < 3; k++)
			p->ray.o[k] = f->p[k] + f->ng[k] * f->eps;
		p->mirrored = TRUE;
		return;
	}
	p->unlikely |= r > 0.5f;
	for (k = 0; k < 3; k++)
	{
		p->thr[k] *= tint[k];
		p->ray.o[k] = f->p[k] - f->ng[k] * f->eps;
	}
	p->crossed = TRUE;
}

/* Frosted glass: samples a facet of the rough boundary. */
static gboolean
path_cross_rough (Path          *p,
                  const Scatter *sc,
                  const gfloat  *wo,
                  guint          id)
{
	const Surf *f = sc->f;
	gfloat      t[3];
	gfloat      b[3];
	gfloat      v[3];
	gfloat      h[3];
	gfloat      hw[3];
	gfloat      wi[3];
	gfloat      val[3];
	gfloat      u1;
	gfloat      u2;
	gfloat      vh;
	gfloat      fr;
	gfloat      ct;
	gfloat      pdf;
	gboolean    back;
	gint        k;

	sample2 (&p->smp, &u1, &u2);
	onb (f->n, t, b);
	v[0] = dot3 (wo, t);
	v[1] = dot3 (wo, b);
	v[2] = MAX (dot3 (wo, f->n), 1e-4f);
	sample_vndf (v, f->alpha, f->alpha, u1, u2, h);
	for (k = 0; k < 3; k++)
		hw[k] = t[k] * h[0] + b[k] * h[1] + f->n[k] * h[2];
	vh = CLAMP (dot3 (wo, hw), 0.0f, 1.0f);
	fr = fresnel_dielectric (vh, sc->eta, &ct);
	back = sample1 (&p->smp) < fr;
	for (k = 0; k < 3; k++)
		wi[k] = back ? 2.0f * vh * hw[k] - wo[k] : -wo[k] / sc->eta + hw[k] * (vh / sc->eta - ct);
	normalize3 (wi);
	/* a steep facet sends light to the wrong side: into its neighbours */
	if ((dot3 (f->n, wi) > 0.0f) != back)
		return FALSE;
	pdf = scatter_eval (sc, wo, wi, val);
	if (!(pdf > 0.0f))
		return FALSE;
	for (k = 0; k < 3; k++)
		p->thr[k] *= val[k] / pdf;
	leave (f, wi, p->ray.o);
	memcpy (p->ray.d, wi, sizeof p->ray.d);
	if (dot3 (f->ng, wi) < 0.0f)
	{
		if (f->front)
			media_push (p, id, f->mat->ior, f->mat->sigma);
		else
			media_pop (p, id);
	}
	p->pdf = pdf;
	return TRUE;
}

/* After scattering at a rough surface. */
static void
path_mark_rough (Path       *p,
                 const Surf *f)
{
	p->rough = TRUE;
	p->hazed = FALSE;
	p->crossed = FALSE;
	p->mirrored = FALSE;
	p->unaimed = FALSE;
	p->layer_bit = f->layer_bit;
	memcpy (p->at, f->p, sizeof p->at);
}

/* The nearest surface of one instance, whichever way it faces. */
static gboolean
intersect_one (const PtScene *s,
               guint          id,
               const PtRay   *ray,
               gfloat         t_max,
               PtHit         *hit)
{
	const PtInst *in = &s->insts[id];
	const gfloat *m;
	const gfloat *inv;
	gfloat        ma[16];
	gfloat        mb[16];
	gfloat        o[3];
	gfloat        d[3];
	LrgBakeHit    h;

	inst_transform (in, ray->time, ma, mb, &m, &inv);
	xform_point (inv, ray->o, o);
	xform_vector (inv, ray->d, d);
	if (!mesh_trace (in->mesh, ray->time, o, d, t_max, FALSE, NULL, NULL, &h))
		return FALSE;
	hit->t = h.t;
	hit->inst = id;
	hit->tri = h.triangle;
	hit->u = h.u;
	hit->v = h.v;
	hit->backface = h.backface;
	return TRUE;
}

/*
 * Light that went into a body wanders about in it until it comes out, a
 * little away from where it entered: skin, wax, marble, milk.  @f is where
 * it goes in, and becomes a matt point where it comes out.  The free way of
 * each colour follows from how far it gets, and what every scattering keeps
 * from the colour the whole body is to have (Chiang et al. 2016).  A sheet
 * has no inside: light comes out where it went in.  FALSE: it got lost.
 */
static gboolean
path_through_body (Path  *p,
                   guint  id,
                   Surf  *f)
{
	const PtScene *s = p->s;
	gfloat         keep[3];
	gfloat         sigma[3];
	gfloat         w[3] = { 1.0f, 1.0f, 1.0f };
	gfloat         back[3];
	PtRay          ray = p->ray;
	PtHit          hit;
	gfloat         u1;
	gfloat         u2;
	guint          step;
	gint           k;

	for (k = 0; k < 3; k++)
	{
		gfloat c = CLAMP (f->base[k], 0.0f, 0.999f);

		keep[k] = 1.0f - expf (-5.09406f * c + 2.61188f * c * c - 4.31805f * c * c * c);
		sigma[k] = 1.0f / (MAX (f->mat->reach[k], 1e-5f) * (1.9f - c + 3.5f * (c - 0.8f) * (c - 0.8f)));
		back[k] = -f->ng[k];
		ray.o[k] = f->p[k] - f->ng[k] * f->eps;
	}
	sample2 (&p->smp, &u1, &u2);
	cosine_dir (back, u1, u2, ray.d);
	if (!intersect_one (s, id, &ray, PT_FAR, &hit))
	{
		for (k = 0; k < 3; k++)
			w[k] = f->base[k];
	}
	else
	{
		for (step = 0;; step++)
		{
			gfloat sum = w[0] + w[1] + w[2];
			gfloat u = sample1 (&p->smp) * sum;
			gfloat pdf = 0.0f;
			gfloat t;
			gfloat z;
			gfloat r;
			gint   c = u < w[0] ? 0 : u < w[0] + w[1] ? 1 : 2;

			if (!(sum > 0.0f) || step >= 1024u)
				return FALSE;
			t = -logf (MAX (1.0f - sample1 (&p->smp), 1e-12f)) / sigma[c];
			if (intersect_one (s, id, &ray, t, &hit))
			{
				for (k = 0; k < 3; k++)
					pdf += w[k] / sum * expf (-sigma[k] * hit.t);
				for (k = 0; k < 3 && pdf > 0.0f; k++)
					w[k] *= expf (-sigma[k] * hit.t) / pdf;
				if (!(pdf > 0.0f))
					return FALSE;
				surface_at (s, &ray, &hit, f);
				break;
			}
			for (k = 0; k < 3; k++)
				pdf += w[k] / sum * sigma[k] * expf (-sigma[k] * t);
			if (!(pdf > 0.0f))
				return FALSE;
			for (k = 0; k < 3; k++)
			{
				w[k] *= keep[k] * sigma[k] * expf (-sigma[k] * t) / pdf;
				ray.o[k] += ray.d[k] * t;
			}
			sum = MAX (w[0], MAX (w[1], w[2]));
			if (step > 16u && sum < 0.5f)
			{
				if (sample1 (&p->smp) >= sum)
					return FALSE;
				for (k = 0; k < 3; k++)
					w[k] /= sum;
			}
			sample2 (&p->smp, &u1, &u2);
			z = 1.0f - 2.0f * u1;
			r = sqrtf (MAX (1.0f - z * z, 0.0f));
			ray.d[0] = r * cosf (2.0f * PT_PI * u2);
			ray.d[1] = z;
			ray.d[2] = r * sinf (2.0f * PT_PI * u2);
		}
		/* surface_at() took the inside for the viewer's side */
		for (k = 0; k < 3; k++)
		{
			f->ng[k] = -f->ng[k];
			f->nc[k] = f->n[k] = -f->nc[k];
		}
		memcpy (f->lift, f->p, sizeof f->lift);
	}
	for (k = 0; k < 3; k++)
	{
		p->thr[k] *= w[k];
		f->refl[k] = 1.0f;
		f->tran[k] = f->skin[k] = f->sheen[k] = f->spec[k] = f->spec0[k] = f->spec1[k] = 0.0f;
	}
	memset (f->pick, 0, sizeof f->pick);
	f->pick[3] = 1.0f;
	f->coat = 0.0f;
	f->brushed = FALSE;
	return TRUE;
}

/* --- air ------------------------------------------------------------------ */

/* Henyey-Greenstein, as LrgVolumetricFog has it. */
static inline gfloat
air_phase (gfloat g,
           gfloat c)
{
	gfloat d = 1.0f + g * g - 2.0f * g * c;

	return (1.0f - g * g) / (4.0f * PT_PI * powf (MAX (d, 1e-6f), 1.5f));
}

/* Sunlight that reaches a point in the air, scattered towards the viewer. */
static void
air_sun (Path         *p,
         const gfloat *at,
         gfloat       *out)
{
	const PtScene *s = p->s;
	gfloat         total = 0.0f;
	gfloat         u;
	guint          i;
	gint           k;

	out[0] = out[1] = out[2] = 0.0f;
	for (i = 0; i < s->n_lights; i++)
		if (s->lights[i].kind == LRG_LIGHT3D_DIRECTIONAL)
			total += luminance (s->lights[i].rad);
	if (!(total > 0.0f))
		return;
	u = sample1 (&p->smp) * total;
	for (i = 0; i < s->n_lights; i++)
	{
		const PtLight *l = &s->lights[i];
		gfloat         w = l->kind == LRG_LIGHT3D_DIRECTIONAL ? luminance (l->rad) : 0.0f;
		PtRay          ray;
		gfloat         open[3];
		gfloat         clear[3];
		gfloat         ph;

		if (!(w > 0.0f))
			continue;
		if (u >= w && total - w > 0.0f)
		{
			u -= w;
			continue;
		}
		memset (&ray, 0, sizeof ray);
		memcpy (ray.o, at, sizeof ray.o);
		for (k = 0; k < 3; k++)
			ray.d[k] = -l->dir[k];
		ray.time = p->ray.time;
		ray.vis = LRG_PATH_TRACER_VISIBLE_SHADOW;
		if (!shadow (s, &ray, PT_FAR, G_MAXUINT, open, clear))
			return;
		ph = air_phase (s->air.s_g, -dot3 (l->dir, p->ray.d)) * total / w;
		for (k = 0; k < 3; k++)
			out[k] = l->rad[k] * ph * (open[k] + clear[k]);
		return;
	}
}

/* What the fog leaves of a surface @way off at the height @y. */
static inline gfloat
fog_left (const PtAir *a,
          gfloat       way,
          gfloat       y)
{
	return 1.0f - a->most * lrg_fog_amount (a->type, a->density, a->start, a->end, a->base, a->falloff, way, y);
}

/*
 * What the air between the last clear surface and the point @len further
 * on the ray adds and takes: light scattered on the way (over everything),
 * then the fog of the lit shader (over surfaces, not over the sky).  @veil
 * and @tint collect the same for the denoiser.  The shaders mix the fog
 * with display colours, which no sum over paths can do, so its share in
 * front of the camera goes to @aux and is applied to the finished pixel.
 */
static void
path_air (Path     *p,
          gfloat    len,
          gboolean  sky,
          gfloat   *tint,
          gfloat   *veil,
          PtAux    *aux)
{
	const PtScene *s = p->s;
	const PtAir   *a = &s->air;
	gint           k;

	if (a->scatter)
	{
		gfloat far_end = sky ? a->s_far : MIN (len, a->s_far);
		gfloat dt = far_end / (gfloat)AIR_STEPS;
		gfloat jitter = sample1 (&p->smp);
		gfloat pick = sample1 (&p->smp);
		gfloat share[AIR_STEPS];
		gfloat left = 1.0f;
		gfloat sum = 0.0f;
		gint   i;

		for (i = 0; i < AIR_STEPS; i++)
		{
			gfloat y = p->air_o[1] + p->ray.d[1] * ((gfloat)i + jitter) * dt;
			gfloat keep = expf (-a->s_density * expf (-a->falloff * MAX (y - a->base, 0.0f)) * dt);

			share[i] = left * (1.0f - keep);
			sum += share[i];
			left *= keep;
		}
		if (sum > 0.0f)
		{
			gfloat at[3];
			gfloat c[3];

			pick *= sum;
			for (i = 0; i < AIR_STEPS - 1 && pick >= share[i]; i++)
				pick -= share[i];
			for (k = 0; k < 3; k++)
				at[k] = p->air_o[k] + p->ray.d[k] * ((gfloat)i + jitter) * dt;
			air_sun (p, at, c);
			for (k = 0; k < 3; k++)
				c[k] = (c[k] + a->s_ambient[k]) * a->s_tint[k] * sum;
			path_add (p, c, 1.0f);
		}
		for (k = 0; k < 3; k++)
		{
			veil[k] += tint[k] * (1.0f - left);
			tint[k] *= left;
			p->thr[k] *= left;
		}
	}
	if (a->fog && !sky)
	{
		gfloat way = p->air_way + len;
		gfloat y = p->ray.o[1] + p->ray.d[1] * len;
		gfloat now = fog_left (a, way, y);
		gfloat keep = p->air_left > 1e-6f ? CLAMP (now / p->air_left, 0.0f, 1.0f) : 0.0f;

		if (p->air_way == 0.0f && p->depth == 0)
		{
			aux->fog = (1.0f - keep) * luminance (tint);
			keep = 1.0f;
		}
		path_add (p, a->color, 1.0f - keep);
		for (k = 0; k < 3; k++)
		{
			veil[k] += tint[k] * a->color[k] * (1.0f - keep);
			tint[k] *= keep;
			p->thr[k] *= keep;
		}
		p->air_left = MIN (p->air_left, now);
	}
	p->air_way += len;
}

static gint
compare_layers (gconstpointer a,
                gconstpointer b)
{
	gfloat ta = ((const PtHit *)a)->t;
	gfloat tb = ((const PtHit *)b)->t;

	return (ta > tb) - (ta < tb);
}

/* The colour of a sprite where the ray crosses it and what it leaves of the
 * light behind it; returns its opacity. */
static gfloat
sprite_look (const PtScene *s,
             const PtHit   *hit,
             gfloat        *base,
             gfloat        *keep)
{
	const PtInst *in = &s->insts[hit->inst];
	const PtMat  *mat = inst_material (s, in, hit->tri);
	gfloat        a = CLAMP (surface_alpha (mat, in->mesh, hit->tri, hit->u, hit->v), 0.0f, 1.0f);
	gfloat        metallic;
	gfloat        roughness;
	gint          k;

	surface_base (in, mat, hit->tri, hit->u, hit->v, base, &metallic, &roughness);
	for (k = 0; k < 3; k++)
		keep[k] = mat->sprite == PT_SPRITE_ALPHA ? 1.0f - a
		        : mat->sprite == PT_SPRITE_MULTIPLY ? base[k] + 1.0f - a : 1.0f;
	return a;
}

/*
 * The sprites before the distance @t, from the first to the last: each adds
 * its light and takes some from what is behind it.  Like every unlit
 * surface they light nothing.  Light straight to the camera has no noise
 * and goes to @aux, past the denoiser and in front of the fog.
 */
static void
path_sprites (Path     *p,
              PtLayers *layers,
              gfloat    t,
              gfloat   *tint,
              gfloat   *veil,
              gfloat   *cover,
              PtAux    *aux)
{
	const PtScene *s = p->s;
	gboolean       first = p->depth == 0 && p->air_way == 0.0f;
	guint          i;
	gint           k;

	if (layers->n > 1)
		qsort (layers->hit, layers->n, sizeof layers->hit[0], compare_layers);
	for (i = 0; i < layers->n && layers->hit[i].t < t; i++)
	{
		const PtHit  *hit = &layers->hit[i];
		const PtMat  *mat = inst_material (s, &s->insts[hit->inst], hit->tri);
		gfloat        base[3];
		gfloat        keep[3];
		gfloat        a = sprite_look (s, hit, base, keep);
		gfloat        big;

		if (mat->sprite != PT_SPRITE_MULTIPLY && !first)
			path_add (p, base, a);
		for (k = 0; k < 3; k++)
		{
			if (mat->sprite != PT_SPRITE_MULTIPLY && first)
				aux->front[k] += p->thr[k] * base[k] * a;
			else if (mat->sprite != PT_SPRITE_MULTIPLY)
				veil[k] += tint[k] * base[k] * a;
			tint[k] *= keep[k];
			p->thr[k] *= keep[k];
		}
		big = MAX (base[0], MAX (base[1], base[2]));
		*cover *= mat->sprite == PT_SPRITE_ADD ? 1.0f - a * big : 1.0f - a;
	}
}

/* The path at the start of a stretch, before anything on it took light. */
typedef struct
{
	gfloat   thr[3];
	gfloat   air_left;
	gfloat   air_way;
	gboolean misty;         /* path_air() acts on it */
} Start;

/*
 * What the path carries at the distance @len from the start of a stretch,
 * where a lamp is, instead of at its end: the medium, the sprites and the air
 * take their part only up to there.  Returns what the fog in front of the
 * camera leaves of a display colour (path_air() keeps that apart), else 1.
 */
static gfloat
path_reaches (const Path     *p,
              const Start    *start,
              const PtLayers *layers,
              gfloat          len,
              gfloat         *thr)
{
	const PtAir *a = &p->s->air;
	gfloat       fog = 1.0f;
	guint        i;
	gint         k;

	memcpy (thr, start->thr, 3 * sizeof (gfloat));
	if (p->n_media > 0)
	{
		const gfloat *sigma = p->media[p->n_media - 1u].sigma;

		for (k = 0; k < 3; k++)
			if (sigma[k] > 0.0f)
				thr[k] *= expf (-sigma[k] * len);
	}
	/* path_sprites() has sorted them */
	for (i = 0; i < layers->n && layers->hit[i].t < len; i++)
	{
		gfloat base[3];
		gfloat keep[3];

		sprite_look (p->s, &layers->hit[i], base, keep);
		for (k = 0; k < 3; k++)
			thr[k] *= keep[k];
	}
	if (start->misty && a->scatter)
	{
		gfloat dt = MIN (len, a->s_far) / (gfloat)AIR_STEPS;
		gfloat sum = 0.0f;
		gfloat left;

		for (i = 0; i < AIR_STEPS; i++)
			sum += expf (-a->falloff * MAX (p->ray.o[1] + p->ray.d[1] * ((gfloat)i + 0.5f) * dt - a->base, 0.0f));
		left = expf (-a->s_density * sum * dt);
		for (k = 0; k < 3; k++)
			thr[k] *= left;
	}
	if (start->misty && a->fog)
	{
		gfloat now = fog_left (a, start->air_way + len, p->ray.o[1] + p->ray.d[1] * len);
		gfloat keep = start->air_left > 1e-6f ? CLAMP (now / start->air_left, 0.0f, 1.0f) : 0.0f;

		if (start->air_way == 0.0f && p->depth == 0)
			fog = keep;
		else
			for (k = 0; k < 3; k++)
				thr[k] *= keep;
	}
	return fog;
}

/* Lights with a size that the ray meets before @t_max, on the stretch that
 * began as @start tells. */
static void
path_meet_lights (Path           *p,
                  gfloat          t_max,
                  const Start    *start,
                  const PtLayers *layers,
                  PtAux          *aux)
{
	const PtScene *s = p->s;
	gfloat         total = -1.0f;
	guint          i;

	if (!p->rough && !p->mirrored && !s->v.visible_lights)
		return;
	/* smoke asked the lamps by shadow rays, but for those behind glass where
	 * such rays end */
	if (p->hazed && !(p->crossed && (s->v.caustics || p->unaimed)))
		return;
	for (i = 0; i < s->n_lights; i++)
	{
		const PtLight *l = &s->lights[i];
		const gfloat  *from = p->rough ? p->at : p->ray.o;
		gfloat         axis[3];
		gfloat         omc;
		gfloat         sin2;
		gfloat         dist;
		gfloat         c[3];
		gfloat         strength[3];
		gfloat         pdf = 0.0f;
		gfloat         way = PT_FAR;
		gint           k;

		if (!(l->radius > 0.0f) || (p->rough && (l->layers & p->layer_bit) == 0))
			continue;
		if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
		{
			gfloat x[3];

			cross3 (p->ray.d, l->dir, x);
			if (t_max < PT_FAR || dot3 (p->ray.d, l->dir) >= 0.0f || dot3 (x, x) > l->sun_sin2)
				continue;
		}
		else
		{
			gfloat oc[3];
			gfloat x[3];
			gfloat b;

			for (k = 0; k < 3; k++)
				oc[k] = l->pos[k] - p->ray.o[k];
			b = dot3 (oc, p->ray.d);
			cross3 (oc, p->ray.d, x);
			if (b <= 0.0f || dot3 (x, x) > l->radius * l->radius || b > t_max)
				continue;
			way = b;
		}
		/* seen after glass or a mirror the light keeps the brightness it
		 * has from where the ray left */
		if (p->crossed || p->mirrored)
			from = p->ray.o;
		if (!light_cone (l, from, axis, &omc, &sin2, &dist))
			continue;
		/* a camera in a lamp looks out of it */
		if (p->depth == 0 && dist <= l->radius)
			continue;
		light_strength (s, l, from, strength);
		for (k = 0; k < 3; k++)
			c[k] = strength[k] / sin2;
		if (p->rough && !p->crossed && !p->mirrored)
		{
			if (total < 0.0f)
				total = light_weights (s, p->at, p->layer_bit);
			if (total > 0.0f)
				pdf = luminance (strength) / total / (2.0f * PT_PI * omc);
		}
		if (way < PT_FAR)
		{
			gfloat thr[3];
			gfloat at_end[3];
			gfloat fog = path_reaches (p, start, layers, way, thr);

			if (fog < 1.0f)
			{
				/* the pixel gets the fog of what is behind the lamp, and
				 * mixes it with display colours */
				for (k = 0; k < 3; k++)
					aux->front[k] += thr[k] * c[k] * powf (fog, 2.2f);
				continue;
			}
			memcpy (at_end, p->thr, sizeof at_end);
			memcpy (p->thr, thr, sizeof p->thr);
			path_add (p, c, path_share (p, pdf));
			memcpy (p->thr, at_end, sizeof p->thr);
		}
		else
			path_add (p, c, path_share (p, pdf));
	}
}

/* Light of one lamp, picked by its strength, that smoke at @at scatters towards
 * the viewer: the share of the phase function with g = 0.6, half of it even. */
static gfloat
smoke_phase (gfloat c)
{
	return 0.5f * air_phase (0.6f, c) + 0.125f / PT_PI;
}

static void
smoke_lamps (Path         *p,
             const gfloat *at,
             gfloat       *out)
{
	const PtScene *s = p->s;
	gfloat         total = 0.0f;
	gfloat         u;
	guint          i;
	guint          pass;
	gint           k;

	out[0] = out[1] = out[2] = 0.0f;
	u = sample1 (&p->smp);
	for (pass = 0; pass < 2; pass++)
	{
		for (i = 0; i < s->n_lights; i++)
		{
			const PtLight *l = &s->lights[i];
			gfloat         strength[3];
			gfloat         open[3];
			gfloat         clear[3];
			gfloat         w;
			gfloat         far = PT_FAR;
			PtRay          ray;

			light_strength (s, l, at, strength);
			w = luminance (strength);
			if (pass == 0)
			{
				total += w;
				continue;
			}
			if (!(w > 0.0f) || (u -= w) > 0.0f)
				continue;
			memset (&ray, 0, sizeof ray);
			memcpy (ray.o, at, sizeof ray.o);
			if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
				for (k = 0; k < 3; k++)
					ray.d[k] = -l->dir[k];
			else
			{
				for (k = 0; k < 3; k++)
					ray.d[k] = l->pos[k] - at[k];
				far = sqrtf (dot3 (ray.d, ray.d));
				for (k = 0; k < 3; k++)
					ray.d[k] /= MAX (far, 1e-6f);
				far = MAX (far - MAX (l->radius, 0.0f) - 1e-3f, 1e-4f);
			}
			ray.time = p->ray.time;
			ray.vis = LRG_PATH_TRACER_VISIBLE_SHADOW;
			if (!shadow (s, &ray, far, G_MAXUINT, open, clear))
				return;
			/* the strength is what a white surface shows: the light over pi */
			for (k = 0; k < 3; k++)
				out[k] = strength[k] * PT_PI * smoke_phase (dot3 (ray.d, p->ray.d)) * (open[k] + clear[k]) * total / w;
			return;
		}
		u *= total;
		if (!(total > 0.0f))
			return;
	}
}

/* Finds out whether the path meets smoke @m before @t, by steps that are as
 * short as the thickest of it asks (Woodcock 1965): TRUE with the distance and
 * how hot it is there. */
static gboolean
smoke_meets (Path          *p,
             const PtSmoke *m,
             gfloat         t,
             gfloat        *out_way,
             gfloat        *out_heat)
{
	gfloat         from;
	gfloat         to;
	guint          i;
	gfloat         heat;
	gint           k;

	if (!_lrg_pt_smoke_range (m, p->ray.o, p->ray.d, t, &from, &to))
		return FALSE;
	for (i = 0; i < 4096u; i++)
	{
		gfloat at[3];

		from -= logf (MAX (1.0f - sample1 (&p->smp), 1e-7f)) / m->most;
		if (from >= to)
			return FALSE;
		for (k = 0; k < 3; k++)
			at[k] = p->ray.o[k] + p->ray.d[k] * from;
		if (sample1 (&p->smp) * m->most >= _lrg_pt_smoke_at (m, at, &heat))
			continue;
		*out_way = from;
		*out_heat = heat;
		return TRUE;
	}
	return FALSE;
}

/* Scatters the path in smoke @m, @way along its ray, where it is @heat hot: it goes
 * on from there in another direction. */
static void
path_smoke (Path          *p,
            const PtSmoke *m,
            gfloat         way,
            gfloat         heat)
{
	gfloat         at[3];
	gfloat         c[3];
	gfloat         u;
	gfloat         v;
	gfloat         cs;
	gfloat         sn;
	gfloat         x[3];
	gfloat         y[3];
	gfloat         w[3];
	gint           k;

	for (k = 0; k < 3; k++)
		at[k] = p->ray.o[k] + p->ray.d[k] * way;

	if (m->flame > 0.0f)
	{
		/* Soot as bright as a black body, as lrg-flame-draw.c has it.  The level has a lamp
		 * for the light of it already, so what falls on other things must not count again. */
		if (p->bounces == 0 && heat > 350.0f)
		{
			const gfloat t = 293.15f + heat, hot = CLAMP ((heat - 350.0f) / 350.0f, 0.0f, 1.0f), much = 3.2e7f * 0.45f * m->flame * hot * hot;

			c[0] = much * expf (-23580.0f / t);
			c[1] = much * 1.68f * expf (-26160.0f / t);
			c[2] = much * 3.89f * expf (-30940.0f / t);
			path_add (p, c, 1.0f);
		}
		heat = 0.0f;
	}
	/* it glows where it is hot, as the live smoke does */
	heat = CLAMP ((heat - 480.0f) / 900.0f, 0.0f, 1.5f);
	if (heat > 0.0f)
	{
		c[0] = 4.0f * heat * heat * heat;
		c[1] = 1.3f * heat * heat * heat;
		c[2] = 0.25f * heat * heat * heat;
		path_add (p, c, 1.0f);
	}
	for (k = 0; k < 3; k++)
		p->thr[k] *= m->tint[k];
	p->depth++;
	p->bounces++;
	smoke_lamps (p, at, c);
	path_add (p, c, 1.0f);

	/* the way it goes on */
	u = sample1 (&p->smp);
	v = sample1 (&p->smp);
	if (u < 0.5f)
		cs = 1.0f - 4.0f * u;
	else
	{
		const gfloat g = 0.6f;
		gfloat       q = (1.0f - g * g) / (1.0f - g + 2.0f * g * (2.0f * u - 1.0f));

		cs = CLAMP ((1.0f + g * g - q * q) / (2.0f * g), -1.0f, 1.0f);
	}
	sn = sqrtf (MAX (1.0f - cs * cs, 0.0f));
	memcpy (w, p->ray.d, sizeof w);
	x[0] = fabsf (w[0]) > 0.7f ? 0.0f : 1.0f;
	x[1] = fabsf (w[0]) > 0.7f ? 1.0f : 0.0f;
	x[2] = 0.0f;
	cross3 (w, x, y);
	normalize3 (y);
	cross3 (y, w, x);
	for (k = 0; k < 3; k++)
	{
		p->ray.o[k] = at[k];
		p->ray.d[k] = cs * w[k] + sn * (cosf (2.0f * PT_PI * v) * x[k] + sinf (2.0f * PT_PI * v) * y[k]);
	}
	normalize3 (p->ray.d);
	/* what is not a lamp it meets for the first time, as after a mirror */
	p->rough = TRUE;
	p->mirrored = TRUE;
	p->crossed = FALSE;
	p->unaimed = FALSE;
	p->hazed = TRUE;
	p->layer_bit = G_MAXUINT32;
	memcpy (p->at, at, sizeof p->at);
}

static void
path_trace (Path  *p,
            PtAux *aux)
{
	const PtScene *s = p->s;
	gfloat         tint_seen[3] = { 1.0f, 1.0f, 1.0f };
	gboolean       seen = FALSE;
	guint          clear_bounces = 0;
	gboolean       last = FALSE;      /* only looks for light any more */
	gfloat         gone = 0.0f;       /* way through the sides of water */
	gfloat         veil[3] = { 0.0f, 0.0f, 0.0f };   /* fog and sprites in front of what is seen */
	gfloat         cover = 1.0f;      /* what sprites leave of the background */
	gboolean       misty = s->air.fog || s->air.scatter;
	PtLayers       layers;
	gint           k;

	p->air_left = 1.0f;
	for (;;)
	{
		PtHit    hit;
		Surf     f;
		Scatter  sc;
		gfloat   wo[3];
		gfloat   t = PT_FAR;
		gfloat   tw = PT_FAR;
		gfloat   nw[3];
		gfloat   q;
		gboolean solid;
		gboolean water = FALSE;
		gboolean edge = FALSE;
		gboolean floor_hit = FALSE;
		gboolean foamy = FALSE;
		const PtSmoke *smoky = NULL;
		gfloat   heat = 0.0f;
		Start    start;
		guint    which = 0;
		guint    i;

		/* numbers too large or broken: nothing to see there */
		if (!isfinite (dot3 (p->ray.d, p->ray.d)) || !isfinite (p->ray.o[0] + p->ray.o[1] + p->ray.o[2]))
			break;
		p->ray.salt = hash32 (p->smp.seed ^ hash32 (p->smp.index * 0x9e3779b9u + p->smp.dim));
		p->ray.vis = p->depth == 0 ? LRG_PATH_TRACER_VISIBLE_CAMERA : LRG_PATH_TRACER_VISIBLE_INDIRECT;
		layers.n = 0;
		p->ray.layers = s->has_sprites && (!p->rough || p->mirrored) ? &layers : NULL;
		if (misty)
			memcpy (p->air_o, p->ray.o, sizeof p->air_o);
		solid = intersect (s, &p->ray, PT_FAR, &hit);
		if (solid)
			t = hit.t;

		/* water: its surface, its floor and its open sides */
		for (i = 0; i < s->n_waters; i++)
		{
			const PtWater *w = s->waters[i];
			gboolean       inside = path_is_in (p, MEDIUM_WATER + i);
			gfloat         n[3];

			if (_lrg_pt_water_hit (w, p->ray.o, p->ray.d, t, inside, &tw, n))
			{
				t = tw;
				memcpy (nw, n, sizeof nw);
				water = TRUE;
				floor_hit = edge = FALSE;
				which = i;
			}
			if (inside && w->floor_depth > 0.0f && p->ray.d[1] < 0.0f)
			{
				gfloat tf = (w->level - w->floor_depth - p->ray.o[1]) / p->ray.d[1];

				if (tf > 0.0f && tf < t)
				{
					t = tf;
					floor_hit = TRUE;
					water = edge = FALSE;
					which = i;
				}
			}
			if (inside && w->bounded)
			{
				for (k = 0; k < 2; k++)
				{
					gfloat d = p->ray.d[k * 2];
					gfloat side;

					if (d == 0.0f)
						continue;
					side = (w->bounds[d > 0.0f ? k + 2 : k] - p->ray.o[k * 2]) / d;
					if (side < t)
					{
						t = MAX (side, 0.0f);
						water = floor_hit = FALSE;
						edge = TRUE;
						which = i;
					}
				}
			}
			else if (w->bounded)
			{
				gfloat enter;
				gfloat out;
				gfloat at[3];

				if (_lrg_pt_water_sides (w, p->ray.o, p->ray.d, &enter, &out) && enter > 0.0f && enter < t)
				{
					for (k = 0; k < 3; k++)
						at[k] = p->ray.o[k] + p->ray.d[k] * enter;
					if (_lrg_pt_water_below (w, at))
					{
						t = enter;
						water = floor_hit = FALSE;
						edge = TRUE;
						which = i;
					}
				}
			}
		}
		if (water || floor_hit || edge)
			solid = FALSE;

		/* smoke on the way: the stretch ends there, and what is before it counts */
		for (i = 0; i < s->n_smokes && !last; i++)
			if ((p->n_media > 0) == s->smokes[i]->within &&
			    smoke_meets (p, s->smokes[i], solid || water || floor_hit || edge || smoky != NULL ? t : PT_FAR, &t, &heat))
			{
				smoky = s->smokes[i];
				solid = water = floor_hit = edge = FALSE;
			}

		memcpy (start.thr, p->thr, sizeof start.thr);
		start.air_left = p->air_left;
		start.air_way = p->air_way;
		start.misty = misty && !p->rough && p->n_media == 0;

		/* what the medium takes and gives on the way */
		if (p->n_media > 0)
		{
			const gfloat *sigma = p->media[p->n_media - 1u].sigma;
			const gfloat *back = path_glow (p);
			gfloat        glow[3];

			for (k = 0; k < 3; k++)
			{
				gfloat tr = sigma[k] > 0.0f ? expf (-sigma[k] * t) : 1.0f;

				glow[k] = back != NULL ? back[k] * (1.0f - tr) : 0.0f;
				if (back != NULL)
					glow[k] *= p->thr[k];
				p->thr[k] *= tr;
			}
			if (back != NULL)
			{
				gfloat one[3];

				/* path_add() multiplies by what is left; undo that */
				memcpy (one, p->thr, sizeof one);
				p->thr[0] = p->thr[1] = p->thr[2] = 1.0f;
				path_add (p, glow, 1.0f);
				memcpy (p->thr, one, sizeof one);
			}
		}

		if (layers.n > 0)
			path_sprites (p, &layers, t, tint_seen, veil, &cover, aux);

		if (start.misty)
			path_air (p, t, !solid && !water && !floor_hit && !edge && smoky == NULL, tint_seen, veil, aux);

		if (s->n_lights > 0)
			path_meet_lights (p, solid || water || floor_hit || edge || smoky != NULL ? t : PT_FAR, &start, &layers, aux);

		if (smoky != NULL)
		{
			path_smoke (p, smoky, t, heat);
			if (!seen)
			{
				for (k = 0; k < 3; k++)
					aux->albedo[k] = MIN (veil[k] + tint_seen[k] * smoky->tint[k], 1.0f);
				aux->typical = !p->unlikely;
				aux->alpha = 1.0f;
				seen = TRUE;
			}
			last = p->bounces > s->v.max_bounces;
			continue;
		}

		if (edge)
		{
			for (k = 0; k < 3; k++)
				p->ray.o[k] += p->ray.d[k] * (t + PT_EPS * MAX (t, 1.0f));
			gone += t;
			if (path_is_in (p, MEDIUM_WATER + which))
				media_pop (p, MEDIUM_WATER + which);
			else
				media_push (p, MEDIUM_WATER + which, s->waters[which]->ior, s->waters[which]->sigma);
			if (++clear_bounces > s->v.max_specular_bounces)
				break;
			continue;
		}
		if (!solid && !water && !floor_hit)
		{
			if (p->depth > 0 || !s->v.transparent_background)
			{
				path_meet_sky (p);
				if (p->depth == 0)
					aux->alpha = 1.0f;
			}
			else
				aux->alpha = 1.0f - cover;
			if (!seen)
			{
				for (k = 0; k < 3; k++)
					aux->albedo[k] = MIN (veil[k] + tint_seen[k], 1.0f);
				aux->typical = !p->unlikely;
			}
			break;
		}
		aux->alpha = 1.0f;
		if (p->depth == 0)
			aux->depth = gone + t;

		/* foam lies on the water like paint; from below it is not seen */
		if (water && s->waters[which]->detail.on && !path_is_in (p, MEDIUM_WATER + which))
			foamy = sample1 (&p->smp) < _lrg_pt_water_foam (s->waters[which], p->ray.o[0] + p->ray.d[0] * t,
			                                                p->ray.o[2] + p->ray.d[2] * t);
		if (water && !foamy)
		{
			static const gfloat white[3] = { 1.0f, 1.0f, 1.0f };
			gfloat   at[3];
			gboolean inside = path_is_in (p, MEDIUM_WATER + which);
			gfloat   big;

			for (k = 0; k < 3; k++)
				at[k] = p->ray.o[k] + p->ray.d[k] * t;
			big = MAX (fabsf (at[0]), MAX (fabsf (at[1]), fabsf (at[2])));
			path_cross (p, at, nw, nw, 4.0f * PT_EPS * MAX (big, 0.1f) + 1e-5f, MEDIUM_WATER + which,
			            !inside, s->waters[which]->ior, s->waters[which]->sigma, white);
			if (++clear_bounces > s->v.max_specular_bounces)
				break;
			continue;
		}

		if (floor_hit || foamy)
		{
			static const PtMat sand = {
				{ 0.5f, 0.5f, 0.5f }, 1.0f, PT_ALPHA_NONE, 0.5f, 0.0f, 1.0f, 1.0f, { 0.0f, 0.0f, 0.0f },
				1.0f, 0.0f, FALSE, { 0.0f, 0.0f, 0.0f }, 0.0f, { 1.0f, 1.0f, 1.0f }, 0.0f, 0.0f,
				{ 0.0f, 0.0f, 0.0f }, 0.5f, FALSE, TRUE, FALSE, NULL, PT_SPRITE_NONE, FALSE, { 0.0f, 0.0f, 0.0f },
				{ 0.0f, 0.0f, 0.0f }, { FALSE, 0.0f, 0.0f, 0.0f, 0.0f, NULL, 0.0f, { 0.0f, 0.0f, 0.0f } }, { NULL },
				0.0f, { 1.0f, 0.0f }, 0.0f, { 0.0f, 0.0f, 0.0f }
			};

			memset (&f, 0, sizeof f);
			f.mat = &sand;
			f.layer_bit = s->waters[which]->layers;
			f.front = TRUE;
			for (k = 0; k < 3; k++)
			{
				f.p[k] = f.lift[k] = p->ray.o[k] + p->ray.d[k] * t;
				f.base[k] = foamy ? s->waters[which]->detail.foam[k] : s->waters[which]->floor_color[k];
			}
			f.ng[1] = f.n[1] = f.nc[1] = 1.0f;
			if (foamy)
			{
				memcpy (f.n, nw, sizeof f.n);
				memcpy (f.nc, nw, sizeof f.nc);
				memcpy (f.ng, nw, sizeof f.ng);
			}
			f.roughness = 1.0f;
			f.eps = 1e-4f + PT_EPS * MAX (fabsf (f.p[0]), fabsf (f.p[2]));
		}
		else
			surface_at (s, &p->ray, &hit, &f);
		for (k = 0; k < 3; k++)
			wo[k] = -p->ray.d[k];

		if (f.mat->unlit)
		{
			/* its own colour whatever the light; it lights nothing */
			gfloat c[3];

			for (k = 0; k < 3; k++)
				c[k] = f.base[k] + f.emission[k];
			if (!p->rough || p->mirrored)
				path_add (p, c, 1.0f);
			if (!seen)
			{
				for (k = 0; k < 3; k++)
					aux->albedo[k] = CLAMP (veil[k] + tint_seen[k] * c[k], 0.0f, 1.0f);
				memcpy (aux->normal, f.n, sizeof f.n);
				aux->typical = !p->unlikely;
			}
			break;
		}
		if (!floor_hit && !foamy)
			path_meet_emitter (p, &hit, &f);

		/* glass or not: a mixture is one or the other for each path */
		q = f.mat->transmission * (1.0f - f.metallic);
		if (f.mat->water && f.front)
		{
			/* a river: its mesh carries the way to the shore as alpha and
			 * the height of the waves as a texture coordinate */
			gfloat look[4];
			gfloat uv[2];

			mesh_color (s->insts[hit.inst].mesh, hit.tri, hit.u, hit.v, look);
			mesh_uv (s->insts[hit.inst].mesh, hit.tri, hit.u, hit.v, uv);
			if (sample1 (&p->smp) < _lrg_pt_detail_foam (&f.mat->detail, f.p[0], f.p[2], look[3], uv[0]))
			{
				q = 0.0f;
				f.roughness = 1.0f;
				memcpy (f.base, f.mat->detail.foam, sizeof f.base);
			}
		}
		sc.f = &f;
		sc.glass = q > 0.0f && (q >= 1.0f || sample1 (&p->smp) < q);
		if (sc.glass)
		{
			gfloat   outside = media_outside (p, hit.inst);
			gboolean clear;

			f.alpha = f.roughness * f.roughness;
			clear = glass_is_clear (f.mat, f.alpha, outside);
			/* a shadow ray knows the water around the glass, not a river or
			 * another glass */
			if (clear && !f.mat->thin && f.alpha >= ALPHA_CLEAR && !p->unaimed)
				p->unaimed = !glass_is_clear (f.mat, f.alpha, index_around (s, &p->ray, t));
			for (k = 0; k < 3; k++)
				sc.tint[k] = f.mat->thin ? f.base[k] : sqrtf (f.base[k]);
			if (clear)
			{
				gboolean was = p->mirrored;

				if (f.mat->thin)
					path_cross_thin (p, &f, sc.tint);
				else
					path_cross (p, f.p, f.ng, f.n, f.eps, hit.inst, f.front, f.mat->ior, f.mat->sigma, sc.tint);
				if (!seen && p->mirrored == was)
				{
					for (k = 0; k < 3; k++)
						tint_seen[k] *= sc.tint[k];
				}
				if (++clear_bounces > s->v.max_specular_bounces)
					break;
				continue;
			}
			if (last)
				break;
			sc.eta = f.front ? f.mat->ior / outside : outside / f.mat->ior;
			sc.boost = glass_boost (f.mat, f.front, f.roughness, dot3 (f.n, wo));
		}
		else if (last)
			break;
		else
			surface_layers (&f, wo);

		if (!seen)
		{
			/* mirrors are looked through as well: what they show is the
			 * detail to keep */
			for (k = 0; k < 3; k++)
				aux->albedo[k] = MIN (veil[k] + tint_seen[k] * (sc.glass ? sc.tint[k]
				                      : CLAMP (f.spec[k] * f.under + f.refl[k] + f.tran[k] + f.skin[k] * f.base[k],
				                               0.0f, 1.0f)), 1.0f);
			memcpy (aux->normal, f.n, sizeof f.n);
			aux->typical = !p->unlikely;
			seen = TRUE;
		}

		p->depth++;
		p->bounces++;
		path_direct (p, &sc, wo);
		/* the last direction is still followed, for the light that meets
		 * it: path_direct() gave only its own share of that */
		last = p->bounces > s->v.max_bounces;

		if (sc.glass)
		{
			if (!path_cross_rough (p, &sc, wo, hit.inst))
				break;
		}
		else
		{
			gfloat wi[3];
			gfloat val[3];
			gfloat u1;
			gfloat u2;
			gfloat u3 = sample1 (&p->smp);

			if (f.pick[5] > 0.0f && u3 >= 1.0f - f.pick[5])
			{
				for (k = 0; k < 3; k++)
					p->thr[k] *= f.skin[k] / f.pick[5];
				if (!path_through_body (p, hit.inst, &f))
					break;
				memcpy (wo, f.n, sizeof wo);
				path_direct (p, &sc, wo);
				u3 = 0.5f;
			}
			sample2 (&p->smp, &u1, &u2);
			if (!surface_sample (&f, wo, u1, u2, u3, wi, val, &p->pdf))
				break;
			for (k = 0; k < 3; k++)
				p->thr[k] *= val[k] / p->pdf;
			leave (&f, wi, p->ray.o);
			memcpy (p->ray.d, wi, sizeof wi);
		}
		path_mark_rough (p, &f);

		/* paths that carry little end early, the others stand in for them */
		q = MAX (p->thr[0], MAX (p->thr[1], p->thr[2]));
		if (!(q > 0.0f) || !isfinite (q))
			break;
		if (p->bounces > 2u && q < 0.95f)
		{
			q = MAX (q, 0.05f);
			if (sample1 (&p->smp) >= q)
				break;
			for (k = 0; k < 3; k++)
				p->thr[k] /= q;
		}
	}
}

/* ==========================================================================
 * Camera
 * ========================================================================== */

/* A point on the aperture (unit circle or polygon). */
static void
sample_aperture (const PtScene *s,
                 gfloat         u1,
                 gfloat         u2,
                 gfloat        *x,
                 gfloat        *y)
{
	if (s->blades >= 3u)
	{
		gfloat step = 2.0f * PT_PI / (gfloat)s->blades;
		gfloat f = u1 * (gfloat)s->blades;
		guint  i = MIN ((guint)f, s->blades - 1u);
		gfloat a = s->blade_rotation + (gfloat)i * step;
		gfloat r = sqrtf (f - (gfloat)i);
		gfloat bu = r * (1.0f - u2);
		gfloat bv = r * u2;

		*x = bu * cosf (a) + bv * cosf (a + step);
		*y = bu * sinf (a) + bv * sinf (a + step);
	}
	else
	{
		gfloat r = sqrtf (u1);

		*x = r * cosf (2.0f * PT_PI * u2);
		*y = r * sinf (2.0f * PT_PI * u2);
	}
}

/* An offset with a tent-shaped spread of width @radius. */
static inline gfloat
sample_tent (gfloat u,
             gfloat radius)
{
	u *= 2.0f;
	return radius * (u < 1.0f ? sqrtf (u) - 1.0f : 1.0f - sqrtf (2.0f - u));
}

void
_lrg_pt_sample (const PtScene *s,
                guint          px,
                guint          py,
                guint          index,
                gfloat        *out_rgb,
                PtAux         *aux)
{
	Path          p;
	const PtView *va = &s->view[0];
	const PtView *vb = &s->view[1];
	gfloat        pos[3];
	gfloat        fwd[3];
	gfloat        right[3];
	gfloat        up[3];
	gfloat        view_x;
	gfloat        view_y;
	gfloat        aspect = (gfloat)s->v.width / (gfloat)s->v.height;
	gfloat        half;
	gfloat        u1;
	gfloat        u2;
	gfloat        t = 0.0f;
	gfloat        axis;
	guint         i;
	gint          k;

	memset (&p, 0, sizeof p);
	memset (aux, 0, sizeof *aux);
	p.s = s;
	p.smp.index = index;
	p.smp.seed = hash32 (s->v.seed * 0x9e3779b9u ^ hash32 ((py * s->v.width + px) * 0x85ebca6bu + 0x632be5abu));
	p.thr[0] = p.thr[1] = p.thr[2] = 1.0f;

	/* place on the film, place in the lens, moment of the shutter */
	sample2 (&p.smp, &u1, &u2);
	view_x = ((gfloat)px + 0.5f + sample_tent (u1, s->v.filter_radius)) / (gfloat)s->v.width * 2.0f - 1.0f;
	view_y = 1.0f - ((gfloat)py + 0.5f + sample_tent (u2, s->v.filter_radius)) / (gfloat)s->v.height * 2.0f;
	sample2 (&p.smp, &u1, &u2);
	p.ray.time = s->shutter[0] + (s->shutter[1] - s->shutter[0]) * sample1 (&p.smp);
	if (s->view_moves)
		t = p.ray.time;

	for (k = 0; k < 3; k++)
	{
		pos[k] = va->pos[k] + (vb->pos[k] - va->pos[k]) * t;
		fwd[k] = va->target[k] + (vb->target[k] - va->target[k]) * t - pos[k];
		up[k] = va->up[k] + (vb->up[k] - va->up[k]) * t;
	}
	if (!(normalize3 (fwd) > 1e-20f))
	{
		fwd[0] = fwd[1] = 0.0f;
		fwd[2] = -1.0f;
	}
	cross3 (fwd, up, right);
	if (normalize3 (right) < 1e-6f)
		onb (fwd, right, up);
	cross3 (right, fwd, up);

	if (va->ortho)
	{
		half = 0.5f * (va->ortho_height + (vb->ortho_height - va->ortho_height) * t);
		for (k = 0; k < 3; k++)
		{
			p.ray.o[k] = pos[k] + right[k] * view_x * half * aspect + up[k] * view_y * half;
			p.ray.d[k] = fwd[k];
		}
	}
	else
	{
		half = tanf (0.5f * (va->fovy + (vb->fovy - va->fovy) * t) * PT_PI / 180.0f);
		for (k = 0; k < 3; k++)
		{
			p.ray.o[k] = pos[k];
			p.ray.d[k] = fwd[k] + right[k] * view_x * half * aspect + up[k] * view_y * half;
		}
		if (s->lens_radius > 0.0f)
		{
			gfloat lx;
			gfloat ly;

			sample_aperture (s, u1, u2, &lx, &ly);
			lx /= s->squeeze;
			for (k = 0; k < 3; k++)
			{
				gfloat shift = (right[k] * lx + up[k] * ly) * s->lens_radius;

				p.ray.o[k] += shift;
				/* towards the same point of the plane in focus */
				p.ray.d[k] = p.ray.d[k] * s->focus - shift;
			}
		}
		normalize3 (p.ray.d);
	}

	/* a camera under water starts in it */
	for (i = 0; i < s->n_waters; i++)
		if (_lrg_pt_water_below (s->waters[i], p.ray.o))
			media_push (&p, MEDIUM_WATER + i, s->waters[i]->ior, s->waters[i]->sigma);
	if (s->start_in != G_MAXUINT)
	{
		const PtMat *m = &s->mats[s->inst_mats[s->insts[s->start_in].mats]];

		media_push (&p, s->start_in, m->ior, m->sigma);
	}

	axis = dot3 (p.ray.d, fwd);
	path_trace (&p, aux);
	aux->depth *= axis;
	for (k = 0; k < 3; k++)
		out_rgb[k] = isfinite (p.sum[k]) ? p.sum[k] : 0.0f;
}

/* ==========================================================================
 * Preparation
 * ========================================================================== */

gboolean
_lrg_pt_invert (const gfloat *m,
                gfloat       *inv)
{
	gdouble a[3][3];
	gdouble c[3][3];
	gdouble det;
	gdouble big = 0.0;
	gint    i;
	gint    j;

	for (i = 0; i < 3; i++)
	{
		for (j = 0; j < 3; j++)
		{
			a[i][j] = (gdouble)m[j * 4 + i];
			big = MAX (big, fabs (a[i][j]));
		}
	}
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			c[i][j] = a[(j + 1) % 3][(i + 1) % 3] * a[(j + 2) % 3][(i + 2) % 3]
			        - a[(j + 1) % 3][(i + 2) % 3] * a[(j + 2) % 3][(i + 1) % 3];
	det = a[0][0] * c[0][0] + a[0][1] * c[1][0] + a[0][2] * c[2][0];
	if (!isfinite (det) || !(fabs (det) > big * big * big * 1e-12))
		return FALSE;
	memset (inv, 0, 16 * sizeof (gfloat));
	for (i = 0; i < 3; i++)
	{
		gdouble t = 0.0;

		for (j = 0; j < 3; j++)
		{
			inv[j * 4 + i] = (gfloat)(c[i][j] / det);
			t -= c[i][j] / det * (gdouble)m[12 + j];
		}
		inv[12 + i] = (gfloat)t;
	}
	inv[15] = 1.0f;
	return isfinite (inv[12]) && isfinite (inv[13]) && isfinite (inv[14]);
}

void
_lrg_pt_motion_at (const PtMotion *mo,
                   gfloat          time,
                   gfloat         *m,
                   gfloat         *inv)
{
	gint k;

	if (mo->rigid)
	{
		gfloat t[3];
		gfloat q[4];
		gfloat c[3];

		for (k = 0; k < 3; k++)
		{
			t[k] = mo->ta[k] + (mo->tb[k] - mo->ta[k]) * time;
			c[k] = mo->sa[k] + (mo->sb[k] - mo->sa[k]) * time;
		}
		lrg_math3d_quat_slerp (mo->qa, mo->qb, time, q);
		lrg_math3d_compose_quat (t, q, c, m);
	}
	else
	{
		for (k = 0; k < 16; k++)
			m[k] = mo->ma[k] + (mo->mb[k] - mo->ma[k]) * time;
	}
	if (inv != NULL && !_lrg_pt_invert (m, inv))
		memset (inv, 0, 16 * sizeof (gfloat));
}

/* Grows a world box by the mesh box under @m. */
static void
grow_box (gfloat       *box,
          const PtMesh *mesh,
          const gfloat *m)
{
	gint i;
	gint k;

	for (i = 0; i < 8; i++)
	{
		gfloat c[3];

		c[0] = (i & 1) ? mesh->bmax[0] : mesh->bmin[0];
		c[1] = (i & 2) ? mesh->bmax[1] : mesh->bmin[1];
		c[2] = (i & 4) ? mesh->bmax[2] : mesh->bmin[2];
		xform_point (m, c, c);
		for (k = 0; k < 3; k++)
		{
			box[k] = MIN (box[k], c[k]);
			box[3 + k] = MAX (box[3 + k], c[k]);
		}
	}
}

static void
build_top (PtScene *s)
{
	g_autofree gfloat *boxes = g_new (gfloat, (gsize)MAX (s->n_insts, 1u) * 6u);
	guint i;
	gint  k;

	for (i = 0; i < s->n_insts; i++)
	{
		const PtInst *in = &s->insts[i];
		gfloat       *b = boxes + (gsize)i * 6u;
		gfloat        pad = 0.0f;

		b[0] = b[1] = b[2] = G_MAXFLOAT;
		b[3] = b[4] = b[5] = -G_MAXFLOAT;
		if (in->motion == NULL)
			grow_box (b, in->mesh, in->m);
		else
		{
			/* the box at 33 moments, and a little for the arcs between them */
			gfloat m[16];

			for (k = 0; k <= 32; k++)
			{
				_lrg_pt_motion_at (in->motion, (gfloat)k / 32.0f, m, NULL);
				grow_box (b, in->mesh, m);
			}
			for (k = 0; k < 3; k++)
				pad = MAX (pad, 0.01f * (b[3 + k] - b[k]));
		}
		for (k = 0; k < 3; k++)
		{
			gfloat big = MAX (fabsf (b[k]), fabsf (b[3 + k]));

			/* the boxes must not cut off what rounding moves */
			b[k] -= pad + big * 1e-6f;
			b[3 + k] += pad + big * 1e-6f;
			s->extent = MAX (s->extent, big);
		}
	}
	s->top = _lrg_bake_bvh_build_boxes (boxes, s->n_insts, &s->top_order);
}

/* The glowing triangles and the chance of each: area times brightness. */
static void
build_emitters (PtScene *s)
{
	g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (PtEmitter));
	g_autoptr(GArray) power = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gsize             total = 0;
	gdouble           sum = 0.0;
	gdouble           acc = 0.0;
	guint             i;
	guint             t;

	for (i = 0; i < s->n_insts; i++)
	{
		if (!(s->insts[i].flags & PT_INST_EMISSIVE))
			continue;
		/* the rest still glows, it is only not aimed at */
		if (total + s->insts[i].mesh->n_tris > PT_EMIT_MAX)
		{
			s->insts[i].flags &= ~PT_INST_EMISSIVE;
			continue;
		}
		s->insts[i].emit_first = (guint)total;
		total += s->insts[i].mesh->n_tris;
	}
	if (total == 0)
		return;
	s->emit_of = g_new (gint32, total);
	for (i = 0; i < s->n_insts; i++)
	{
		const PtInst *in = &s->insts[i];

		if (!(in->flags & PT_INST_EMISSIVE))
			continue;
		for (t = 0; t < in->mesh->n_tris; t++)
		{
			const PtMat *mat = inst_material (s, in, t);
			PtEmitter    e;
			gfloat       tri[3][3];
			gfloat       n[3];
			gfloat       w = luminance (mat->emission);

			s->emit_of[in->emit_first + t] = -1;
			if (!(w > 0.0f))
				continue;
			e.inst = i;
			e.tri = t;
			if (mat->tex[LRG_MATERIAL_SLOT_EMISSION] != NULL)
			{
				/* the mean of a few places; never zero, a map may glow
				 * between them */
				static const gfloat at[7][2] = {
					{ 0.333f, 0.333f }, { 0.1f, 0.1f }, { 0.8f, 0.1f }, { 0.1f, 0.8f },
					{ 0.45f, 0.1f }, { 0.1f, 0.45f }, { 0.45f, 0.45f }
				};
				gfloat mean = 0.0f;
				gint   k;

				for (k = 0; k < 7; k++)
				{
					gfloat uv[2];
					gfloat c[4];

					mesh_uv (in->mesh, t, at[k][0], at[k][1], uv);
					_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_EMISSION], uv[0], uv[1], TRUE, c);
					mean += luminance (c) / 7.0f;
				}
				w *= MAX (mean, 0.01f);
			}
			w *= emitter_triangle (s, &e, 0.0f, tri, n) * (mat->two_sided ? 2.0f : 1.0f);
			if (!(w > 0.0f) || !isfinite (w))
				continue;
			s->emit_of[in->emit_first + t] = (gint32)list->len;
			g_array_append_val (list, e);
			g_array_append_val (power, w);
			sum += (gdouble)w;
		}
	}
	s->n_emitters = list->len;
	if (list->len == 0)
		return;
	s->emit_pick = g_new (gfloat, list->len);
	s->emit_cdf = g_new (gfloat, (gsize)list->len + 1u);
	s->emit_cdf[0] = 0.0f;
	for (i = 0; i < list->len; i++)
	{
		gdouble w = (gdouble)g_array_index (power, gfloat, i) / sum;

		acc += w;
		s->emit_pick[i] = (gfloat)w;
		s->emit_cdf[i + 1u] = (gfloat)MIN (acc, 1.0);
	}
	s->emit_cdf[list->len] = 1.0f;
	s->emitters = (PtEmitter *)(gpointer)g_array_free (g_steal_pointer (&list), FALSE);
}

/* The sampling densities of the sky and the light deep water gives back. */
static void
build_sky (PtScene *s)
{
	gsize   n = (gsize)s->env_w * s->env_h;
	gdouble total = 0.0;
	gfloat  mean;
	guint   x;
	guint   y;
	gsize   i;

	if (s->env == NULL)
		return;
	for (i = 0; i < n; i++)
		total += (gdouble)luminance (s->env + i * 3u);
	mean = (gfloat)(total / (gdouble)n);
	if (!(mean > 0.0f))
	{
		g_clear_pointer (&s->env, g_free);
		return;
	}
	s->env_pdf = g_new (gfloat, n);
	s->env_rows = g_new (gfloat, (gsize)(s->env_w + 1u) * s->env_h);
	s->env_marginal = g_new (gfloat, (gsize)s->env_h + 1u);
	total = 0.0;
	for (y = 0; y < s->env_h; y++)
	{
		gfloat  st = sinf (((gfloat)y + 0.5f) / (gfloat)s->env_h * PT_PI);
		gfloat *row = s->env_rows + (gsize)y * (s->env_w + 1u);
		gdouble sum = 0.0;

		row[0] = 0.0f;
		for (x = 0; x < s->env_w; x++)
		{
			/* a floor: interpolation spreads light into dark texels */
			gfloat w = (luminance (s->env + ((gsize)y * s->env_w + x) * 3u) + 0.01f * mean) * st;

			s->env_pdf[(gsize)y * s->env_w + x] = w;
			sum += (gdouble)w;
			row[x + 1u] = (gfloat)sum;
		}
		for (x = 0; x < s->env_w; x++)
			row[x + 1u] = (gfloat)((gdouble)row[x + 1u] / sum);
		row[s->env_w] = 1.0f;
		total += sum;
		s->env_marginal[y + 1u] = (gfloat)total;
	}
	s->env_marginal[0] = 0.0f;
	for (y = 0; y < s->env_h; y++)
		s->env_marginal[y + 1u] = (gfloat)((gdouble)s->env_marginal[y + 1u] / total);
	s->env_marginal[s->env_h] = 1.0f;
	for (i = 0; i < n; i++)
		s->env_pdf[i] = (gfloat)((gdouble)s->env_pdf[i] * (gdouble)n / total);
}

/* The light deep water gives back, and the river the camera is under. */
static void
build_water (PtScene *s)
{
	gdouble light[3] = { 0.0, 0.0, 0.0 };
	guint   x;
	guint   y;
	guint   i;
	gint    k;

	s->start_in = G_MAXUINT;
	for (i = 0; i < s->n_insts; i++)
		s->has_streams |= (s->insts[i].flags & PT_INST_WATER) != 0;
	for (i = 0; i < s->n_mats; i++)
		s->has_sprites |= s->mats[i].sprite != PT_SPRITE_NONE;
	if (s->n_waters == 0 && !s->has_streams)
		return;
	s->n_waters = MIN (s->n_waters, WATERS_MAX);
	/* the light on a flat surface, as `rad` */
	for (y = 0; s->env != NULL && y < s->env_h / 2u; y++)
	{
		gdouble theta = ((gdouble)y + 0.5) / (gdouble)s->env_h * G_PI;
		gdouble w = sin (theta) * cos (theta) * (G_PI / s->env_h) * (2.0 * G_PI / s->env_w) / G_PI;

		for (x = 0; x < s->env_w; x++)
			for (k = 0; k < 3; k++)
				light[k] += w * (gdouble)s->env[((gsize)y * s->env_w + x) * 3u + (gsize)k];
	}
	for (i = 0; i < s->n_lights; i++)
	{
		const PtLight *l = &s->lights[i];

		if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
			for (k = 0; k < 3; k++)
				light[k] += (gdouble)(l->rad[k] * MAX (-l->dir[1], 0.0f));
	}
	s->water_glow = g_malloc (MAX (s->n_waters, 1u) * sizeof *s->water_glow);
	for (i = 0; i < s->n_waters; i++)
		for (k = 0; k < 3; k++)
			s->water_glow[i][k] = s->waters[i]->deep[k] * (gfloat)light[k];
	for (i = 0; i < s->n_mats; i++)
		for (k = 0; k < 3 && s->mats[i].water; k++)
			s->mats[i].glow[k] = s->mats[i].deep[k] * (gfloat)light[k];
	if (s->has_streams)
	{
		PtRay ray;
		PtHit hit;

		/* straight up: the back of a river's surface first */
		memset (&ray, 0, sizeof ray);
		memcpy (ray.o, s->view[0].pos, sizeof ray.o);
		ray.d[0] = 0.0123f;
		ray.d[1] = 1.0f;
		ray.d[2] = 0.0071f;
		normalize3 (ray.d);
		ray.vis = LRG_PATH_TRACER_VISIBLE_CAMERA;
		if (intersect (s, &ray, PT_FAR, &hit) && hit.backface && (s->insts[hit.inst].flags & PT_INST_WATER))
			s->start_in = hit.inst;
	}
}

static void
build_decals (PtScene *s)
{
	g_autofree gfloat *boxes = NULL;
	guint              i;

	if (s->n_decals == 0)
		return;
	boxes = g_new (gfloat, (gsize)s->n_decals * 6u);
	for (i = 0; i < s->n_decals; i++)
		memcpy (boxes + (gsize)i * 6u, s->decals[i].box, 6u * sizeof (gfloat));
	s->decal_top = _lrg_bake_bvh_build_boxes (boxes, s->n_decals, &s->decal_order);
}

void
_lrg_pt_scene_prepare (PtScene *s)
{
	guint i;

	for (i = 0; i < s->n_mats; i++)
		if (s->mats[i].anisotropy != 0.0f)
			brushed_init ();
	build_top (s);
	build_emitters (s);
	build_sky (s);
	build_water (s);
	build_decals (s);
}
