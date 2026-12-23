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
#include <string.h>

#include "lrg-path-tracer-private.h"

#define PT_PI          BAKE_PI
#define PT_INV_PI      (0.31830988618379067154f)
#define PT_FAR         (1e30f)
#define ALPHA_MIN      (0.0009f)   /* GGX alpha of roughness 0.03 */
#define ALPHA_CLEAR    (0.0017f)   /* smoother glass does not blur at all */
#define PT_EPS         (4e-6f)
#define LUT_N          (64)
#define MEDIA_MAX      (6)
#define PT_EMIT_MAX    (1u << 24)  /* glowing triangles aimed at */
#define MEDIUM_WATER   (G_MAXUINT)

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
        guint32           salt)
{
	const PtMat *mat = inst_material (s, in, h->triangle);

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
} Filter;

static gboolean
filter_hit (const LrgBakeHit *h,
            gpointer          data)
{
	const Filter *f = data;

	return passes (f->s, f->in, f->inst, h, f->salt);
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
				if (!_lrg_bake_bvh_trace (in->mesh->bvh, o, d, 0.0f, best, FALSE,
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

		surface_base (in, mat, h->triangle, h->u, h->v, base, &metallic, &roughness);
		clear = metallic < 1.0f && (mat->thin || roughness * roughness < ALPHA_CLEAR);
		if (clear)
		{
			const guint32 *ix = in->mesh->idx + (gsize)h->triangle * 3u;
			const gfloat  *p0 = in->mesh->pos + (gsize)ix[0] * 3u;
			const gfloat  *p1 = in->mesh->pos + (gsize)ix[1] * 3u;
			const gfloat  *p2 = in->mesh->pos + (gsize)ix[2] * 3u;
			gfloat         e1[3];
			gfloat         e2[3];
			gfloat         ng[3];
			gfloat         ct;
			gfloat         f;

			for (k = 0; k < 3; k++)
			{
				e1[k] = p1[k] - p0[k];
				e2[k] = p2[k] - p0[k];
			}
			cross3 (e1, e2, ng);
			xform_normal (sh->inv, ng, ng);
			normalize3 (ng);
			f = fresnel_dielectric (MIN (fabsf (dot3 (ng, sh->ray->d)), 1.0f), mat->ior, &ct);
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
shade_water (Shade    *sh,
             gfloat    t_max,
             gboolean  in_water)
{
	const PtWater *w = sh->s->water;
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
 * segment starts in the water.
 */
static gboolean
shadow (const PtScene *s,
        const PtRay   *ray,
        gfloat         t_max,
        gboolean       in_water,
        gfloat        *open,
        gfloat        *clear)
{
	BvhRay r;
	Shade  sh;
	guint  stack[BVH_STACK];
	guint  sp = 0;
	gint   k;

	memset (&sh, 0, sizeof sh);
	sh.s = s;
	sh.ray = ray;
	for (k = 0; k < 3; k++)
		sh.open[k] = sh.tr[k] = 1.0f;
	if (s->water != NULL && !shade_water (&sh, t_max, in_water))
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
			if (_lrg_bake_bvh_trace (in->mesh->bvh, o, d, 0.0f, t_max, TRUE,
			                         (in->flags & (PT_INST_FILTER | PT_INST_CLEAR)) ? shade_hit : NULL, &sh, NULL))
				return FALSE;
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
             gfloat        alpha,
             gfloat        u1,
             gfloat        u2,
             gfloat       *h)
{
	gfloat w[3];
	gfloat phi = 2.0f * PT_PI * u1;
	gfloat z;
	gfloat s;

	w[0] = v[0] * alpha;
	w[1] = v[1] * alpha;
	w[2] = v[2];
	normalize3 (w);
	z = (1.0f - u2) * (1.0f + w[2]) - w[2];
	s = sqrtf (CLAMP (1.0f - z * z, 0.0f, 1.0f));
	h[0] = (s * cosf (phi) + w[0]) * alpha;
	h[1] = (s * sinf (phi) + w[1]) * alpha;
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

void
_lrg_pt_tables_init (void)
{
	static gsize done = 0;
	gint         i;
	gint         j;
	gint         a;
	gint         b;

	if (!g_once_init_enter (&done))
		return;
	for (i = 0; i < 256; i++)
		linear8[i] = to_linear ((gfloat)i / 255.0f);
	for (j = 0; j < LUT_N; j++)
	{
		gfloat rough = (gfloat)j / (gfloat)(LUT_N - 1);
		gfloat alpha = ggx_alpha (rough);

		for (i = 0; i < LUT_N; i++)
		{
			gfloat  nv = MAX ((gfloat)i / (gfloat)(LUT_N - 1), 1e-3f);
			gfloat  v[3];
			gdouble sa = 0.0;
			gdouble sb = 0.0;
			gdouble ss = 0.0;

			v[0] = sqrtf (1.0f - nv * nv);
			v[1] = 0.0f;
			v[2] = nv;
			for (a = 0; a < 16; a++)
			{
				for (b = 0; b < 16; b++)
				{
					gfloat u1 = ((gfloat)a + 0.5f) / 16.0f;
					gfloat u2 = ((gfloat)b + 0.5f) / 16.0f;
					gfloat h[3];
					gfloat l[3];
					gfloat vh;
					gfloat lz;
					gfloat z;
					gfloat s;

					/* GGX: the weight of a visible-normal sample is G2 / G1 */
					sample_vndf (v, alpha, u1, u2, h);
					vh = dot3 (v, h);
					lz = 2.0f * vh * h[2] - v[2];
					if (lz > 0.0f)
					{
						gfloat rl = smith_root (alpha * alpha, lz);
						gfloat rv = smith_root (alpha * alpha, nv);
						gfloat w = lz * (nv + rv) / (nv * rl + lz * rv);
						gfloat fc = pow5 (1.0f - CLAMP (vh, 0.0f, 1.0f));

						sa += (gdouble)((1.0f - fc) * w);
						sb += (gdouble)(fc * w);
					}

					/* sheen: uniform directions */
					z = u2;
					s = sqrtf (1.0f - z * z);
					l[0] = s * cosf (2.0f * PT_PI * u1);
					l[1] = s * sinf (2.0f * PT_PI * u1);
					l[2] = z;
					h[0] = l[0] + v[0];
					h[1] = l[1] + v[1];
					h[2] = l[2] + v[2];
					normalize3 (h);
					ss += (gdouble)(sheen_lobe (rough, z, nv, h[2]) * z * 2.0f * PT_PI);
				}
			}
			lut_a[j][i] = (gfloat)(sa / 256.0);
			lut_b[j][i] = (gfloat)(sb / 256.0);
			lut_sheen[j][i] = (gfloat)(ss / 256.0);
		}
	}
	g_once_init_leave (&done, 1);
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
	gfloat       pick[5];       /* chances: coat, sheen, specular, reflection, transmission */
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
	const gfloat  *p[3];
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
		p[j] = mesh->pos + (gsize)ix[j] * 3u;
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
		gfloat side;
		gfloat reach;

		for (k = 0; k < 3; k++)
			n[k] = 0.0f;
		for (j = 0; j < 3; j++)
			for (k = 0; k < 3; k++)
				n[k] += mesh->nrm[(gsize)ix[j] * 3u + (guint)k] * w[j];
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
				const gfloat *nv = mesh->nrm + (gsize)ix[j] * 3u;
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
	face_viewer (f->nc, wo);
	face_viewer (f->n, wo);

	/* colours and maps */
	surface_base (in, mat, hit->tri, hit->u, hit->v, f->base, &f->metallic, &f->roughness);
	memcpy (f->emission, mat->emission, sizeof f->emission);
	if (mat->tex[LRG_MATERIAL_SLOT_EMISSION] != NULL)
	{
		_lrg_pt_tex_sample (mat->tex[LRG_MATERIAL_SLOT_EMISSION], uv[0], uv[1], TRUE, c);
		for (k = 0; k < 3; k++)
			f->emission[k] *= c[k];
	}
}

/* Shares the light out over the layers for the view direction @wo. */
static void
surface_layers (Surf         *f,
                const gfloat *wo)
{
	const PtMat *mat = f->mat;
	gfloat nv = dot3 (f->n, wo);
	gfloat a = lut_read (lut_a, f->roughness, nv);
	gfloat b = lut_read (lut_b, f->roughness, nv);
	gfloat ess = MAX (a + b, 1e-3f);
	gfloat d0 = (mat->ior - 1.0f) / (mat->ior + 1.0f);
	gfloat top = 0.0f;
	gfloat coat_albedo = 0.0f;
	gfloat sheen_albedo = 0.0f;
	gfloat dielectric;
	gfloat sum;
	gint   k;

	d0 *= d0;
	f->alpha = ggx_alpha (f->roughness);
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
	}

	f->pick[0] = coat_albedo;
	f->pick[1] = sheen_albedo;
	f->pick[2] = luminance (f->spec) * f->under;
	f->pick[3] = luminance (f->refl);
	f->pick[4] = luminance (f->tran);
	sum = f->pick[0] + f->pick[1] + f->pick[2] + f->pick[3] + f->pick[4];
	for (k = 0; k < 5; k++)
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
		g = ggx_lobe (f->n, f->alpha, wo, wi, &p, &vh);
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

/* A direction in proportion to the visible GGX reflection around @n. */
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
	gfloat v[3];
	gfloat h[3];
	gfloat hw[3];
	gfloat c;
	gint   k;

	onb (n, t, b);
	v[0] = dot3 (wo, t);
	v[1] = dot3 (wo, b);
	v[2] = MAX (dot3 (wo, n), 1e-4f);
	sample_vndf (v, alpha, u1, u2, h);
	for (k = 0; k < 3; k++)
		hw[k] = t[k] * h[0] + b[k] * h[1] + n[k] * h[2];
	c = 2.0f * dot3 (wo, hw);
	for (k = 0; k < 3; k++)
		wi[k] = c * hw[k] - wo[k];
	normalize3 (wi);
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
	gfloat side;

	if (u3 < f->pick[0])
		sample_ggx (f->nc, f->coat_alpha, wo, u1, u2, wi);
	else if ((u3 -= f->pick[0]) < f->pick[2])
		sample_ggx (f->n, f->alpha, wo, u1, u2, wi);
	else if ((u3 -= f->pick[2]) < f->pick[4])
	{
		gfloat back[3];

		back[0] = -f->n[0];
		back[1] = -f->n[1];
		back[2] = -f->n[2];
		cosine_dir (back, u1, u2, wi);
	}
	else
		cosine_dir (f->n, u1, u2, wi);
	side = dot3 (f->ng, wi);
	*out_pdf = surface_eval (f, wo, wi, out_f);
	return side != 0.0f && *out_pdf > 0.0f;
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

						sample_vndf (v, alpha, ((gfloat)a + 0.5f) / 12.0f, ((gfloat)b + 0.5f) / 12.0f, h);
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
 * squared sine of its half angle, and the distance.  FALSE inside it. */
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
	if (*dist <= l->radius || *dist < 1e-6f)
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
	gfloat         area;
	gint           j;
	gint           k;

	inst_transform (in, time, ma, mb, &m, &inv);
	for (j = 0; j < 3; j++)
		xform_point (m, in->mesh->pos + (gsize)ix[j] * 3u, p[j]);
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
		const gfloat *a = in->mesh->pos + (gsize)ix[0] * 3u;

		e1[k] = in->mesh->pos[(gsize)ix[1] * 3u + (guint)k] - a[k];
		e2[k] = in->mesh->pos[(gsize)ix[2] * 3u + (guint)k] - a[k];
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

	/* the bodies the ray is inside of, innermost last */
	guint          n_media;
	struct
	{
		guint  id;
		gfloat ior;
		gfloat sigma[3];
	}              media[MEDIA_MAX];
} Path;

static inline gboolean
path_in_water (const Path *p)
{
	return p->n_media > 0 && p->media[p->n_media - 1u].id == MEDIUM_WATER;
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
		return p->s->v.caustics ? 1.0f : 0.0f;
	return power_weight (p->pdf, aimed);
}

/* Lights with a size that the ray meets before @t_max. */
static void
path_meet_lights (Path   *p,
                  gfloat  t_max)
{
	const PtScene *s = p->s;
	gfloat         total = -1.0f;
	guint          i;

	if (!p->rough && !p->mirrored && !s->v.visible_lights)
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
		}
		/* seen after glass or a mirror the light keeps the brightness it
		 * has from where the ray left */
		if (p->crossed || p->mirrored)
			from = p->ray.o;
		if (!light_cone (l, from, axis, &omc, &sin2, &dist))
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
		path_add (p, c, path_share (p, pdf));
	}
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
	if (!shadow (p->s, &ray, t_max, path_in_water (p), open, clear))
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
	sample_vndf (v, f->alpha, u1, u2, h);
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
	p->crossed = FALSE;
	p->mirrored = FALSE;
	p->layer_bit = f->layer_bit;
	memcpy (p->at, f->p, sizeof p->at);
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
	gint           k;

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

		/* numbers too large or broken: nothing to see there */
		if (!isfinite (dot3 (p->ray.d, p->ray.d)) || !isfinite (p->ray.o[0] + p->ray.o[1] + p->ray.o[2]))
			break;
		p->ray.salt = hash32 (p->smp.seed ^ hash32 (p->smp.index * 0x9e3779b9u + p->smp.dim));
		p->ray.vis = p->depth == 0 ? LRG_PATH_TRACER_VISIBLE_CAMERA : LRG_PATH_TRACER_VISIBLE_INDIRECT;
		solid = intersect (s, &p->ray, PT_FAR, &hit);
		if (solid)
			t = hit.t;

		/* water: its surface, its floor and its open sides */
		if (s->water != NULL)
		{
			gboolean inside = path_in_water (p);

			water = _lrg_pt_water_hit (s->water, p->ray.o, p->ray.d, t, inside, &tw, nw);
			if (water)
				t = tw;
			if (inside && s->water->floor_depth > 0.0f && p->ray.d[1] < 0.0f)
			{
				gfloat tf = (s->water->level - s->water->floor_depth - p->ray.o[1]) / p->ray.d[1];

				if (tf > 0.0f && tf < t)
				{
					t = tf;
					water = FALSE;
					floor_hit = TRUE;
				}
			}
			if (inside && s->water->bounded)
			{
				for (k = 0; k < 2; k++)
				{
					gfloat d = p->ray.d[k * 2];
					gfloat side;

					if (d == 0.0f)
						continue;
					side = (s->water->bounds[d > 0.0f ? k + 2 : k] - p->ray.o[k * 2]) / d;
					if (side < t)
					{
						t = MAX (side, 0.0f);
						water = floor_hit = FALSE;
						edge = TRUE;
					}
				}
			}
			else if (s->water->bounded)
			{
				gfloat enter;
				gfloat out;
				gfloat at[3];

				if (_lrg_pt_water_sides (s->water, p->ray.o, p->ray.d, &enter, &out) && enter > 0.0f && enter < t)
				{
					for (k = 0; k < 3; k++)
						at[k] = p->ray.o[k] + p->ray.d[k] * enter;
					if (_lrg_pt_water_below (s->water, at))
					{
						t = enter;
						water = FALSE;
						edge = TRUE;
					}
				}
			}
		}
		if (water || floor_hit || edge)
			solid = FALSE;

		/* what the medium takes and gives on the way */
		if (p->n_media > 0)
		{
			const gfloat *sigma = p->media[p->n_media - 1u].sigma;
			gfloat        glow[3];

			for (k = 0; k < 3; k++)
			{
				gfloat tr = sigma[k] > 0.0f ? expf (-sigma[k] * t) : 1.0f;

				glow[k] = path_in_water (p) ? s->water_glow[k] * (1.0f - tr) : 0.0f;
				if (path_in_water (p))
					glow[k] *= p->thr[k];
				p->thr[k] *= tr;
			}
			if (path_in_water (p))
			{
				gfloat one[3];

				/* path_add() multiplies by what is left; undo that */
				memcpy (one, p->thr, sizeof one);
				p->thr[0] = p->thr[1] = p->thr[2] = 1.0f;
				path_add (p, glow, 1.0f);
				memcpy (p->thr, one, sizeof one);
			}
		}

		if (s->n_lights > 0)
			path_meet_lights (p, solid || water || floor_hit || edge ? t : PT_FAR);

		if (edge)
		{
			for (k = 0; k < 3; k++)
				p->ray.o[k] += p->ray.d[k] * (t + PT_EPS * MAX (t, 1.0f));
			gone += t;
			if (path_in_water (p))
				media_pop (p, MEDIUM_WATER);
			else
				media_push (p, MEDIUM_WATER, s->water->ior, s->water->sigma);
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
			if (!seen)
			{
				memcpy (aux->albedo, tint_seen, sizeof tint_seen);
				aux->typical = !p->unlikely;
			}
			break;
		}
		aux->alpha = 1.0f;
		if (p->depth == 0)
			aux->depth = gone + t;

		if (water)
		{
			static const gfloat white[3] = { 1.0f, 1.0f, 1.0f };
			gfloat   at[3];
			gboolean inside = path_in_water (p);
			gfloat   big;

			for (k = 0; k < 3; k++)
				at[k] = p->ray.o[k] + p->ray.d[k] * t;
			big = MAX (fabsf (at[0]), MAX (fabsf (at[1]), fabsf (at[2])));
			path_cross (p, at, nw, nw, 4.0f * PT_EPS * MAX (big, 0.1f) + 1e-5f, MEDIUM_WATER, !inside,
			            s->water->ior, s->water->sigma, white);
			if (++clear_bounces > s->v.max_specular_bounces)
				break;
			continue;
		}

		if (floor_hit)
		{
			static const PtMat sand = {
				{ 0.5f, 0.5f, 0.5f }, 1.0f, PT_ALPHA_NONE, 0.5f, 0.0f, 1.0f, 1.0f, { 0.0f, 0.0f, 0.0f },
				1.0f, 0.0f, FALSE, { 0.0f, 0.0f, 0.0f }, 0.0f, { 1.0f, 1.0f, 1.0f }, 0.0f, 0.0f,
				{ 0.0f, 0.0f, 0.0f }, 0.5f, FALSE, TRUE, FALSE, NULL, { NULL }
			};

			memset (&f, 0, sizeof f);
			f.mat = &sand;
			f.layer_bit = G_MAXUINT32;
			f.front = TRUE;
			for (k = 0; k < 3; k++)
			{
				f.p[k] = f.lift[k] = p->ray.o[k] + p->ray.d[k] * t;
				f.base[k] = s->water->floor_color[k];
			}
			f.ng[1] = f.n[1] = f.nc[1] = 1.0f;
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
					aux->albedo[k] = CLAMP (tint_seen[k] * c[k], 0.0f, 1.0f);
				memcpy (aux->normal, f.n, sizeof f.n);
				aux->typical = !p->unlikely;
			}
			break;
		}
		if (!floor_hit)
			path_meet_emitter (p, &hit, &f);

		/* glass or not: a mixture is one or the other for each path */
		q = f.mat->transmission * (1.0f - f.metallic);
		sc.f = &f;
		sc.glass = q > 0.0f && (q >= 1.0f || sample1 (&p->smp) < q);
		if (sc.glass)
		{
			gboolean clear;

			f.alpha = f.roughness * f.roughness;
			clear = f.mat->thin || f.alpha < ALPHA_CLEAR;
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
			sc.eta = media_outside (p, hit.inst);
			sc.eta = f.front ? f.mat->ior / sc.eta : sc.eta / f.mat->ior;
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
				aux->albedo[k] = tint_seen[k] * (sc.glass ? sc.tint[k]
				                 : CLAMP (f.spec[k] * f.under + f.refl[k] + f.tran[k], 0.0f, 1.0f));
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
	if (s->water != NULL && _lrg_pt_water_below (s->water, p.ray.o))
		media_push (&p, MEDIUM_WATER, s->water->ior, s->water->sigma);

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

static void
build_water (PtScene *s)
{
	gdouble light[3] = { 0.0, 0.0, 0.0 };
	guint   x;
	guint   y;
	guint   i;
	gint    k;

	if (s->water == NULL)
		return;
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
	for (k = 0; k < 3; k++)
		s->water_glow[k] = s->water->deep[k] * (gfloat)light[k];
}

void
_lrg_pt_scene_prepare (PtScene *s)
{
	build_top (s);
	build_emitters (s);
	build_sky (s);
	build_water (s);
}
