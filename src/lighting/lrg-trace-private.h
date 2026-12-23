/* lrg-trace-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private: what the CPU ray tracers (LrgLightmapBaker, LrgPathTracer)
 * share: small vector math, the counter-based random numbers, sampling
 * helpers and the parameters of a mesh renderer's built-in shape.
 */

#pragma once

#include <math.h>
#include <glib.h>

#include "../world3d/components/lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

#define BAKE_PI          (3.14159265358979323846f)

/* --- small vector math --------------------------------------------------- */

static inline gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	gfloat x = a[1] * b[2] - a[2] * b[1];
	gfloat y = a[2] * b[0] - a[0] * b[2];
	gfloat z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static inline gfloat
normalize3 (gfloat *v)
{
	gfloat len = sqrtf (dot3 (v, v));

	if (len > 1e-30f)
	{
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
	return len;
}

static inline gfloat
to_linear (gfloat c)
{
	return c > 0.0f ? powf (c, 2.2f) : 0.0f;
}

static inline gfloat
luminance (const gfloat *c)
{
	return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

/* A small counter-based generator: state hashed per texel / probe. */
typedef struct
{
	guint32 state;
} Rng;

static inline guint32
hash32 (guint32 x)
{
	/* lowbias32 (Chris Wellons) */
	x ^= x >> 16;
	x *= 0x7feb352dU;
	x ^= x >> 15;
	x *= 0x846ca68bU;
	x ^= x >> 16;
	return x;
}

static inline void
rng_seed (Rng     *r,
          guint32  seed,
          guint32  stream,
          guint32  index)
{
	r->state = hash32 (seed * 0x9e3779b9U ^ hash32 (stream * 0x85ebca6bU ^ hash32 (index + 0x632be5abU)));
}

static inline gfloat
rng_next (Rng *r)
{
	r->state = r->state * 747796405U + 2891336453U;
	return (gfloat)(hash32 (r->state) >> 8) * (1.0f / 16777216.0f);
}

/* orthonormal basis around a unit normal (Duff et al. 2017) */
static inline void
onb (const gfloat *n,
     gfloat       *t,
     gfloat       *b)
{
	gfloat sign = n[2] >= 0.0f ? 1.0f : -1.0f;
	gfloat a = -1.0f / (sign + n[2]);
	gfloat bb = n[0] * n[1] * a;

	t[0] = 1.0f + sign * n[0] * n[0] * a;
	t[1] = sign * bb;
	t[2] = -sign * n[0];
	b[0] = bb;
	b[1] = sign + n[1] * n[1] * a;
	b[2] = -n[1];
}

/* cosine-weighted direction around @n from two uniforms */
static inline void
cosine_dir (const gfloat *n,
            gfloat        u1,
            gfloat        u2,
            gfloat       *out)
{
	gfloat t[3];
	gfloat b[3];
	gfloat r = sqrtf (u1);
	gfloat phi = 2.0f * BAKE_PI * u2;
	gfloat x = r * cosf (phi);
	gfloat y = r * sinf (phi);
	gfloat z = sqrtf (MAX (0.0f, 1.0f - u1));
	gint   k;

	onb (n, t, b);
	for (k = 0; k < 3; k++)
		out[k] = t[k] * x + b[k] * y + n[k] * z;
}

/* The item parameters LrgMeshRendererComponent submits for a primitive
 * (4 floats). */
G_GNUC_INTERNAL
void _lrg_trace_primitive_params (LrgMeshRendererComponent *mr,
                                  LrgPrimitiveType          prim,
                                  gfloat                   *params);

G_END_DECLS
