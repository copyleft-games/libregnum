/* lrg-sprite-baker-pixels.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pixel stages of LrgSpriteBaker: an orthographic software rasterizer
 * that finds the triangle under every sample, the choice of one object,
 * colour and light level per pixel, light bands, lines, and the palette.
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-sprite-baker-private.h"

/* where the first band ends and the last begins, in half-lambert light */
#define SHADE_END      (0.46f)
#define HIGHLIGHT_FROM (0.90f)

/* half-lambert light of a surface in cast shadow, at most */
#define SHADOW_LIGHT   (0.30f)

/* two albedo samples this close (OKLab) are the same colour */
#define SAME_COLOR     (0.045f)

/* colours closer than this do not get a palette entry each */
#define ENTRY_DISTANCE (0.035f)

/* a band this near its border may be an artefact of one frame */
#define BAND_DOUBT     (0.10f)

/* parts up to this many pixels wide and high are details */
#define DETAIL_SIZE    (4.5f)

/* how many larger details to look through for the one a detail sits on */
#define DETAIL_PARENTS (256)

/* lightness of lines relative to the colour they replace */
#define OUTLINE_SHADE  (0.42f)
#define EDGE_SHADE     (0.68f)

#define NO_TRIANGLE    (G_MAXUINT32)

/* ==========================================================================
 * Colour
 * ========================================================================== */

gfloat
_lrg_baker_encode (gfloat linear)
{
	return linear > 0.0f ? powf (linear, 1.0f / 2.2f) : 0.0f;
}

gfloat
_lrg_baker_decode (gfloat display)
{
	return display > 0.0f ? powf (display, 2.2f) : 0.0f;
}

void
_lrg_baker_to_oklab (const gfloat *linear,
                     gfloat       *lab)
{
	gfloat l = cbrtf (0.4122214708f * linear[0] + 0.5363325363f * linear[1] + 0.0514459929f * linear[2]);
	gfloat m = cbrtf (0.2119034982f * linear[0] + 0.6806995451f * linear[1] + 0.1073969566f * linear[2]);
	gfloat s = cbrtf (0.0883024619f * linear[0] + 0.2817188376f * linear[1] + 0.6299787005f * linear[2]);

	lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
	lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
	lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

void
_lrg_baker_from_oklab (const gfloat *lab,
                       gfloat       *linear)
{
	gfloat l = lab[0] + 0.3963377774f * lab[1] + 0.2158037573f * lab[2];
	gfloat m = lab[0] - 0.1055613458f * lab[1] - 0.0638541728f * lab[2];
	gfloat s = lab[0] - 0.0894841775f * lab[1] - 1.2914855480f * lab[2];

	l = l * l * l;
	m = m * m * m;
	s = s * s * s;
	linear[0] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
	linear[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
	linear[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
}

static guint8
to_byte (gfloat linear)
{
	gfloat v;

	/* also what is not a number */
	if (!(linear > 0.0f))
		return 0;
	v = _lrg_baker_encode (MIN (linear, 1.0f));
	return (guint8) (v * 255.0f + 0.5f);
}

static void
byte_to_lab (const guint8 *rgb,
             gfloat       *lab)
{
	gfloat linear[3];
	gint   c;

	for (c = 0; c < 3; c++)
		linear[c] = _lrg_baker_decode (rgb[c] / 255.0f);
	_lrg_baker_to_oklab (linear, lab);
}

static gfloat
distance2 (const gfloat *a,
           const gfloat *b)
{
	gfloat x = a[0] - b[0];
	gfloat y = a[1] - b[1];
	gfloat z = a[2] - b[2];

	return x * x + y * y + z * z;
}

static gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gboolean
normalize3 (gfloat *v)
{
	gfloat l = sqrtf (dot3 (v, v));

	if (!(l > 1e-12f) || !isfinite (l))
		return FALSE;
	v[0] /= l;
	v[1] /= l;
	v[2] /= l;
	return TRUE;
}

/* ==========================================================================
 * Camera
 * ========================================================================== */

void
_lrg_baker_camera_orient (BakerCamera *camera,
                          gfloat       pitch,
                          gfloat       yaw)
{
	gdouble p = pitch * G_PI / 180.0;
	gdouble y = yaw * G_PI / 180.0;
	gfloat  sp = (gfloat) sin (p);
	gfloat  cp = (gfloat) cos (p);
	gfloat  sy = (gfloat) sin (y);
	gfloat  cy = (gfloat) cos (y);

	/* The model turned by yaw about +Y in front of a fixed camera looks like
	 * the camera going around it by -yaw. */
	camera->right[0] = cy;
	camera->right[1] = 0.0f;
	camera->right[2] = sy;
	camera->up[0] = sy * sp;
	camera->up[1] = cp;
	camera->up[2] = -cy * sp;
	camera->forward[0] = sy * cp;
	camera->forward[1] = -sp;
	camera->forward[2] = -cy * cp;
}

/* ==========================================================================
 * Visibility
 * ========================================================================== */

typedef struct
{
	gfloat  depth;
	guint32 triangle;
	gfloat  u;           /* weights of the second and third corner */
	gfloat  v;
} Sample;

G_STATIC_ASSERT (sizeof (Sample) == BAKER_SAMPLE_BYTES);

typedef struct
{
	const BakerCamera *camera;
	const BakerGeo    *geo;
	const gfloat      *pos;
	const gfloat      *nrm;
	const gfloat      *uv;
	const gfloat      *col;
	const gfloat      *glow;
	const guint32     *idx;
	const guint32     *mat;
	const guint32     *obj;
	guint              n_triangles;
	gfloat            *screen;     /* x, y (samples), depth per vertex */
	gfloat            *nudge;      /* x, y (samples) per object, nullable */
	gfloat            *texels;     /* texture texels per sample, per triangle */
	Sample            *samples;
	gint               width;      /* in samples */
	gint               height;
	gint               ss;
} Raster;

static const BakerMaterial *
material_at (const BakerCamera *camera,
             guint32            index)
{
	return &g_array_index (camera->materials, BakerMaterial, MIN (index, camera->materials->len - 1));
}

static void
corner_blend (const gfloat  *values,
              const guint32 *corner,
              guint          n,
              gfloat         u,
              gfloat         v,
              gfloat        *out)
{
	gfloat w = 1.0f - u - v;
	guint  c;

	for (c = 0; c < n; c++)
		out[c] = w * values[(gsize) corner[0] * n + c] + u * values[(gsize) corner[1] * n + c]
		         + v * values[(gsize) corner[2] * n + c];
}

/* linear RGBA of a point of a triangle */
static void
surface_color (const Raster        *r,
               const BakerMaterial *m,
               guint32              triangle,
               gfloat               u,
               gfloat               v,
               gfloat              *out,
               gfloat              *glow)
{
	const guint32 *corner = r->idx + (gsize) triangle * 3;
	gfloat         tex[2];
	gfloat         st[2];
	gfloat         texel[4];
	gint           c;

	corner_blend (r->col, corner, 4, u, v, out);
	for (c = 0; c < 4; c++)
		out[c] *= m->color[c];
	if (glow != NULL)
	{
		corner_blend (r->glow, corner, 3, u, v, glow);
		for (c = 0; c < 3; c++)
			glow[c] += m->glow == NULL ? m->emission[c] : 0.0f;
	}
	if (m->albedo == NULL && m->glow == NULL)
		return;
	corner_blend (r->uv, corner, 2, u, v, tex);
	st[0] = m->uv[0] * tex[0] + m->uv[1] * tex[1] + m->uv[2];
	st[1] = m->uv[3] * tex[0] + m->uv[4] * tex[1] + m->uv[5];
	if (m->albedo != NULL)
	{
		_lrg_baker_texture_fetch (m->albedo, st[0], st[1],
		                          r->texels[triangle] * _lrg_baker_texture_get_area (m->albedo), texel);
		for (c = 0; c < 3; c++)
			out[c] *= _lrg_baker_decode (texel[c]);
		out[3] *= texel[3];
	}
	if (m->glow != NULL && glow != NULL)
	{
		_lrg_baker_texture_fetch (m->glow, st[0], st[1],
		                          r->texels[triangle] * _lrg_baker_texture_get_area (m->glow), texel);
		for (c = 0; c < 3; c++)
			glow[c] += m->emission[c] * _lrg_baker_decode (texel[c]);
	}
}

static void
draw_triangle (Raster  *r,
               guint32  triangle)
{
	const guint32       *corner = r->idx + (gsize) triangle * 3;
	gfloat               a[3];
	gfloat               b[3];
	gfloat               c[3];
	const BakerMaterial *m = material_at (r->camera, r->mat[triangle]);
	gdouble              abx;
	gdouble              aby;
	gdouble              acx;
	gdouble              acy;
	gdouble              area;
	gdouble              inverse;
	gdouble              low_x;
	gdouble              low_y;
	gdouble              high_x;
	gdouble              high_y;
	gint                 x0;
	gint                 x1;
	gint                 y0;
	gint                 y1;
	gint                 x;
	gint                 y;

	memcpy (a, r->screen + (gsize) corner[0] * 3, sizeof a);
	memcpy (b, r->screen + (gsize) corner[1] * 3, sizeof b);
	memcpy (c, r->screen + (gsize) corner[2] * 3, sizeof c);
	if (r->nudge != NULL)
	{
		const gfloat *nudge = r->nudge + (gsize) r->obj[triangle] * 2;

		a[0] += nudge[0];
		a[1] += nudge[1];
		b[0] += nudge[0];
		b[1] += nudge[1];
		c[0] += nudge[0];
		c[1] += nudge[1];
	}
	abx = (gdouble) b[0] - a[0];
	aby = (gdouble) b[1] - a[1];
	acx = (gdouble) c[0] - a[0];
	acy = (gdouble) c[1] - a[1];
	area = abx * acy - aby * acx;

	/* also drops what is not finite */
	if (!(fabs (area) > 1e-9) || !isfinite (area))
		return;
	inverse = 1.0 / area;
	low_x = MIN (a[0], MIN (b[0], c[0]));
	low_y = MIN (a[1], MIN (b[1], c[1]));
	high_x = MAX (a[0], MAX (b[0], c[0]));
	high_y = MAX (a[1], MAX (b[1], c[1]));
	if (high_x < 0.0 || high_y < 0.0 || low_x > r->width || low_y > r->height)
		return;
	x0 = (gint) MAX (floor (low_x - 0.5), 0.0);
	y0 = (gint) MAX (floor (low_y - 0.5), 0.0);
	x1 = (gint) MIN (ceil (high_x - 0.5), r->width - 1.0);
	y1 = (gint) MIN (ceil (high_y - 0.5), r->height - 1.0);

	if (m->albedo != NULL || m->glow != NULL)
	{
		const gfloat *ta = r->uv + (gsize) corner[0] * 2;
		const gfloat *tb = r->uv + (gsize) corner[1] * 2;
		const gfloat *tc = r->uv + (gsize) corner[2] * 2;
		gdouble       uv_area = ((gdouble) tb[0] - ta[0]) * ((gdouble) tc[1] - ta[1])
		                        - ((gdouble) tb[1] - ta[1]) * ((gdouble) tc[0] - ta[0]);

		uv_area *= (gdouble) m->uv[0] * m->uv[4] - (gdouble) m->uv[1] * m->uv[3];
		r->texels[triangle] = (gfloat) fabs (uv_area * inverse);
	}

	for (y = y0; y <= y1; y++)
	{
		gdouble py = y + 0.5 - a[1];

		for (x = x0; x <= x1; x++)
		{
			gdouble  px = x + 0.5 - a[0];
			gdouble  u = (px * acy - py * acx) * inverse;
			gdouble  v = (abx * py - aby * px) * inverse;
			Sample  *s;
			gfloat   depth;

			/* a little generous, so that shared edges never leave holes */
			if (u < -1e-6 || v < -1e-6 || u + v > 1.0 + 1e-6)
				continue;
			depth = (gfloat) ((1.0 - u - v) * a[2] + u * b[2] + v * c[2]);
			s = &r->samples[(gsize) y * (gsize) r->width + (gsize) x];
			if (s->triangle != NO_TRIANGLE && !(depth < s->depth))
				continue;
			if (m->cutoff > 0.0f)
			{
				gfloat color[4];

				surface_color (r, m, triangle, (gfloat) u, (gfloat) v, color, NULL);
				if (color[3] < m->cutoff)
					continue;
			}
			s->depth = depth;
			s->triangle = triangle;
			s->u = (gfloat) u;
			s->v = (gfloat) v;
		}
	}
}

/* the normal the viewer sees, in model space; does not trust the winding */
static void
surface_normal (const Raster *r,
                const Sample *s,
                gfloat       *out)
{
	const guint32 *corner = r->idx + (gsize) s->triangle * 3;
	const gfloat  *a = r->pos + (gsize) corner[0] * 3;
	const gfloat  *b = r->pos + (gsize) corner[1] * 3;
	const gfloat  *c = r->pos + (gsize) corner[2] * 3;
	gfloat         face[3];
	gfloat         sum[3];
	gfloat         ab[3];
	gfloat         ac[3];
	gfloat         side = 1.0f;
	gint           k;

	for (k = 0; k < 3; k++)
	{
		ab[k] = b[k] - a[k];
		ac[k] = c[k] - a[k];
		sum[k] = r->nrm[(gsize) corner[0] * 3 + (gsize) k] + r->nrm[(gsize) corner[1] * 3 + (gsize) k]
		         + r->nrm[(gsize) corner[2] * 3 + (gsize) k];
	}
	face[0] = ab[1] * ac[2] - ab[2] * ac[1];
	face[1] = ab[2] * ac[0] - ab[0] * ac[2];
	face[2] = ab[0] * ac[1] - ab[1] * ac[0];
	if (!normalize3 (face))
		for (k = 0; k < 3; k++)
			face[k] = -r->camera->forward[k];
	corner_blend (r->nrm, corner, 3, s->u, s->v, out);
	if (!normalize3 (out))
	{
		memcpy (out, face, sizeof face);
		if (dot3 (out, r->camera->forward) > 0.0f)
			side = -1.0f;
	}
	else
	{
		/* the back of a sheet: its normal points away with the face */
		if (dot3 (face, sum) < 0.0f)
			for (k = 0; k < 3; k++)
				face[k] = -face[k];
		if (dot3 (face, r->camera->forward) > 0.0f)
			side = -1.0f;
	}
	for (k = 0; k < 3; k++)
		out[k] *= side;
}

/* ==========================================================================
 * One pixel from its samples
 * ========================================================================== */

/* half-lambert light spread so that bands start where they look right */
static gfloat
remap_light (gfloat light,
             guint  bands)
{
	gfloat first;
	gfloat last;

	if (bands < 2)
		return light;
	first = 1.0f / (gfloat) bands;
	last = (gfloat) (bands - 1) / (gfloat) bands;
	if (light < SHADE_END)
		return light / SHADE_END * first;
	/* two bands: shade and light, no highlight */
	if (bands == 2)
		return first + (light - SHADE_END) / (1.0f - SHADE_END) * (1.0f - first);
	if (light < HIGHLIGHT_FROM)
		return first + (light - SHADE_END) / (HIGHLIGHT_FROM - SHADE_END) * (last - first);
	return last + (light - HIGHLIGHT_FROM) / (1.0f - HIGHLIGHT_FROM) * (1.0f - last);
}

static void
resolve_pixel (const Raster *r,
               LrgBakeBvh   *shadow,
               const gfloat *light,
               gint          px,
               gint          py,
               BakerPx      *out)
{
	const BakerOptions  *options = r->camera->options;
	const BakerMaterial *m;
	const Sample        *picked[64];
	gfloat               labs[64][3];
	gfloat               glows[64][3];
	guint32              keys[64];
	gfloat               votes[64];
	guint                n_keys = 0;
	guint                n_hit = 0;
	guint                n = 0;
	guint                best = 0;
	guint                chosen = 0;
	guint                chosen_votes = 0;
	gfloat               total_light = 0.0f;
	gfloat               total_depth = 0.0f;
	gfloat               normal[3] = { 0.0f, 0.0f, 0.0f };
	gfloat               lights[64];
	guint32              object;
	guint32              material;
	gint                 ss = r->ss;
	gint                 sx;
	gint                 sy;
	guint                i;
	guint                j;

	memset (out, 0, sizeof *out);

	/* which object has most of the pixel */
	for (sy = 0; sy < ss; sy++)
	{
		for (sx = 0; sx < ss; sx++)
		{
			const Sample *s = &r->samples[(gsize) (py * ss + sy) * (gsize) r->width + (gsize) (px * ss + sx)];
			guint32       key;

			if (s->triangle == NO_TRIANGLE)
				continue;
			n_hit++;
			key = s->triangle;
			for (i = 0; i < n_keys; i++)
				if (r->obj[keys[i]] == r->obj[key] && r->mat[keys[i]] == r->mat[key])
					break;
			if (i == n_keys)
			{
				keys[n_keys] = key;
				votes[n_keys++] = 0.0f;
			}
			votes[i] += material_at (r->camera, r->mat[key])->priority;
		}
	}
	if (n_hit == 0 || (gfloat) n_hit < options->coverage * (gfloat) (ss * ss))
		return;
	for (i = 1; i < n_keys; i++)
		if (votes[i] > votes[best])
			best = i;
	object = r->obj[keys[best]];
	material = r->mat[keys[best]];
	m = material_at (r->camera, material);

	for (sy = 0; sy < ss; sy++)
	{
		for (sx = 0; sx < ss; sx++)
		{
			const Sample *s = &r->samples[(gsize) (py * ss + sy) * (gsize) r->width + (gsize) (px * ss + sx)];
			gfloat        color[4];
			gfloat        nrm[3];
			gint          k;

			if (s->triangle == NO_TRIANGLE || r->obj[s->triangle] != object || r->mat[s->triangle] != material)
				continue;
			surface_color (r, m, s->triangle, s->u, s->v, color, glows[n]);
			_lrg_baker_to_oklab (color, labs[n]);
			picked[n] = s;
			surface_normal (r, s, nrm);
			lights[n] = 0.5f + 0.5f * dot3 (nrm, light);
			total_light += lights[n++];
			total_depth += s->depth;
			for (k = 0; k < 3; k++)
				normal[k] += nrm[k];
		}
	}

	total_light /= (gfloat) n;

	/* rays from four of the samples are enough for a shadow's border */
	if (shadow != NULL)
	{
		guint n_rays = MIN (n, 4);

		total_light = 0.0f;
		for (i = 0; i < n_rays; i++)
		{
			guint         at = (2 * i + 1) * n / (2 * n_rays);
			const Sample *s = picked[at];
			gfloat        l = lights[at];

			if (l > SHADOW_LIGHT)
			{
				gfloat origin[3];
				gfloat nrm[3];
				gint   k;

				surface_normal (r, s, nrm);
				corner_blend (r->pos, r->idx + (gsize) s->triangle * 3, 3, s->u, s->v, origin);
				for (k = 0; k < 3; k++)
					origin[k] += (nrm[k] * 0.004f - r->camera->forward[k] * 0.002f) * r->camera->extent;
				if (lrg_bake_bvh_occluded (shadow, origin, light, 0.0f, r->camera->extent * 4.0f))
					l = SHADOW_LIGHT;
			}
			total_light += l;
		}
		total_light /= (gfloat) n_rays;
	}

	/* the commonest colour: the sample most others agree with */
	for (i = 0; i < n; i++)
	{
		guint agree = 0;

		for (j = 0; j < n; j++)
			if (distance2 (labs[i], labs[j]) < SAME_COLOR * SAME_COLOR)
				agree++;
		if (agree > chosen_votes)
		{
			chosen_votes = agree;
			chosen = i;
		}
	}
	memcpy (out->albedo, labs[chosen], sizeof out->albedo);
	memcpy (out->glow, glows[chosen], sizeof out->glow);
	out->depth = total_depth / (gfloat) n;
	out->object = object;
	out->material = material;
	out->light = remap_light (CLAMP (total_light, 0.0f, 1.0f), options->bands);
	out->flags = BAKER_PX_FILLED;
	if (m->unlit)
		out->flags |= BAKER_PX_UNLIT;
	if (!normalize3 (normal))
		surface_normal (r, picked[chosen], normal);
	out->normal[0] = dot3 (normal, r->camera->right);
	out->normal[1] = dot3 (normal, r->camera->up);
	out->normal[2] = -dot3 (normal, r->camera->forward);
}

/* ==========================================================================
 * Bands
 * ========================================================================== */

/* the band where a surface has its own colour */
static gint
middle_band (guint bands)
{
	if (bands <= 1)
		return 0;
	return bands == 2 ? 1 : (gint) bands - 2;
}

static gfloat
bayer (gint x,
       gint y)
{
	/* 4 x 4: a larger pattern reads as noise at this size */
	static const guint8 order[4][4] = {
		{ 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
	};

	return ((gfloat) order[y & 3][x & 3] + 0.5f) / 16.0f - 0.5f;
}

static void
choose_bands (const BakerCamera *camera,
              BakerPx           *px)
{
	const BakerOptions *o = camera->options;
	gint                x;
	gint                y;

	for (y = 0; y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			BakerPx *p = &px[y * camera->width + x];

			if (!(p->flags & BAKER_PX_FILLED))
				continue;
			/* the pattern moves with the body */
			if (o->dither > 0.0f)
				p->light += bayer (x - camera->lock_x, y - camera->lock_y) * o->dither
				            / (gfloat) (o->bands > 0 ? o->bands : 8);
			p->light = CLAMP (p->light, 0.0f, 1.0f);
			if (o->bands > 0)
				p->band = (gint16) CLAMP ((gint) (p->light * (gfloat) o->bands), 0, (gint) o->bands - 1);
			if (p->flags & BAKER_PX_UNLIT)
				p->band = (gint16) middle_band (o->bands);
		}
	}
}

static const gint side_x[4] = { 0, -1, 1, 0 };
static const gint side_y[4] = { 1, 0, 0, -1 };

/* the pixel @k sides away, NULL outside the image */
static const BakerPx *
neighbour (const BakerCamera *camera,
           const BakerPx     *px,
           gint               x,
           gint               y,
           gint               k)
{
	x += side_x[k];
	y += side_y[k];
	if (x < 0 || y < 0 || x >= camera->width || y >= camera->height)
		return NULL;
	return &px[y * camera->width + x];
}

/* the first of @votes (at most four) that occurs @least times, -1: none */
static gint
most_votes (const gint *votes,
            gint        n,
            gint        least)
{
	gint i;
	gint k;

	for (i = 0; i < n; i++)
	{
		gint count = 0;

		for (k = 0; k < n; k++)
			count += votes[k] == votes[i];
		if (count >= least)
			return i;
	}
	return -1;
}

/* specks: lone pixels outside the silhouette, lone bands inside it */
static void
clean_pixels (const BakerCamera *camera,
              BakerPx           *px)
{
	gsize                size = (gsize) camera->width * (gsize) camera->height * sizeof (BakerPx);
	g_autofree BakerPx  *in = g_memdup2 (px, size);
	gint                 x;
	gint                 y;

	for (y = 0; y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			const BakerPx *p = &in[y * camera->width + x];
			gint           filled = 0;
			gint           same = 0;
			gint           bands[4];
			gint           n_other = 0;
			gint           k;

			if (!(p->flags & BAKER_PX_FILLED))
				continue;
			for (k = 0; k < 4; k++)
			{
				const BakerPx *q = neighbour (camera, in, x, y, k);

				if (q == NULL || !(q->flags & BAKER_PX_FILLED))
					continue;
				filled++;
				if (q->object != p->object || q->material != p->material)
					continue;
				if (q->band == p->band)
					same++;
				else
					bands[n_other++] = q->band;
			}
			if (filled == 0)
			{
				gint dx;
				gint dy;

				for (dy = -1; dy <= 1; dy += 2)
					for (dx = -1; dx <= 1; dx += 2)
						if (x + dx >= 0 && y + dy >= 0 && x + dx < camera->width && y + dy < camera->height
						    && (in[(y + dy) * camera->width + x + dx].flags & BAKER_PX_FILLED))
							filled++;
				if (filled < 2)
					memset (&px[y * camera->width + x], 0, sizeof (BakerPx));
			}
			else if (same == 0 && n_other >= 3 && camera->options->dither <= 0.0f)
			{
				/* a band that three of them share, wherever the fourth lies */
				k = most_votes (bands, n_other, 3);
				if (k >= 0)
					px[y * camera->width + x].band = (gint16) bands[k];
			}
		}
	}
}

typedef struct
{
	guint32 object;
	gfloat  area;
} Detail;

/* large ones first */
static gint
compare_details (gconstpointer a,
                 gconstpointer b)
{
	const Detail *x = a;
	const Detail *y = b;

	if (x->area != y->area)
		return x->area > y->area ? -1 : 1;
	return x->object < y->object ? -1 : x->object > y->object;
}

/*
 * Small parts (eyes, buckles) moved by less than half a pixel to where they
 * cover whole pixels, so that they look the same in every frame instead of
 * falling between two pixels now and then.
 */
static void
snap_details (Raster *r)
{
	g_autofree gfloat *bounds = NULL;      /* low x, y, high x, y */
	g_autoptr(GArray)  details = NULL;
	guint32            n = 0;
	guint32            t;
	guint32            k;

	for (t = 0; t < r->n_triangles; t++)
		n = MAX (n, r->obj[t] + 1);
	if (n < 2)
		return;
	bounds = g_new (gfloat, (gsize) n * 4);
	for (k = 0; k < n; k++)
	{
		bounds[(gsize) k * 4] = bounds[(gsize) k * 4 + 1] = G_MAXFLOAT;
		bounds[(gsize) k * 4 + 2] = bounds[(gsize) k * 4 + 3] = -G_MAXFLOAT;
	}
	for (t = 0; t < r->n_triangles; t++)
	{
		gfloat *b = bounds + (gsize) r->obj[t] * 4;

		for (k = 0; k < 3; k++)
		{
			const gfloat *s = r->screen + (gsize) r->idx[(gsize) t * 3 + k] * 3;

			b[0] = MIN (b[0], s[0]);
			b[1] = MIN (b[1], s[1]);
			b[2] = MAX (b[2], s[0]);
			b[3] = MAX (b[3], s[1]);
		}
	}
	details = g_array_new (FALSE, FALSE, sizeof (Detail));
	for (k = 0; k < n; k++)
	{
		const gfloat *b = bounds + (gsize) k * 4;
		Detail        detail;

		if (!(b[2] - b[0] <= DETAIL_SIZE * (gfloat) r->ss) || !(b[3] - b[1] <= DETAIL_SIZE * (gfloat) r->ss))
			continue;
		detail.object = k;
		detail.area = (b[2] - b[0]) * (b[3] - b[1]);
		g_array_append_val (details, detail);
	}
	if (details->len == 0)
		return;
	g_array_sort (details, compare_details);

	r->nudge = g_new0 (gfloat, (gsize) n * 2);
	for (k = 0; k < details->len; k++)
	{
		guint32       object = g_array_index (details, Detail, k).object;
		const gfloat *b = bounds + (gsize) object * 4;
		gfloat       *nudge = r->nudge + (gsize) object * 2;
		gfloat        centre[2];
		guint32       parent;
		gint          axis;

		centre[0] = (b[0] + b[2]) * 0.5f;
		centre[1] = (b[1] + b[3]) * 0.5f;
		/* a pupil goes with its eye first, so that it stays on its side */
		for (parent = k; parent > 0 && k - parent < DETAIL_PARENTS; parent--)
		{
			guint32       other = g_array_index (details, Detail, parent - 1).object;
			const gfloat *p = bounds + (gsize) other * 4;

			if (centre[0] > p[0] && centre[0] < p[2] && centre[1] > p[1] && centre[1] < p[3])
			{
				memcpy (nudge, r->nudge + (gsize) other * 2, 2 * sizeof (gfloat));
				break;
			}
		}
		for (axis = 0; axis < 2; axis++)
		{
			gfloat middle = (centre[axis] + nudge[axis]) / (gfloat) r->ss;
			gfloat size = (b[axis + 2] - b[axis]) / (gfloat) r->ss;
			gfloat phase = ((gint) MAX (rintf (size), 1.0f)) % 2 != 0 ? 0.5f : 0.0f;

			nudge[axis] += (floorf (middle - phase + 0.5f) + phase - middle) * (gfloat) r->ss;
		}
	}
}

void
_lrg_baker_render (const BakerCamera *camera,
                   const BakerGeo    *geo,
                   LrgBakeBvh        *shadow,
                   BakerPx           *out)
{
	const BakerOptions *o = camera->options;
	guint               n_vertices = geo->pos->len / 3;
	Raster              r;
	gfloat              light[3];
	gsize               n_samples;
	gsize               i;
	guint               v;
	gint                x;
	gint                y;
	gint                c;

	memset (&r, 0, sizeof r);
	r.camera = camera;
	r.geo = geo;
	r.pos = (const gfloat *) (gpointer) geo->pos->data;
	r.nrm = (const gfloat *) (gpointer) geo->nrm->data;
	r.uv = (const gfloat *) (gpointer) geo->uv->data;
	r.col = (const gfloat *) (gpointer) geo->col->data;
	r.glow = (const gfloat *) (gpointer) geo->glow->data;
	r.idx = (const guint32 *) (gpointer) geo->idx->data;
	r.mat = (const guint32 *) (gpointer) geo->mat->data;
	r.obj = (const guint32 *) (gpointer) geo->obj->data;
	r.n_triangles = geo->idx->len / 3;
	r.ss = (gint) o->supersample;
	r.width = camera->width * r.ss;
	r.height = camera->height * r.ss;
	r.screen = g_new (gfloat, (gsize) MAX (n_vertices, 1) * 3);
	r.texels = g_new0 (gfloat, MAX (r.n_triangles, 1));
	n_samples = (gsize) r.width * (gsize) r.height;
	r.samples = g_new (Sample, n_samples);
	for (i = 0; i < n_samples; i++)
	{
		r.samples[i].triangle = NO_TRIANGLE;
		r.samples[i].depth = 0.0f;
	}

	for (v = 0; v < n_vertices; v++)
	{
		gfloat  p[3];
		gfloat *s = r.screen + (gsize) v * 3;

		for (c = 0; c < 3; c++)
			p[c] = r.pos[(gsize) v * 3 + (gsize) c] - camera->pivot[c];
		s[0] = ((gfloat) camera->pivot_x + camera->shift_x + dot3 (p, camera->right) * camera->scale)
		       * (gfloat) r.ss;
		s[1] = ((gfloat) camera->pivot_y - camera->shift_y - dot3 (p, camera->up) * camera->scale)
		       * (gfloat) r.ss;
		s[2] = dot3 (p, camera->forward);
	}
	if (o->snap_details)
		snap_details (&r);
	for (v = 0; v < r.n_triangles; v++)
		draw_triangle (&r, v);

	for (c = 0; c < 3; c++)
		light[c] = o->light[0] * camera->right[c] + o->light[1] * camera->up[c]
		           - o->light[2] * camera->forward[c];
	for (y = 0; y < camera->height; y++)
		for (x = 0; x < camera->width; x++)
			resolve_pixel (&r, shadow, light, x, y, &out[y * camera->width + x]);

	g_free (r.screen);
	g_free (r.nudge);
	g_free (r.texels);
	g_free (r.samples);

	choose_bands (camera, out);
	if (o->cleanup)
		clean_pixels (camera, out);
}

/* the pixel of another frame that shows the same place of the body */
static const BakerPx *
matching (const BakerCamera *camera,
          const BakerCamera *other_camera,
          const BakerPx     *other,
          gint               x,
          gint               y)
{
	x += other_camera->lock_x - camera->lock_x;
	y += other_camera->lock_y - camera->lock_y;
	if (x < 0 || y < 0 || x >= camera->width || y >= camera->height)
		return NULL;
	return &other[y * camera->width + x];
}

void
_lrg_baker_stabilize (const BakerCamera *camera,
                      const BakerPx     *prev,
                      const BakerCamera *prev_camera,
                      const BakerPx     *next,
                      const BakerCamera *next_camera,
                      const BakerPx     *in,
                      BakerPx           *out)
{
	guint bands = camera->options->bands;
	gint  x;
	gint  y;

	memcpy (out, in, (gsize) camera->width * (gsize) camera->height * sizeof (BakerPx));
	if (bands < 2)
		return;
	for (y = 0; y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			const BakerPx *p = &in[y * camera->width + x];
			const BakerPx *a = matching (camera, prev_camera, prev, x, y);
			const BakerPx *b = matching (camera, next_camera, next, x, y);
			gfloat         border;

			if (!(p->flags & BAKER_PX_FILLED) || a == NULL || b == NULL || a->band != b->band || a->band == p->band
			    || !(a->flags & BAKER_PX_FILLED) || !(b->flags & BAKER_PX_FILLED)
			    || a->object != p->object || b->object != p->object)
				continue;
			/* only light that is close to the other band */
			border = (gfloat) MAX (a->band, p->band) / (gfloat) bands;
			if (ABS (a->band - p->band) == 1 && fabsf (p->light - border) * (gfloat) bands < BAND_DOUBT * 3.0f)
				out[y * camera->width + x].band = a->band;
		}
	}
}

/* ==========================================================================
 * Lines and colour
 * ========================================================================== */

/* interior lines: on the far side of a step, in creases, between objects */
static void
find_edges (const BakerCamera *camera,
            BakerPx           *px)
{
	const BakerOptions *o = camera->options;
	gfloat              step = o->depth_edges * camera->extent;
	gfloat              crease = o->normal_edges > 0.0f ? cosf (o->normal_edges * (gfloat) (G_PI / 180.0)) : -2.0f;
	gint                x;
	gint                y;
	gint                k;

	if (step <= 0.0f && o->normal_edges <= 0.0f && !o->object_edges)
		return;
	for (y = 0; y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			BakerPx *p = &px[y * camera->width + x];

			if (!(p->flags & BAKER_PX_FILLED))
				continue;
			for (k = 0; k < 4; k++)
			{
				const BakerPx *q = neighbour (camera, px, x, y, k);
				const BakerPx *opposite = neighbour (camera, px, x, y, 3 - k);
				gfloat         gap;

				if (q == NULL || !(q->flags & BAKER_PX_FILLED))
					continue;
				gap = p->depth - q->depth;
				if (step > 0.0f && gap > step)
				{
					/* a slope steps on both sides, an edge on one */
					if (opposite == NULL || !(opposite->flags & BAKER_PX_FILLED)
					    || gap > 2.5f * fabsf (opposite->depth - p->depth))
						p->flags |= BAKER_PX_EDGE;
				}
				/* one of the two: the farther, else the lower or right one */
				if (gap < 0.0f || (gap == 0.0f && k < 2))
					continue;
				if (o->object_edges && q->object != p->object)
					p->flags |= BAKER_PX_EDGE;
				if (o->normal_edges > 0.0f && dot3 (p->normal, q->normal) < crease)
					p->flags |= BAKER_PX_EDGE;
			}
		}
	}
}

/* an albedo in a band; @step is bands from the middle, fractions allowed */
static void
shade (const BakerOptions *o,
       const gfloat       *albedo,
       gfloat              step,
       gfloat             *out)
{
	/* where shadows and lights lean to: blue-violet and yellow */
	static const gfloat cold[2] = { 0.012f, -0.060f };
	static const gfloat warm[2] = { 0.004f, 0.045f };
	gfloat              reach = (gfloat) MAX (middle_band (o->bands > 0 ? o->bands : 4), 1);
	gfloat              amount;

	memcpy (out, albedo, 3 * sizeof (gfloat));
	if (step < 0.0f)
	{
		amount = MIN (-step / reach, 1.0f);
		out[0] *= 1.0f - o->contrast * amount;
		out[1] += cold[0] * o->hue_shift * amount;
		out[2] += cold[1] * o->hue_shift * amount * MIN (albedo[0] * 1.5f, 1.0f);
	}
	else if (step > 0.0f)
	{
		amount = MIN (step, 1.0f);
		out[0] += o->contrast * amount * (0.10f + 0.22f * (1.0f - albedo[0]));
		out[0] = MIN (out[0], 1.0f);
		out[1] += warm[0] * o->hue_shift * amount;
		out[2] += warm[1] * o->hue_shift * amount * MIN (albedo[0] * 1.5f, 1.0f);
	}
}

/* the colour of a filled pixel, OKLab, before lines */
static void
pixel_color (const BakerCamera *camera,
             const BakerPx     *p,
             gfloat            *lab)
{
	const BakerOptions *o = camera->options;
	gfloat              linear[3];
	gfloat              step = 0.0f;

	if (!(p->flags & BAKER_PX_UNLIT))
	{
		if (o->bands > 1)
			step = (gfloat) (p->band - middle_band (o->bands));
		else if (o->bands == 0)
			step = p->light < 0.7f ? (p->light / 0.7f - 1.0f) * (gfloat) middle_band (4) : (p->light - 0.7f) / 0.3f;
	}
	/* what glows does not get darker where the light is not */
	if (step < 0.0f && p->glow[0] + p->glow[1] + p->glow[2] > 0.05f)
		step = 0.0f;
	shade (o, p->albedo, step, lab);
	if (p->glow[0] > 0.0f || p->glow[1] > 0.0f || p->glow[2] > 0.0f)
	{
		gfloat most;
		gint   c;

		_lrg_baker_from_oklab (lab, linear);
		for (c = 0; c < 3; c++)
			linear[c] = MAX (linear[c], 0.0f) + p->glow[c];
		/* keep the hue of what is brighter than white */
		most = MAX (linear[0], MAX (linear[1], linear[2]));
		if (most > 1.0f)
			for (c = 0; c < 3; c++)
				linear[c] /= most;
		_lrg_baker_to_oklab (linear, lab);
	}
}

/* a line's colour over a colour: its own dark shade or the outline's */
static void
line_color (const BakerOptions *o,
            gfloat              tint,
            gfloat              darkness,
            const gfloat       *under,
            gfloat             *lab)
{
	guint8 rgb[3];
	gfloat flat[3];
	gint   c;

	rgb[0] = o->outline_color.r;
	rgb[1] = o->outline_color.g;
	rgb[2] = o->outline_color.b;
	byte_to_lab (rgb, flat);
	for (c = 0; c < 3; c++)
	{
		gfloat own = under[c] * (c == 0 ? darkness : 0.85f);

		lab[c] = flat[c] + (own - flat[c]) * tint;
	}
	lab[2] += -0.02f * o->hue_shift * tint;
}

void
_lrg_baker_finish (const BakerCamera *camera,
                   BakerPx           *px,
                   BakerRgba         *out)
{
	const BakerOptions *o = camera->options;
	gsize               n = (gsize) camera->width * (gsize) camera->height;
	g_autofree gfloat  *labs = g_new0 (gfloat, n * 3);
	g_autofree guint8  *source = g_new0 (guint8, n);     /* outline: 1 + side it came from */
	gsize               i;
	gint                x;
	gint                y;
	gint                k;

	find_edges (camera, px);
	for (i = 0; i < n; i++)
		if (px[i].flags & BAKER_PX_FILLED)
			pixel_color (camera, &px[i], labs + i * 3);

	/* the silhouette, from the pixels as they are */
	for (y = 0; o->outline != LRG_PIXEL_OUTLINE_NONE && y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			gboolean filled;

			i = (gsize) y * (gsize) camera->width + (gsize) x;
			filled = (px[i].flags & BAKER_PX_FILLED) != 0;
			if (filled != _lrg_baker_outline_is_inner (o))
				continue;
			for (k = 0; k < 4 && source[i] == 0; k++)
			{
				const BakerPx *q = neighbour (camera, px, x, y, k);

				if (((q != NULL && (q->flags & BAKER_PX_FILLED)) ? 1 : 0) != (filled ? 1 : 0))
					source[i] = (guint8) (1 + k);
			}
		}
	}
	for (y = 0; y < camera->height; y++)
	{
		for (x = 0; x < camera->width; x++)
		{
			BakerPx *p = &px[y * camera->width + x];
			gfloat   lab[3];
			gfloat   linear[3];

			i = (gsize) y * (gsize) camera->width + (gsize) x;
			memset (&out[i], 0, sizeof out[i]);
			if (source[i] == 0 && !(p->flags & BAKER_PX_FILLED))
				continue;
			if (source[i] == 0)
			{
				memcpy (lab, labs + i * 3, sizeof lab);
				if (p->flags & BAKER_PX_EDGE)
				{
					gfloat line[3];

					line_color (o, o->outline_tint, EDGE_SHADE, lab, line);
					memcpy (lab, line, sizeof lab);
				}
			}
			else if (_lrg_baker_outline_is_inner (o))
			{
				line_color (o, _lrg_baker_outline_tint (o), OUTLINE_SHADE, labs + i * 3, lab);
				p->flags |= BAKER_PX_OUTLINE;
			}
			else
			{
				const BakerPx *q;

				k = source[i] - 1;
				q = &px[(y + side_y[k]) * camera->width + x + side_x[k]];
				line_color (o, _lrg_baker_outline_tint (o), OUTLINE_SHADE, labs + (gsize) (q - px) * 3, lab);
				/* lit sprites: the line is the turn of the surface away from
				 * the viewer */
				p->normal[0] = q->normal[0] - (gfloat) side_x[k];
				p->normal[1] = q->normal[1] + (gfloat) side_y[k];
				p->normal[2] = MAX (q->normal[2], 0.2f);
				normalize3 (p->normal);
				p->flags |= BAKER_PX_OUTLINE;
			}
			_lrg_baker_from_oklab (lab, linear);
			out[i].r = to_byte (linear[0]);
			out[i].g = to_byte (linear[1]);
			out[i].b = to_byte (linear[2]);
			out[i].a = 255;
		}
	}
	/* a flat outline is exactly the colour asked for */
	for (i = 0; i < n; i++)
	{
		if ((px[i].flags & BAKER_PX_OUTLINE) && _lrg_baker_outline_tint (o) <= 0.0f)
		{
			out[i].r = o->outline_color.r;
			out[i].g = o->outline_color.g;
			out[i].b = o->outline_color.b;
		}
	}
}

/* ==========================================================================
 * Palette
 * ========================================================================== */

typedef struct
{
	guint32 rgb;
	guint   count;
	gfloat  lab[3];
	gfloat  nearest;      /* squared distance to the palette so far */
	guint   entry;
} Swatch;

static gint
compare_swatches (gconstpointer a,
                  gconstpointer b)
{
	guint32 x = ((const Swatch *) a)->rgb;
	guint32 y = ((const Swatch *) b)->rgb;

	return x < y ? -1 : x > y;
}

static void
unpack (guint32  rgb,
        guint8  *out)
{
	out[0] = (guint8) (rgb >> 16);
	out[1] = (guint8) (rgb >> 8);
	out[2] = (guint8) rgb;
}

/* every colour in use, sorted, so that the result does not depend on hashing */
static GArray *
count_colors (const BakerRgba *pixels,
              gsize            n_pixels)
{
	g_autoptr(GHashTable) counts = g_hash_table_new (NULL, NULL);
	GArray               *swatches = g_array_new (FALSE, TRUE, sizeof (Swatch));
	GHashTableIter        iter;
	gpointer              key;
	gpointer              value;
	gsize                 i;

	for (i = 0; i < n_pixels; i++)
	{
		guint32 rgb = ((guint32) pixels[i].r << 16) | ((guint32) pixels[i].g << 8) | pixels[i].b;

		if (pixels[i].a == 0)
			continue;
		value = g_hash_table_lookup (counts, GUINT_TO_POINTER (rgb));
		g_hash_table_insert (counts, GUINT_TO_POINTER (rgb), GUINT_TO_POINTER (GPOINTER_TO_UINT (value) + 1));
	}
	g_hash_table_iter_init (&iter, counts);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		Swatch s;
		guint8 rgb[3];

		memset (&s, 0, sizeof s);
		s.rgb = GPOINTER_TO_UINT (key);
		s.count = GPOINTER_TO_UINT (value);
		s.nearest = G_MAXFLOAT;
		unpack (s.rgb, rgb);
		byte_to_lab (rgb, s.lab);
		g_array_append_val (swatches, s);
	}
	g_array_sort (swatches, compare_swatches);
	return swatches;
}

static void
note_entry (GArray       *swatches,
            const gfloat *lab,
            guint         entry)
{
	guint i;

	for (i = 0; i < swatches->len; i++)
	{
		Swatch *s = &g_array_index (swatches, Swatch, i);
		gfloat  d = distance2 (s->lab, lab);

		if (d < s->nearest)
		{
			s->nearest = d;
			s->entry = entry;
		}
	}
}

GByteArray *
_lrg_baker_extract_palette (const BakerRgba *pixels,
                            gsize            n_pixels,
                            guint            n_colors,
                            const guint8    *fixed,
                            guint            n_fixed,
                            GCancellable    *cancellable)
{
	g_autoptr(GArray)    swatches = count_colors (pixels, n_pixels);
	g_autoptr(GByteArray) palette = g_byte_array_new ();
	g_autofree gfloat   *centres = NULL;
	guint                n = 0;
	guint                round;
	guint                i;
	guint                e;

	n_colors = MAX (n_colors, n_fixed);
	centres = g_new0 (gfloat, (gsize) MAX (n_colors, 1) * 3);
	for (n = 0; n < n_fixed; n++)
	{
		byte_to_lab (fixed + (gsize) n * 3, centres + (gsize) n * 3);
		note_entry (swatches, centres + (gsize) n * 3, n);
	}

	/* The colours that are badly served so far come next; being common helps
	 * less than being different, so that eyes and buckles get their own. */
	while (n < n_colors)
	{
		gfloat most = 0.0f;
		guint  best = G_MAXUINT;

		if (g_cancellable_is_cancelled (cancellable))
			return NULL;
		for (i = 0; i < swatches->len; i++)
		{
			const Swatch *s = &g_array_index (swatches, Swatch, i);
			gfloat        need = MIN (s->nearest, 1.0f) * powf ((gfloat) s->count, 0.4f);

			if (need > most && s->nearest > ENTRY_DISTANCE * ENTRY_DISTANCE)
			{
				most = need;
				best = i;
			}
		}
		if (best == G_MAXUINT || most <= 1e-7f)
			break;
		memcpy (centres + (gsize) n * 3, g_array_index (swatches, Swatch, best).lab, 3 * sizeof (gfloat));
		note_entry (swatches, centres + (gsize) n * 3, n);
		n++;
	}

	/* settle the centres */
	for (round = 0; round < 12; round++)
	{
		g_autofree gdouble *sums = g_new0 (gdouble, (gsize) MAX (n, 1) * 4);

		for (i = 0; i < swatches->len; i++)
		{
			const Swatch *s = &g_array_index (swatches, Swatch, i);
			gdouble       w = pow (s->count, 0.7);
			gint          c;

			for (c = 0; c < 3; c++)
				sums[(gsize) s->entry * 4 + (gsize) c] += w * s->lab[c];
			sums[(gsize) s->entry * 4 + 3] += w;
		}
		for (e = n_fixed; e < n; e++)
		{
			gint c;

			for (c = 0; c < 3 && sums[(gsize) e * 4 + 3] > 0.0; c++)
				centres[(gsize) e * 3 + (gsize) c] = (gfloat) (sums[(gsize) e * 4 + (gsize) c]
				                                               / sums[(gsize) e * 4 + 3]);
		}
		for (i = 0; i < swatches->len; i++)
			g_array_index (swatches, Swatch, i).nearest = G_MAXFLOAT;
		for (e = 0; e < n; e++)
			note_entry (swatches, centres + (gsize) e * 3, e);
		if (g_cancellable_is_cancelled (cancellable))
			return NULL;
	}

	for (e = 0; e < n; e++)
	{
		guint8 rgb[3];
		gfloat linear[3];
		gint   c;

		_lrg_baker_from_oklab (centres + (gsize) e * 3, linear);
		for (c = 0; c < 3; c++)
			rgb[c] = to_byte (linear[c]);
		g_byte_array_append (palette, e < n_fixed ? fixed + (gsize) e * 3 : rgb, 3);
	}
	return g_steal_pointer (&palette);
}

void
_lrg_baker_apply_palette (BakerRgba    *pixels,
                          gsize         n_pixels,
                          const guint8 *palette,
                          guint         n_colors)
{
	g_autoptr(GArray)     swatches = count_colors (pixels, n_pixels);
	g_autoptr(GHashTable) map = g_hash_table_new (NULL, NULL);
	guint                 e;
	gsize                 i;

	for (e = 0; e < n_colors; e++)
	{
		gfloat lab[3];

		byte_to_lab (palette + (gsize) e * 3, lab);
		note_entry (swatches, lab, e);
	}
	for (e = 0; e < swatches->len; e++)
	{
		const Swatch *s = &g_array_index (swatches, Swatch, e);

		g_hash_table_insert (map, GUINT_TO_POINTER (s->rgb), GUINT_TO_POINTER (s->entry));
	}
	for (i = 0; i < n_pixels; i++)
	{
		guint32 rgb = ((guint32) pixels[i].r << 16) | ((guint32) pixels[i].g << 8) | pixels[i].b;

		if (pixels[i].a == 0)
			continue;
		e = GPOINTER_TO_UINT (g_hash_table_lookup (map, GUINT_TO_POINTER (rgb)));
		pixels[i].r = palette[(gsize) e * 3];
		pixels[i].g = palette[(gsize) e * 3 + 1];
		pixels[i].b = palette[(gsize) e * 3 + 2];
	}
}

void
_lrg_baker_clean_colors (const BakerCamera *camera,
                         const BakerPx     *px,
                         BakerRgba         *pixels)
{
	gsize                  n = (gsize) camera->width * (gsize) camera->height;
	g_autofree BakerRgba  *in = g_memdup2 (pixels, n * sizeof (BakerRgba));
	gint                   x;
	gint                   y;

	for (y = 1; y + 1 < camera->height; y++)
	{
		for (x = 1; x + 1 < camera->width; x++)
		{
			gint             at = y * camera->width + x;
			const BakerRgba *around[4];
			const BakerRgba *common;
			gint             votes[4];
			gint             n_around = 0;
			gboolean         alone = TRUE;
			gint             k;
			gfloat           a[3];
			gfloat           b[3];

			if ((px[at].flags & (BAKER_PX_FILLED | BAKER_PX_EDGE | BAKER_PX_OUTLINE)) != BAKER_PX_FILLED)
				continue;
			for (k = 0; k < 4 && alone; k++)
			{
				gint             to = at + side_y[k] * camera->width + side_x[k];
				const BakerRgba *q = &in[to];

				if (memcmp (q, &in[at], sizeof *q) == 0)
					alone = FALSE;
				else if (px[to].object == px[at].object && q->a > 0)
				{
					around[n_around] = q;
					votes[n_around++] = ((gint) q->r << 16) | ((gint) q->g << 8) | (gint) q->b;
				}
			}
			k = alone ? most_votes (votes, n_around, 3) : -1;
			if (k < 0)
				continue;
			common = around[k];
			/* noise is close to what surrounds it, a detail is not */
			byte_to_lab (&in[at].r, a);
			byte_to_lab (&common->r, b);
			if (distance2 (a, b) < 0.09f * 0.09f)
				pixels[at] = *common;
		}
	}
}
