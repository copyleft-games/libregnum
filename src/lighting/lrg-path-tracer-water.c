/* lrg-path-tracer-water.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracerWater: the description of a body of water and its wave
 * table.
 *
 * Summing dozens of waves at every step of every ray would be slow, so the
 * waves are summed once into a table of heights and slopes.  Bounded water
 * has a table of its rectangle.  Endless water repeats a square tile; for
 * that each wave vector is moved to the nearest one that fits the tile a
 * whole number of times.  Gerstner waves also move points sideways: they
 * are summed over the undisplaced grid first and the height above a place
 * is then found by a few fixed-point steps.  Ripples do not repeat and are
 * added when the table is read.  So are the waves of endless water that are
 * too long for its tile, and all waves of water so wide that a table has no
 * room for the shortest: they are summed at every step after all, four at a
 * time.
 *
 * A ray meets the height field by sphere tracing: the steepest slope
 * bounds how fast the gap to the surface can close.  Once the slope at
 * hand says that the surface is less than a fraction of a wave away, the
 * ray steps there at once; and where the ray moves away from the surface
 * the sharpest bend says how far it is safe.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-private.h"

#define WATER_TWO_PI     (6.28318530717958647692)
#define WATER_MIN_CELLS  (32u)
#define WATER_MAX_CELLS  (2048u)
#define WATER_WAVE_CELLS (10.0f)     /* the least for a wave to look right */

typedef struct
{
	LrgWaterWave w;
	gfloat       phase;
} WaterWave;

struct _LrgPathTracerWater
{
	GObject   parent_instance;

	gfloat    level;
	gfloat    bounds[4];
	gboolean  bounded;
	gfloat    ior;
	gfloat    time;
	gfloat    tile_size;

	gfloat    color[3];
	gfloat    distance;
	gfloat    deep[3];
	gfloat    floor_depth;
	gfloat    floor_color[3];

	GArray   *waves;      /* WaterWave */
	GArray   *ripples;    /* PtRipple */

	PtWater  *cache;      /* the prepared surface, NULL after a change */
	guint     changes;
	PtDetail  detail;     /* set by the reader of worlds */
	guint32   layers;
};

G_DEFINE_FINAL_TYPE (LrgPathTracerWater, lrg_path_tracer_water, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_LEVEL,
	PROP_IOR,
	PROP_TIME,
	PROP_TILE_SIZE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The prepared surface
 * ========================================================================== */

PtWater *
_lrg_pt_water_ref (PtWater *w)
{
	g_atomic_int_inc (&w->ref_count);
	return w;
}

void
_lrg_pt_water_unref (PtWater *w)
{
	if (w == NULL || !g_atomic_int_dec_and_test (&w->ref_count))
		return;
	g_free (w->table);
	g_free (w->runs);
	g_free (w->ripples);
	_lrg_pt_texture_unref (w->detail.map);
	g_free (w);
}

/* --- the ripples of the shaders ------------------------------------------- */

/* The picture every LrgWaterSurface uses, made once (it takes a while). */
static PtTexture *
ripple_map (void)
{
	static gsize made = 0;

	if (g_once_init_enter (&made))
	{
		g_autoptr(GrlImage) image = lrg_water_surface_new_ripple_image (256, 1);
		gsize               n = 0;
		const guint8       *px = image != NULL ? grl_image_get_pixels (image, &n) : NULL;
		PtTexture          *map = g_new0 (PtTexture, 1);

		map->ref_count = 1;
		if (px != NULL && n >= 256u * 256u * 4u)
		{
			map->w = map->h = 256;
			map->rgba = g_memdup2 (px, 256u * 256u * 4u);
		}
		g_once_init_leave (&made, (gsize)map);
	}
	return (PtTexture *)made;
}

void
_lrg_pt_detail_init (PtDetail        *d,
                     LrgWaterSurface *surface,
                     gfloat           time)
{
	gfloat size = 1.0f;

	memset (d, 0, sizeof *d);
	d->on = TRUE;
	d->time = time;
	lrg_water_surface_get_ripples (surface, &d->strength, &size, &d->speed);
	d->inv_size = 1.0f / MAX (size, 1e-3f);
	if (d->strength > 0.0f && ripple_map ()->rgba != NULL)
	{
		d->map = ripple_map ();
		g_atomic_int_inc (&d->map->ref_count);
	}
}

/* The slopes the fragment shader of LrgWaterSurface adds to its normal. */
void
_lrg_pt_detail_slopes (const PtDetail *d,
                       gfloat          x,
                       gfloat          z,
                       gfloat         *out)
{
	out[0] = out[1] = 0.0f;
	if (!d->on)
		return;
	if (d->strength > 0.0f && d->map != NULL)
	{
		gfloat k = d->strength * 0.7f;
		gfloat t = d->speed * d->time;
		gfloat s2 = d->inv_size * 2.17f;
		gfloat a[4];
		gfloat b[4];

		_lrg_pt_tex_sample (d->map, x * d->inv_size + 0.83f * t, z * d->inv_size + 0.56f * t, FALSE, a);
		_lrg_pt_tex_sample (d->map, (0.8f * x - 0.6f * z) * s2 - 0.47f * 1.7f * t,
		                    (0.6f * x + 0.8f * z) * s2 - 0.88f * 1.7f * t, FALSE, b);
		a[0] = a[0] * 2.0f - 1.0f;
		a[1] = a[1] * 2.0f - 1.0f;
		b[0] = b[0] * 2.0f - 1.0f;
		b[1] = b[1] * 2.0f - 1.0f;
		/* the shader's normal falls by the slope, so the slope is its opposite */
		out[0] = k * (a[0] + 0.8f * b[0] + 0.6f * b[1]);
		out[1] = k * (a[1] + 0.8f * b[1] - 0.6f * b[0]);
		return;
	}
	{
		gfloat r1x = x * 1.7f + d->time * 0.31f;
		gfloat r1y = z * 1.7f + d->time * 0.17f;
		gfloat r2x = x * 2.9f - d->time * 0.23f;
		gfloat r2y = z * 2.9f + d->time * 0.29f;

		out[0] = -0.06f * cosf (r1x + sinf (r1y));
		out[1] = -0.06f * cosf (r2y + sinf (r2x));
	}
}

/* vnoise() of the water shaders. */
static inline gfloat
foam_hash (gfloat x,
           gfloat y)
{
	gfloat a = x * 0.1031f - floorf (x * 0.1031f);
	gfloat b = y * 0.1031f - floorf (y * 0.1031f);
	gfloat c = a;
	gfloat s = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
	gfloat v;

	a += s;
	b += s;
	c += s;
	v = (a + b) * c;
	return v - floorf (v);
}

static gfloat
foam_noise (gfloat x,
            gfloat y)
{
	gfloat ix = floorf (x);
	gfloat iy = floorf (y);
	gfloat fx = x - ix;
	gfloat fy = y - iy;
	gfloat a = foam_hash (ix, iy);
	gfloat b = foam_hash (ix + 1.0f, iy);
	gfloat c = foam_hash (ix, iy + 1.0f);
	gfloat d = foam_hash (ix + 1.0f, iy + 1.0f);

	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	return (a + (b - a) * fx) * (1.0f - fy) + (c + (d - c) * fx) * fy;
}

static inline gfloat
foam_step (gfloat a,
           gfloat b,
           gfloat x)
{
	x = CLAMP ((x - a) / (b - a), 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

gfloat
_lrg_pt_detail_foam (const PtDetail *d,
                     gfloat          x,
                     gfloat          z,
                     gfloat          shore,
                     gfloat          crest)
{
	gfloat grain;
	gfloat foam;

	if (!d->on)
		return 0.0f;
	grain = foam_noise (x * 1.3f + d->time * 0.21f, z * 1.3f - d->time * 0.13f);
	foam = foam_step (0.35f, 0.95f, shore + 0.45f * (grain - 0.5f) + 0.12f * sinf (d->time * 1.3f + x * 0.7f));
	foam = MAX (foam, foam_step (0.75f, 1.0f, crest) * foam_step (0.4f, 0.9f, grain));
	return foam * 0.85f;
}

void
_lrg_pt_water_set_detail (LrgPathTracerWater *self,
                          const PtDetail     *detail)
{
	if (detail->map != NULL)
		g_atomic_int_inc (&detail->map->ref_count);
	_lrg_pt_texture_unref (self->detail.map);
	self->detail = *detail;
	self->changes++;
	g_clear_pointer (&self->cache, _lrg_pt_water_unref);
}

void
_lrg_pt_water_set_layers (LrgPathTracerWater *self,
                          guint32             layers)
{
	self->layers = layers;
	self->changes++;
	g_clear_pointer (&self->cache, _lrg_pt_water_unref);
}

guint32
_lrg_pt_water_get_layers (LrgPathTracerWater *self)
{
	return self->layers;
}

/* Bilinear lookup of @n floats per cell at table coordinates. */
static inline void
table_lookup (const gfloat *table,
              gint          nx,
              gint          nz,
              gboolean      wrap,
              gint          n,
              gfloat        fx,
              gfloat        fz,
              gfloat       *out)
{
	gfloat x0 = floorf (fx);
	gfloat z0 = floorf (fz);
	gfloat tx = fx - x0;
	gfloat tz = fz - z0;
	gint   i0;
	gint   i1;
	gint   j0;
	gint   j1;
	gint   k;

	if (wrap)
	{
		x0 -= floorf (x0 / (gfloat)nx) * (gfloat)nx;
		z0 -= floorf (z0 / (gfloat)nz) * (gfloat)nz;
		i0 = CLAMP ((gint)x0, 0, nx - 1);
		j0 = CLAMP ((gint)z0, 0, nz - 1);
		i1 = i0 + 1 == nx ? 0 : i0 + 1;
		j1 = j0 + 1 == nz ? 0 : j0 + 1;
	}
	else
	{
		i0 = (gint)CLAMP (x0, 0.0f, (gfloat)(nx - 1));
		j0 = (gint)CLAMP (z0, 0.0f, (gfloat)(nz - 1));
		i1 = MIN (i0 + 1, nx - 1);
		j1 = MIN (j0 + 1, nz - 1);
	}
	for (k = 0; k < n; k++)
	{
		gfloat a = table[((gsize)j0 * (gsize)nx + (gsize)i0) * (gsize)n + (gsize)k];
		gfloat b = table[((gsize)j0 * (gsize)nx + (gsize)i1) * (gsize)n + (gsize)k];
		gfloat c = table[((gsize)j1 * (gsize)nx + (gsize)i0) * (gsize)n + (gsize)k];
		gfloat d = table[((gsize)j1 * (gsize)nx + (gsize)i1) * (gsize)n + (gsize)k];

		out[k] = (a + (b - a) * tx) * (1.0f - tz) + (c + (d - c) * tx) * tz;
	}
}

/* What the waves of a surface add up to at one undisplaced point: height,
 * slopes, pull, and the change of the pull (xx, xz, zz). */
enum
{
	SUM_HEIGHT,
	SUM_SLOPE_X,
	SUM_SLOPE_Z,
	SUM_PULL_X,
	SUM_PULL_Z,
	SUM_BEND_XX,
	SUM_BEND_XZ,
	SUM_BEND_ZZ,
	N_SUMS
};

/* sin (2 pi @t) for @t from -1/4 to 1/4 */
static inline PtFour
sine_turn (PtFour t)
{
	PtFour q = t * t;

	return t * (6.28318531f + q * (-41.3417023f + q * (81.6052493f + q * (-76.7058598f
	       + q * (42.0586940f - q * 15.0946426f)))));
}

static inline PtFour
whole (PtFour t)
{
	return __builtin_convertvector (__builtin_convertvector (t, PtFourI), PtFour);
}

static inline gfloat
sum4 (PtFour v)
{
	return (v[0] + v[1]) + (v[2] + v[3]);
}

/* Sums the waves of @w's runs at (@x, @z). */
static void
sum_runs (const PtWater *w,
          gfloat         x,
          gfloat         z,
          gfloat        *out)
{
	const PtFourI size_bits = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff };
	PtFour        part[N_SUMS];
	guint         r;
	gint          k;

	memset (part, 0, sizeof part);
	for (r = 0; r < w->n_runs; r++)
	{
		const PtWaveRun *run = &w->runs[r];
		PtFour           t = run->x * x + run->z * z + run->p;
		PtFour           a;
		PtFour           s;
		PtFour           c;

		/* the turn from -1/2 to 1/2 */
		t -= whole (t);
		t -= whole (t * 2.0f);
		/* folded where the sine turns back; it has the sign of the turn */
		a = 0.25f - (PtFour)((PtFourI)t & size_bits);
		s = sine_turn (0.25f - (PtFour)((PtFourI)a & size_bits));
		s = (PtFour)((PtFourI)s ^ ((PtFourI)t & ~size_bits));
		c = sine_turn (a);
		part[SUM_HEIGHT] += run->height * s;
		part[SUM_SLOPE_X] += run->slope_x * c;
		part[SUM_SLOPE_Z] += run->slope_z * c;
		if (!w->pulled)
			continue;
		part[SUM_PULL_X] += run->pull_x * c;
		part[SUM_PULL_Z] += run->pull_z * c;
		part[SUM_BEND_XX] -= run->bend_xx * s;
		part[SUM_BEND_XZ] -= run->bend_xz * s;
		part[SUM_BEND_ZZ] -= run->bend_zz * s;
	}
	for (k = 0; k < N_SUMS; k++)
		out[k] = sum4 (part[k]);
}

/* Height and slopes of the summed waves above the place (@x, @z), and in
 * @from the point that they pull there. */
static void
exact_height (const PtWater *w,
              gfloat         x,
              gfloat         z,
              gfloat        *out,
              gfloat        *from)
{
	gfloat sum[N_SUMS];
	gfloat at_x = x;
	gfloat at_z = z;
	gfloat ny = 1.0f;
	gint   i;

	sum_runs (w, x, z, sum);
	/* the point that is pulled to this place (Newton) */
	for (i = 0; i < 8 && w->pulled; i++)
	{
		gfloat fx = at_x + sum[SUM_PULL_X] - x;
		gfloat fz = at_z + sum[SUM_PULL_Z] - z;
		gfloat a = 1.0f + sum[SUM_BEND_XX];
		gfloat b = sum[SUM_BEND_XZ];
		gfloat c = 1.0f + sum[SUM_BEND_ZZ];
		gfloat det = a * c - b * b;

		if (fabsf (fx) + fabsf (fz) <= w->near)
			break;
		/* where waves nearly roll over, a plain step */
		if (det < 0.1f)
		{
			at_x -= 0.5f * fx;
			at_z -= 0.5f * fz;
		}
		else
		{
			at_x -= (c * fx - b * fz) / det;
			at_z -= (a * fz - b * fx) / det;
		}
		sum_runs (w, at_x, at_z, sum);
	}
	if (w->pulled)
		ny = MAX (1.0f + sum[SUM_BEND_XX] + sum[SUM_BEND_ZZ], 0.05f);
	out[0] = sum[SUM_HEIGHT];
	out[1] = sum[SUM_SLOPE_X] / ny;
	out[2] = sum[SUM_SLOPE_Z] / ny;
	from[0] = at_x;
	from[1] = at_z;
}

/* Height above the level and its slopes along X and Z. */
static inline void
water_height (const PtWater *w,
              gfloat         x,
              gfloat         z,
              gfloat        *out)
{
	guint i;

	out[0] = out[1] = out[2] = 0.0f;
	if (w->n_runs > 0)
	{
		gfloat from[2];

		exact_height (w, x, z, out, from);
		/* a swell carries the short waves of the table along */
		if (w->table != NULL)
		{
			gfloat fine[3];

			table_lookup (w->table, w->nx, w->nz, !w->bounded, 3, (from[0] - w->origin[0]) * w->scale[0],
			              (from[1] - w->origin[1]) * w->scale[1], fine);
			out[0] += fine[0];
			out[1] += fine[1];
			out[2] += fine[2];
		}
	}
	else if (w->table != NULL)
		table_lookup (w->table, w->nx, w->nz, !w->bounded, 3, (x - w->origin[0]) * w->scale[0],
		              (z - w->origin[1]) * w->scale[1], out);
	for (i = 0; i < w->n_ripples; i++)
	{
		const PtRipple *r = &w->ripples[i];
		gfloat          dx = x - r->x;
		gfloat          dz = z - r->z;
		gfloat          d = sqrtf (dx * dx + dz * dz);
		gfloat          q = d - r->radius;
		gfloat          rise;
		gfloat          e;
		gfloat          s;
		gfloat          c;
		gfloat          slope;

		/* the rings start softly a quarter wave inside the radius */
		if (d < 1e-6f || q < -0.25f * r->wavelength || q > 12.0f * r->fade)
			continue;
		rise = q < 0.0f ? 1.0f + q / (0.25f * r->wavelength) : 1.0f;
		e = r->amplitude * expf (-MAX (q, 0.0f) / r->fade);
		s = sinf (r->k * q);
		c = cosf (r->k * q);
		out[0] += e * rise * s;
		slope = e * rise * r->k * c;
		if (q < 0.0f)
			slope += e * s / (0.25f * r->wavelength);
		else
			slope -= e * s / r->fade;
		out[1] += slope * dx / d;
		out[2] += slope * dz / d;
	}
}

/* The waves longer than @above themselves, for exact_height(). */
static void
build_runs (LrgPathTracerWater *self,
            PtWater            *w,
            gfloat              above,
            gfloat              shortest,
            gfloat              longest)
{
	enum { PROBES = 4096 };
	gfloat high = 0.0f;
	gfloat steep = 0.0f;
	guint  n = 0;
	guint  k;

	w->runs = g_new0 (PtWaveRun, self->waves->len / 4u + 1u);
	for (k = 0; k < self->waves->len; k++)
	{
		const WaterWave *ww = &g_array_index (self->waves, WaterWave, k);
		PtWaveRun       *run = &w->runs[n / 4u];
		guint            i = n % 4u;
		gdouble          kk;
		gdouble          turns;
		gfloat           qa;

		if (ww->w.amplitude <= 0.0f || ww->w.wavelength <= above)
			continue;
		kk = WATER_TWO_PI / (gdouble)ww->w.wavelength;
		turns = ((gdouble)ww->phase - (gdouble)ww->w.speed * kk * (gdouble)self->time) / WATER_TWO_PI;
		qa = ww->w.steepness / (gfloat)(kk * (gdouble)self->waves->len);
		run->x[i] = ww->w.direction[0] / ww->w.wavelength;
		run->z[i] = ww->w.direction[1] / ww->w.wavelength;
		run->p[i] = (gfloat)(turns - floor (turns));
		run->height[i] = ww->w.amplitude;
		run->slope_x[i] = ww->w.direction[0] * (gfloat)kk * ww->w.amplitude;
		run->slope_z[i] = ww->w.direction[1] * (gfloat)kk * ww->w.amplitude;
		run->pull_x[i] = qa * ww->w.direction[0];
		run->pull_z[i] = qa * ww->w.direction[1];
		run->bend_xx[i] = run->pull_x[i] * ww->w.direction[0] * (gfloat)kk;
		run->bend_xz[i] = run->pull_x[i] * ww->w.direction[1] * (gfloat)kk;
		run->bend_zz[i] = run->pull_z[i] * ww->w.direction[1] * (gfloat)kk;
		w->pulled |= qa > 0.0f;
		w->amplitude += ww->w.amplitude;
		n++;
	}
	w->n_runs = (n + 3u) / 4u;
	w->near = 1e-4f * shortest;

	/* many waves are never all at their crests in one place: probes spread
	 * over many of the longest tell how high and steep it gets */
	for (k = 0; k < PROBES; k++)
	{
		gfloat  h[3];
		gfloat  from[2];
		gdouble u = (gdouble)k * 0.7548776662466927;
		gdouble v = (gdouble)k * 0.5698402909980532;

		exact_height (w, (gfloat)(u - floor (u)) * 64.0f * longest, (gfloat)(v - floor (v)) * 64.0f * longest, h, from);
		high = MAX (high, fabsf (h[0]));
		steep = MAX (steep, sqrtf (h[1] * h[1] + h[2] * h[2]));
	}
	w->amplitude = MIN (w->amplitude, high * 1.3f);
	w->slope = steep * 1.3f;
}

/* The table of the waves (nx * nz entries of height, slope x, slope z). */
static void
build_table (LrgPathTracerWater *self,
             PtWater            *w)
{
	g_autofree gfloat *sums = NULL;
	g_autofree gfloat *px = NULL;
	gfloat   shortest = G_MAXFLOAT;
	gfloat   longest = 0.0f;
	gfloat   above = G_MAXFLOAT;     /* longer waves are not in the table */
	gfloat   high = 0.0f;
	gfloat   lean = 0.0f;
	gfloat   pull = 0.0f;
	gboolean steep = FALSE;
	gfloat   size[2];
	gfloat   cell;
	gsize    n_cells;
	gsize    i;
	guint    k;
	gint     x;
	gint     z;

	for (k = 0; k < self->waves->len; k++)
	{
		const WaterWave *ww = &g_array_index (self->waves, WaterWave, k);

		if (ww->w.amplitude <= 0.0f)
			continue;
		shortest = MIN (shortest, ww->w.wavelength);
		longest = MAX (longest, ww->w.wavelength);
		if (ww->w.steepness > 0.0f)
		{
			steep = TRUE;
			/* Q A = steepness / (k n) */
			pull += ww->w.steepness * ww->w.wavelength / ((gfloat)WATER_TWO_PI * (gfloat)self->waves->len);
		}
	}
	if (shortest == G_MAXFLOAT)
		return;

	w->reach = shortest / 8.0f;

	/* 32 cells per wave of the shortest one, as far as the size allows */
	if (w->bounded)
	{
		gfloat margin = pull + shortest * 0.25f;

		w->origin[0] = self->bounds[0] - margin;
		w->origin[1] = self->bounds[1] - margin;
		size[0] = self->bounds[2] - self->bounds[0] + 2.0f * margin;
		size[1] = self->bounds[3] - self->bounds[1] + 2.0f * margin;
	}
	else
	{
		w->origin[0] = w->origin[1] = 0.0f;
		size[0] = size[1] = self->tile_size;
	}
	cell = shortest / 32.0f;
	/* a table with too few cells for the shortest wave would show waves that
	 * are not there, and a tile makes something else of a wave of its size */
	if (MAX (size[0], size[1]) / (gfloat)WATER_MAX_CELLS > shortest / WATER_WAVE_CELLS)
		above = 0.0f;
	else if (!w->bounded)
		above = 0.25f * self->tile_size;
	if (longest > above)
		build_runs (self, w, above, shortest, longest);
	if (shortest > above)
		return;
	w->nx = (gint)CLAMP ((gdouble)size[0] / cell + 1.0, WATER_MIN_CELLS, WATER_MAX_CELLS);
	w->nz = (gint)CLAMP ((gdouble)size[1] / cell + 1.0, WATER_MIN_CELLS, WATER_MAX_CELLS);
	/* a tile's last cell joins its first, a rectangle's last one is its edge */
	w->scale[0] = (gfloat)(w->bounded ? w->nx - 1 : w->nx) / size[0];
	w->scale[1] = (gfloat)(w->bounded ? w->nz - 1 : w->nz) / size[1];

	/* sums: height, pull x, pull z, normal x, normal z, normal y - 1 */
	n_cells = (gsize)w->nx * (gsize)w->nz;
	sums = g_new0 (gfloat, n_cells * 6u);
	px = g_new (gfloat, (gsize)w->nx * 2u);
	for (k = 0; k < self->waves->len; k++)
	{
		const WaterWave *ww = &g_array_index (self->waves, WaterWave, k);
		gdouble          kx;
		gdouble          kz;
		gdouble          kk;
		gdouble          phase;
		gfloat           amp = ww->w.amplitude;
		gfloat           qa;
		gfloat           dir[2];

		if (amp <= 0.0f || ww->w.wavelength > above)
			continue;
		kk = WATER_TWO_PI / (gdouble)ww->w.wavelength;
		kx = kk * (gdouble)ww->w.direction[0];
		kz = kk * (gdouble)ww->w.direction[1];
		phase = (gdouble)ww->phase - (gdouble)ww->w.speed * kk * (gdouble)self->time;
		if (!w->bounded)
		{
			gdouble unit = WATER_TWO_PI / (gdouble)self->tile_size;
			gdouble ix = floor (kx / unit + 0.5);
			gdouble iz = floor (kz / unit + 0.5);

			kx = ix * unit;
			kz = iz * unit;
			kk = sqrt (kx * kx + kz * kz);
		}
		dir[0] = (gfloat)(kx / kk);
		dir[1] = (gfloat)(kz / kk);
		qa = ww->w.steepness / (gfloat)(kk * (gdouble)self->waves->len);
		for (x = 0; x < w->nx; x++)
		{
			gdouble a = kx * ((gdouble)w->origin[0] + (gdouble)x / (gdouble)w->scale[0]) + phase;

			px[x * 2] = (gfloat)sin (a);
			px[x * 2 + 1] = (gfloat)cos (a);
		}
		for (z = 0; z < w->nz; z++)
		{
			gdouble a = kz * ((gdouble)w->origin[1] + (gdouble)z / (gdouble)w->scale[1]);
			gfloat  sz = (gfloat)sin (a);
			gfloat  cz = (gfloat)cos (a);
			gfloat *row = sums + (gsize)z * (gsize)w->nx * 6u;
			gfloat  ka = (gfloat)kk * amp;

			for (x = 0; x < w->nx; x++)
			{
				gfloat  s = px[x * 2] * cz + px[x * 2 + 1] * sz;
				gfloat  c = px[x * 2 + 1] * cz - px[x * 2] * sz;
				gfloat *o = row + (gsize)x * 6u;

				o[0] += amp * s;
				o[1] += qa * dir[0] * c;
				o[2] += qa * dir[1] * c;
				o[3] += dir[0] * ka * c;
				o[4] += dir[1] * ka * c;
				o[5] += qa * (gfloat)kk * s;
			}
		}
	}

	w->table = g_new (gfloat, n_cells * 3u);
	for (z = 0; z < w->nz; z++)
	{
		for (x = 0; x < w->nx; x++)
		{
			gfloat  at[6];
			gfloat  fx = (gfloat)x;
			gfloat  fz = (gfloat)z;
			gfloat *o = w->table + ((gsize)z * (gsize)w->nx + (gsize)x) * 3u;
			gfloat  ny;
			gint    it;

			memcpy (at, sums + ((gsize)z * (gsize)w->nx + (gsize)x) * 6u, sizeof at);
			for (it = 0; steep && it < 6; it++)
			{
				fx = (gfloat)x - at[1] * w->scale[0];
				fz = (gfloat)z - at[2] * w->scale[1];
				table_lookup (sums, w->nx, w->nz, !w->bounded, 6, fx, fz, at);
			}
			ny = MAX (1.0f - at[5], 0.05f);
			o[0] = at[0];
			o[1] = at[3] / ny;
			o[2] = at[4] / ny;
		}
	}
	for (i = 0; i < n_cells; i++)
	{
		const gfloat *o = w->table + i * 3u;

		high = MAX (high, fabsf (o[0]));
		lean = MAX (lean, sqrtf (o[1] * o[1] + o[2] * o[2]));
	}
	w->amplitude += high;
	w->slope += lean;
}

PtWater *
_lrg_pt_water_get (LrgPathTracerWater *self)
{
	PtWater *w;
	guint    i;
	gint     k;

	if (self->cache != NULL)
		return self->cache;
	w = g_new0 (PtWater, 1);
	w->ref_count = 1;
	w->layers = self->layers;
	w->level = self->level;
	w->bounded = self->bounded;
	memcpy (w->bounds, self->bounds, sizeof w->bounds);
	w->ior = self->ior;
	for (k = 0; k < 3; k++)
	{
		w->sigma[k] = self->distance > 0.0f
		              ? -logf (CLAMP (to_linear (self->color[k]), 1e-4f, 1.0f)) / self->distance : 0.0f;
		w->deep[k] = to_linear (self->deep[k]);
		w->floor_color[k] = to_linear (self->floor_color[k]);
	}
	w->floor_depth = self->floor_depth;
	w->detail = self->detail;
	if (w->detail.map != NULL)
		g_atomic_int_inc (&w->detail.map->ref_count);
	build_table (self, w);
	if (!(w->reach > 0.0f))
		w->reach = 1e6f;      /* flat */
	w->bend = 6.3f * w->slope / (8.0f * w->reach);
	w->n_ripples = self->ripples->len;
	w->ripples = g_memdup2 (self->ripples->data, MAX (self->ripples->len, 1u) * sizeof (PtRipple));
	for (i = 0; i < w->n_ripples; i++)
	{
		const PtRipple *r = &w->ripples[i];

		w->amplitude += r->amplitude;
		w->slope += r->amplitude * (r->k + MAX (1.0f / r->fade, 4.0f / r->wavelength));
	}
	/* bilinear cells are a little steeper than the slopes at their corners */
	w->slope = w->slope * 1.1f + 1e-4f;
	w->amplitude += 1e-4f;
	for (i = 0; i < w->n_ripples; i++)
	{
		const PtRipple *r = &w->ripples[i];

		w->reach = MIN (w->reach, r->wavelength / 8.0f);
		w->bend += r->amplitude * r->k * r->k * 2.0f;
	}
	w->bend += 1e-9f;
	self->cache = w;
	return w;
}

gfloat
_lrg_pt_water_foam (const PtWater *w,
                    gfloat         x,
                    gfloat         z)
{
	gfloat shore = 0.0f;
	gfloat crest = 0.0f;

	if (!w->detail.on)
		return 0.0f;
	if (w->bounded && w->detail.foam_width > 0.0f)
	{
		gfloat edge = MIN (MIN (x - w->bounds[0], w->bounds[2] - x), MIN (z - w->bounds[1], w->bounds[3] - z));

		shore = 1.0f - CLAMP (edge / w->detail.foam_width, 0.0f, 1.0f);
	}
	if ((w->table != NULL || w->n_runs > 0) && w->amplitude > 1e-3f)
	{
		gfloat h[3];

		water_height (w, x, z, h);
		crest = CLAMP (h[0] / w->amplitude, -1.0f, 1.0f);
	}
	return _lrg_pt_detail_foam (&w->detail, x, z, shore, crest);
}

gboolean
_lrg_pt_water_sides (const PtWater *w,
                     const gfloat  *o,
                     const gfloat  *d,
                     gfloat        *out_enter,
                     gfloat        *out_leave)
{
	gfloat t0 = -G_MAXFLOAT;
	gfloat t1 = G_MAXFLOAT;
	gint   k;

	for (k = 0; k < 2 && w->bounded; k++)
	{
		gfloat ok = o[k * 2];
		gfloat dk = d[k * 2];
		gfloat a;
		gfloat b;

		if (fabsf (dk) < 1e-9f)
		{
			if (ok < w->bounds[k] || ok > w->bounds[k + 2])
				return FALSE;
			continue;
		}
		a = (w->bounds[k] - ok) / dk;
		b = (w->bounds[k + 2] - ok) / dk;
		t0 = MAX (t0, MIN (a, b));
		t1 = MIN (t1, MAX (a, b));
	}
	*out_enter = t0;
	*out_leave = t1;
	return t0 <= t1;
}

gboolean
_lrg_pt_water_below (const PtWater *w,
                     const gfloat  *p)
{
	gfloat h[3];

	if (!(p[1] < w->level + w->amplitude) || (w->floor_depth > 0.0f && p[1] < w->level - w->floor_depth))
		return FALSE;
	/* a point on a side counts: rounding puts it on either side of it */
	if (w->bounded)
	{
		gint k;

		for (k = 0; k < 2; k++)
		{
			gfloat e = 1e-6f * (1.0f + fabsf (p[k * 2]));

			if (p[k * 2] < w->bounds[k] - e || p[k * 2] > w->bounds[k + 2] + e)
				return FALSE;
		}
	}
	if (p[1] < w->level - w->amplitude)
		return TRUE;
	water_height (w, p[0], p[2], h);
	return p[1] < w->level + h[0];
}

gboolean
_lrg_pt_water_hit (const PtWater *w,
                   const gfloat  *o,
                   const gfloat  *d,
                   gfloat         t_max,
                   gboolean       inside,
                   gfloat        *out_t,
                   gfloat        *out_n)
{
	gfloat side = inside ? -1.0f : 1.0f;
	gfloat t0 = 0.0f;
	gfloat t1 = t_max;
	gfloat lo = w->level - w->amplitude;
	gfloat hi = w->level + w->amplitude;
	gfloat rate;
	gfloat h[3];
	gfloat t;
	gfloat f;
	gfloat prev;
	gfloat fa;
	gint   i;
	gint   k;

	/* the part of the ray inside the layer of the waves and the bounds */
	if (fabsf (d[1]) < 1e-9f)
	{
		if (o[1] < lo || o[1] > hi)
			return FALSE;
		t1 = MIN (t1, 1e5f);
	}
	else
	{
		gfloat a = (lo - o[1]) / d[1];
		gfloat b = (hi - o[1]) / d[1];

		t0 = MAX (t0, MIN (a, b));
		t1 = MIN (t1, MAX (a, b));
	}
	if (w->bounded)
	{
		gfloat a;
		gfloat b;

		if (!_lrg_pt_water_sides (w, o, d, &a, &b))
			return FALSE;
		t0 = MAX (t0, a);
		t1 = MIN (t1, b);
	}
	if (t0 > t1)
		return FALSE;

	rate = fabsf (d[1]) + w->slope * sqrtf (d[0] * d[0] + d[2] * d[2]) + 1e-9f;
	t = t0;
	water_height (w, o[0] + d[0] * t, o[2] + d[2] * t, h);
	f = side * (o[1] + d[1] * t - w->level - h[0]);

	/* a start a hair on the wrong side (the ray just left the surface) */
	for (i = 0; i < 16 && f <= 0.0f; i++)
	{
		if (f < -0.02f * (w->amplitude + 0.01f) - 1e-5f * fabsf (t))
			return FALSE;
		t += MAX (-f, 1e-5f) * 2.0f;
		if (t > t1)
			return FALSE;
		water_height (w, o[0] + d[0] * t, o[2] + d[2] * t, h);
		f = side * (o[1] + d[1] * t - w->level - h[0]);
	}
	if (f <= 0.0f)
		return FALSE;

	fa = f;
	for (i = 0; i < 256; i++)
	{
		gfloat step = MAX (f / rate, 1e-4f + 5e-4f * t);
		gfloat closing = -side * (d[1] - h[1] * d[0] - h[2] * d[2]);

		if (closing > 1e-6f && f / closing < w->reach)
			step = MAX (step, f / closing * 1.02f);
		/* going away: as far as the waves cannot bend back up to the ray */
		else if (closing < 0.0f)
			step = MAX (step, MIN (-closing / w->bend, w->reach));
		prev = t;
		fa = f;
		t = MIN (t + step, t1);
		water_height (w, o[0] + d[0] * t, o[2] + d[2] * t, h);
		f = side * (o[1] + d[1] * t - w->level - h[0]);
		if (f <= 0.0f)
			break;
		if (t >= t1)
			return FALSE;
	}
	if (f > 0.0f)
	{
		/* grazing far away: the still surface is as good as the waves */
		if (fabsf (d[1]) < 1e-9f)
			return FALSE;
		t = MAX (t, (w->level - o[1]) / d[1]);
		if (t >= t1)
			return FALSE;
	}
	else
	{
		/* false position (Illinois) between the last two points */
		gfloat a = prev;
		gfloat b = t;
		gfloat fb = f;
		gint   kept = 0;

		for (i = 0; i < 12 && b - a > 1e-6f * b + 1e-7f; i++)
		{
			gfloat m = CLAMP (a + (b - a) * fa / (fa - fb), a, b);

			water_height (w, o[0] + d[0] * m, o[2] + d[2] * m, h);
			f = side * (o[1] + d[1] * m - w->level - h[0]);
			if (f > 0.0f)
			{
				a = m;
				fa = f;
				if (kept == 1)
					fb *= 0.5f;
				kept = 1;
			}
			else
			{
				b = m;
				fb = f;
				if (kept == -1)
					fa *= 0.5f;
				kept = -1;
			}
			t = m;
			if (fabsf (f) < 1e-6f * (1.0f + fabsf (o[1])))
				break;
		}
	}
	water_height (w, o[0] + d[0] * t, o[2] + d[2] * t, h);
	if (w->detail.on)
	{
		gfloat s[2];

		_lrg_pt_detail_slopes (&w->detail, o[0] + d[0] * t, o[2] + d[2] * t, s);
		h[1] += s[0];
		h[2] += s[1];
	}
	*out_t = t;
	out_n[0] = -h[1] * side;
	out_n[1] = side;
	out_n[2] = -h[2] * side;
	normalize3 (out_n);

	/* a slope seen from behind (the slopes are smoother than the facets):
	 * turn it until it faces the ray */
	f = dot3 (out_n, d);
	if (f > -1e-3f)
	{
		gfloat len2 = dot3 (d, d);

		for (k = 0; k < 3; k++)
			out_n[k] -= d[k] * (f + 2e-3f * sqrtf (len2)) / len2;
		normalize3 (out_n);
	}
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
invalidate (LrgPathTracerWater *self)
{
	self->changes++;
	g_clear_pointer (&self->cache, _lrg_pt_water_unref);
}

LrgPathTracerWater *
_lrg_pt_water_copy (LrgPathTracerWater *self)
{
	LrgPathTracerWater *c = lrg_path_tracer_water_new (self->level);

	memcpy (c->bounds, self->bounds, sizeof c->bounds);
	c->bounded = self->bounded;
	c->ior = self->ior;
	c->time = self->time;
	c->tile_size = self->tile_size;
	memcpy (c->color, self->color, sizeof c->color);
	c->distance = self->distance;
	memcpy (c->deep, self->deep, sizeof c->deep);
	c->floor_depth = self->floor_depth;
	memcpy (c->floor_color, self->floor_color, sizeof c->floor_color);
	g_array_set_size (c->waves, 0);
	g_array_append_vals (c->waves, self->waves->data, self->waves->len);
	g_array_set_size (c->ripples, 0);
	g_array_append_vals (c->ripples, self->ripples->data, self->ripples->len);
	g_clear_pointer (&c->cache, _lrg_pt_water_unref);
	if (self->cache != NULL)
		c->cache = _lrg_pt_water_ref (self->cache);
	c->detail = self->detail;
	if (c->detail.map != NULL)
		g_atomic_int_inc (&c->detail.map->ref_count);
	c->layers = self->layers;
	c->changes = self->changes;
	return c;
}

void
_lrg_pt_water_adopt (LrgPathTracerWater *self,
                     LrgPathTracerWater *copy)
{
	if (self->cache == NULL && copy->cache != NULL && self->changes == copy->changes)
		self->cache = _lrg_pt_water_ref (copy->cache);
}

static void
lrg_path_tracer_water_finalize (GObject *object)
{
	LrgPathTracerWater *self = LRG_PATH_TRACER_WATER (object);

	invalidate (self);
	g_array_unref (self->waves);
	g_array_unref (self->ripples);
	_lrg_pt_texture_unref (self->detail.map);
	G_OBJECT_CLASS (lrg_path_tracer_water_parent_class)->finalize (object);
}

static gfloat *
float_field (LrgPathTracerWater *self,
             guint               prop_id)
{
	switch (prop_id)
	{
	case PROP_LEVEL:     return &self->level;
	case PROP_IOR:       return &self->ior;
	case PROP_TIME:      return &self->time;
	case PROP_TILE_SIZE: return &self->tile_size;
	default:             return NULL;
	}
}

static void
lrg_path_tracer_water_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	gfloat *field = float_field (LRG_PATH_TRACER_WATER (object), prop_id);

	if (field != NULL)
		g_value_set_float (value, *field);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_path_tracer_water_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgPathTracerWater *self = LRG_PATH_TRACER_WATER (object);
	gfloat             *field = float_field (self, prop_id);

	if (field == NULL)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (*field == g_value_get_float (value))
		return;
	if (!isfinite (g_value_get_float (value)))
		return;
	*field = g_value_get_float (value);
	invalidate (self);
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_path_tracer_water_class_init (LrgPathTracerWaterClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_path_tracer_water_finalize;
	object_class->get_property = lrg_path_tracer_water_get_property;
	object_class->set_property = lrg_path_tracer_water_set_property;

	/**
	 * LrgPathTracerWater:level:
	 *
	 * The height (world Y) of the still surface.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LEVEL] = g_param_spec_float ("level", NULL, "Height of the still surface",
	                                             -G_MAXFLOAT, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgPathTracerWater:ior:
	 *
	 * The index of refraction.
	 *
	 * Since: 0.34
	 */
	properties[PROP_IOR] = g_param_spec_float ("ior", NULL, "Index of refraction", 1.0f, 4.0f, 1.333f, rw);

	/**
	 * LrgPathTracerWater:time:
	 *
	 * The moment the waves are shown at, in seconds.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TIME] = g_param_spec_float ("time", NULL, "Wave clock in seconds",
	                                            -G_MAXFLOAT, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgPathTracerWater:tile-size:
	 *
	 * The size after which the waves of endless water repeat.  Waves are
	 * bent slightly to fit, less with a larger tile.  Waves longer than a
	 * quarter of the tile stay as they are and do not repeat, and none does
	 * when the shortest is less than a 200th of the tile.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TILE_SIZE] = g_param_spec_float ("tile-size", NULL, "Repeat length of endless water",
	                                                 0.01f, 1e6f, 32.0f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_path_tracer_water_init (LrgPathTracerWater *self)
{
	self->ior = 1.333f;
	self->tile_size = 32.0f;
	self->layers = G_MAXUINT32;
	self->color[0] = self->color[1] = self->color[2] = 1.0f;
	self->floor_color[0] = 0.55f;
	self->floor_color[1] = 0.48f;
	self->floor_color[2] = 0.36f;
	self->waves = g_array_new (FALSE, FALSE, sizeof (WaterWave));
	self->ripples = g_array_new (FALSE, FALSE, sizeof (PtRipple));
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgPathTracerWater *
lrg_path_tracer_water_new (gfloat level)
{
	LrgPathTracerWater *self = g_object_new (LRG_TYPE_PATH_TRACER_WATER, NULL);

	lrg_path_tracer_water_set_level (self, level);
	return self;
}

gfloat
lrg_path_tracer_water_get_level (LrgPathTracerWater *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), 0.0f);
	return self->level;
}

void
lrg_path_tracer_water_set_level (LrgPathTracerWater *self,
                                 gfloat              level)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));
	g_object_set (self, "level", isfinite (level) ? level : 0.0f, NULL);
}

void
lrg_path_tracer_water_set_bounds (LrgPathTracerWater *self,
                                  gfloat              min_x,
                                  gfloat              min_z,
                                  gfloat              max_x,
                                  gfloat              max_z)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));

	invalidate (self);
	self->bounded = isfinite (min_x) && isfinite (min_z) && isfinite (max_x) && isfinite (max_z)
	                && max_x > min_x && max_z > min_z;
	self->bounds[0] = self->bounded ? min_x : 0.0f;
	self->bounds[1] = self->bounded ? min_z : 0.0f;
	self->bounds[2] = self->bounded ? max_x : 0.0f;
	self->bounds[3] = self->bounded ? max_z : 0.0f;
}

gboolean
lrg_path_tracer_water_get_bounds (LrgPathTracerWater *self,
                                  gfloat             *out_bounds)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), FALSE);
	g_return_val_if_fail (out_bounds != NULL, FALSE);

	memcpy (out_bounds, self->bounds, sizeof self->bounds);
	return self->bounded;
}

void
lrg_path_tracer_water_set_color (LrgPathTracerWater *self,
                                 const gfloat       *color,
                                 gfloat              distance,
                                 const gfloat       *deep)
{
	gint k;

	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));
	g_return_if_fail (color != NULL);

	invalidate (self);
	for (k = 0; k < 3; k++)
	{
		self->color[k] = isnan (color[k]) ? 1.0f : CLAMP (color[k], 0.0f, 1.0f);
		self->deep[k] = deep != NULL && !isnan (deep[k]) ? CLAMP (deep[k], 0.0f, 1.0f) : 0.0f;
	}
	self->distance = isfinite (distance) ? MAX (distance, 0.0f) : 0.0f;
}

void
lrg_path_tracer_water_set_floor (LrgPathTracerWater *self,
                                 gfloat              depth,
                                 const gfloat       *color)
{
	gint k;

	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));

	invalidate (self);
	self->floor_depth = isfinite (depth) ? MAX (depth, 0.0f) : 0.0f;
	for (k = 0; k < 3 && color != NULL; k++)
	{
		if (!isnan (color[k]))
			self->floor_color[k] = CLAMP (color[k], 0.0f, 1.0f);
	}
}

gboolean
lrg_path_tracer_water_add_wave (LrgPathTracerWater *self,
                                const LrgWaterWave *wave,
                                gfloat              phase)
{
	WaterWave w;
	gfloat    len;

	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), FALSE);
	g_return_val_if_fail (wave != NULL, FALSE);

	len = sqrtf (wave->direction[0] * wave->direction[0] + wave->direction[1] * wave->direction[1]);
	if (self->waves->len >= LRG_PATH_TRACER_WATER_MAX_WAVES || !(len > 1e-9f) || !isfinite (len)
	    || !(wave->wavelength > 1e-6f) || !isfinite (wave->wavelength) || !(wave->amplitude >= 0.0f)
	    || !isfinite (wave->amplitude) || !isfinite (wave->speed) || !isfinite (phase))
		return FALSE;
	w.w = *wave;
	w.w.direction[0] /= len;
	w.w.direction[1] /= len;
	w.w.steepness = CLAMP (wave->steepness, 0.0f, 1.0f);
	w.phase = phase;
	g_array_append_val (self->waves, w);
	invalidate (self);
	return TRUE;
}

guint
lrg_path_tracer_water_add_random_waves (LrgPathTracerWater *self,
                                        guint               count,
                                        gfloat              min_wavelength,
                                        gfloat              max_wavelength,
                                        gfloat              height,
                                        gfloat              direction,
                                        gfloat              spread,
                                        guint               seed)
{
	Rng   rng;
	guint added = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), 0);
	g_return_val_if_fail (min_wavelength > 0.0f && max_wavelength >= min_wavelength, 0);

	if (self->waves->len >= LRG_PATH_TRACER_WATER_MAX_WAVES)
		return 0;
	count = MIN (count, LRG_PATH_TRACER_WATER_MAX_WAVES - self->waves->len);
	rng_seed (&rng, seed, 0x57415645u, 0);
	for (i = 0; i < count; i++)
	{
		LrgWaterWave w;
		gfloat       u = ((gfloat)i + rng_next (&rng)) / (gfloat)count;
		gfloat       g = sqrtf (-2.0f * logf (1.0f - rng_next (&rng))) * cosf (2.0f * BAKE_PI * rng_next (&rng));
		gfloat       a = (direction + spread * g) * BAKE_PI / 180.0f;
		gfloat       phase = 2.0f * BAKE_PI * rng_next (&rng);

		w.wavelength = min_wavelength * powf (max_wavelength / min_wavelength, u);
		w.direction[0] = cosf (a);
		w.direction[1] = sinf (a);
		w.amplitude = height * w.wavelength / max_wavelength;
		w.speed = sqrtf (9.81f * w.wavelength / (2.0f * BAKE_PI));
		w.steepness = 0.0f;
		if (lrg_path_tracer_water_add_wave (self, &w, phase))
			added++;
	}
	return added;
}

/* The waves of a surface, then its extra ones. */
static gboolean
surface_wave (LrgWaterSurface *surface,
              guint            index,
              LrgWaterWave    *out)
{
	guint n = lrg_water_surface_get_wave_count (surface);

	return index < n ? lrg_water_surface_get_wave (surface, index, out) :
	       lrg_water_surface_get_extra_wave (surface, index - n, out);
}

guint
lrg_path_tracer_water_add_surface_waves (LrgPathTracerWater *self,
                                         LrgWaterSurface    *surface)
{
	guint  n;
	guint  i;
	guint  added = 0;
	gfloat sum = 0.0f;
	gfloat scale;

	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), 0);
	g_return_val_if_fail (LRG_IS_WATER_SURFACE (surface), 0);

	/* the wave scale has no getter: the highest crest tells it */
	n = lrg_water_surface_get_wave_count (surface) + lrg_water_surface_get_n_extra_waves (surface);
	for (i = 0; i < n; i++)
	{
		LrgWaterWave w;

		if (surface_wave (surface, i, &w))
			sum += w.amplitude;
	}
	scale = sum > 0.0f ? lrg_water_surface_get_max_height (surface) / sum : 1.0f;
	for (i = 0; i < n; i++)
	{
		LrgWaterWave w;

		if (!surface_wave (surface, i, &w))
			continue;
		w.amplitude *= scale;
		if (lrg_path_tracer_water_add_wave (self, &w, 0.0f))
			added++;
	}
	return added;
}

void
lrg_path_tracer_water_add_ripple (LrgPathTracerWater *self,
                                  gfloat              x,
                                  gfloat              z,
                                  gfloat              radius,
                                  gfloat              amplitude,
                                  gfloat              wavelength,
                                  gfloat              fade)
{
	PtRipple r;

	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));
	g_return_if_fail (wavelength > 0.0f && fade > 0.0f);

	if (!isfinite (x) || !isfinite (z) || !isfinite (radius) || !isfinite (amplitude) || !isfinite (wavelength)
	    || !isfinite (fade))
		return;
	r.x = x;
	r.z = z;
	r.radius = MAX (radius, 0.0f);
	r.amplitude = fabsf (amplitude);
	r.wavelength = wavelength;
	r.k = 2.0f * BAKE_PI / wavelength;
	r.fade = fade;
	g_array_append_val (self->ripples, r);
	invalidate (self);
}

void
lrg_path_tracer_water_clear_waves (LrgPathTracerWater *self)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));

	g_array_set_size (self->waves, 0);
	g_array_set_size (self->ripples, 0);
	invalidate (self);
}

guint
lrg_path_tracer_water_get_n_waves (LrgPathTracerWater *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER_WATER (self), 0);
	return self->waves->len;
}

void
lrg_path_tracer_water_evaluate (LrgPathTracerWater *self,
                                gfloat              x,
                                gfloat              z,
                                gfloat             *out_height,
                                gfloat             *out_normal)
{
	PtWater *w;
	gfloat   h[3];

	g_return_if_fail (LRG_IS_PATH_TRACER_WATER (self));

	w = _lrg_pt_water_get (self);
	water_height (w, x, z, h);
	if (out_height != NULL)
		*out_height = w->level + h[0];
	if (out_normal != NULL)
	{
		out_normal[0] = -h[1];
		out_normal[1] = 1.0f;
		out_normal[2] = -h[2];
		normalize3 (out_normal);
	}
}
