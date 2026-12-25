/* lrg-surf.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurf: the shallow water equations by finite volumes, second order, with the
 * steps of the ground as Audusse and others (2004) have them: water at rest
 * stays at rest over any ground, and no depth becomes negative.  Waves steepen
 * because crests run in deeper water than troughs, and break as bores, which
 * lose the energy a bore loses.
 *
 * The sea comes in where it is deep and at the sides: there the water is drawn
 * towards what the sea's long waves have, which also takes out what runs back.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-surf.h"
#include "lrg-surf-private.h"
#include "lrg-sea-private.h"

#if defined (__x86_64__) && defined (__GNUC__) && !defined (__clang__) && defined (__gnu_linux__) && !defined (__SANITIZE_ADDRESS__) && !defined (__SANITIZE_THREAD__)
#define SURF_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define SURF_HOT __attribute__ ((optimize ("O3")))
#else
#define SURF_HOT
#endif

#define GRAVITY   (9.80665f)
#define FILM      (0.003f)      /* m: less water than this does not run */
#define MOST_STEPS (16)
#define MOST_CELLS (512)
#define TARGET    (4)           /* cells between two places the sea is asked at */

/* One state: surface, and water carried along x and z. */
typedef struct
{
	gfloat *w;
	gfloat *hu;
	gfloat *hv;
} State;

struct _LrgSurf
{
	GObject         parent_instance;

	guint           n;
	gfloat          cell;
	gfloat          manning;
	gfloat          level;
	LrgSea         *sea;
	gdouble         shift[2];
	LrgSurfGround   ground;
	gpointer        ground_data;
	GDestroyNotify  ground_free;

	gint64          corner[2];
	gboolean        placed;
	gboolean        near;
	gfloat          deep;           /* from this depth on the sea has it */
	guint           serial;
	gfloat          power;          /* W, breaking */

	gfloat         *mid;            /* the ground */
	State           now;
	State           then;
	State           rate;
	gfloat         *breaking;       /* 0 to 1, of a bore that is there */
	gfloat         *draw;           /* how fast it follows the sea, 1/s */
	gfloat         *count;          /* against the sea, 0 to 1 */
	gfloat         *target[3];      /* what the sea has, at every TARGETth cell */
	guint           n_target;
	gfloat         *rows;           /* scratch */
};

G_DEFINE_FINAL_TYPE (LrgSurf, lrg_surf, G_TYPE_OBJECT)

/* ==========================================================================
 * The scheme
 * ========================================================================== */

/* The slope of three neighbours, none where they do not rise together. */
#define SLOPE(a, b, c, out) \
	do { \
		const gfloat p_ = 1.5f * ((b) - (a)); \
		const gfloat q_ = 0.5f * ((c) - (a)); \
		const gfloat r_ = 1.5f * ((c) - (b)); \
		const gfloat lo_ = p_ < q_ ? (p_ < r_ ? p_ : r_) : (q_ < r_ ? q_ : r_); \
		const gfloat hi_ = p_ > q_ ? (p_ > r_ ? p_ : r_) : (q_ > r_ ? q_ : r_); \
		(out) = lo_ > 0.0f ? lo_ : (hi_ < 0.0f ? hi_ : 0.0f); \
	} while (0)

/* The surface and the depth of a cell at its two sides along the axis whose
 * neighbours are @a and @c.  Beside dry ground they are level. */
static SURF_HOT void
reconstruct (guint                    n,
             const gfloat *__restrict wa,
             const gfloat *__restrict wb,
             const gfloat *__restrict wc,
             const gfloat *__restrict ga,
             const gfloat *__restrict gb,
             const gfloat *__restrict gc,
             gfloat *__restrict       wm,
             gfloat *__restrict       wp,
             gfloat *__restrict       hm,
             gfloat *__restrict       hp)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gfloat ha = wa[i] - ga[i];
		const gfloat hb = wb[i] - gb[i];
		const gfloat hc = wc[i] - gc[i];
		const gfloat lh = ha < hc ? ha : hc;
		const gfloat wet = (lh < hb ? lh : hb) > FILM ? 0.5f : 0.0f;
		gfloat       s;
		gfloat       t;

		SLOPE (wa[i], wb[i], wc[i], s);
		SLOPE (ha, hb, hc, t);
		s *= wet;
		t *= wet;
		wm[i] = wb[i] - s;
		wp[i] = wb[i] + s;
		hm[i] = hb - t;
		hp[i] = hb + t;
	}
}

static SURF_HOT void
slopes (guint                    n,
        const gfloat *__restrict a,
        const gfloat *__restrict b,
        const gfloat *__restrict c,
        gfloat *__restrict       minus,
        gfloat *__restrict       plus)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		gfloat s;

		SLOPE (a[i], b[i], c[i], s);
		minus[i] = b[i] - 0.5f * s;
		plus[i] = b[i] + 0.5f * s;
	}
}

/* What flows from the left (L) to the right (R) through @n sides; u goes through
 * the side, v along it.  Ground that is higher at one side is a step the water
 * leans on (Audusse and others 2004), so what each side gets of it is not the
 * same: @f1 to the left, @r1 to the right. */
static SURF_HOT void
flow_through (guint                    n,
              const gfloat *__restrict wl,
              const gfloat *__restrict hl0,
              const gfloat *__restrict ul,
              const gfloat *__restrict vl,
              const gfloat *__restrict wr,
              const gfloat *__restrict hr0,
              const gfloat *__restrict ur,
              const gfloat *__restrict vr,
              gfloat *__restrict       f0,
              gfloat *__restrict       f1,
              gfloat *__restrict       r1,
              gfloat *__restrict       f2)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gfloat zl = wl[i] - hl0[i];
		const gfloat zr = wr[i] - hr0[i];
		const gfloat z = zl > zr ? zl : zr;
		const gfloat hl1 = wl[i] - z;
		const gfloat hr1 = wr[i] - z;
		const gfloat hl = hl1 > 0.0f ? hl1 : 0.0f;
		const gfloat hr = hr1 > 0.0f ? hr1 : 0.0f;
		/* speeds that stay finite as the depth goes to nothing */
		const gfloat il = hl0[i] / (hl0[i] * hl0[i] + 1e-6f);
		const gfloat ir = hr0[i] / (hr0[i] * hr0[i] + 1e-6f);
		const gfloat u0 = ul[i] * il;
		const gfloat u1 = ur[i] * ir;
		const gfloat v0 = vl[i] * il;
		const gfloat v1 = vr[i] * ir;
		const gfloat q0 = hl * u0;
		const gfloat q1 = hr * u1;
		const gfloat c0 = __builtin_sqrtf (GRAVITY * hl);
		const gfloat c1 = __builtin_sqrtf (GRAVITY * hr);
		gfloat       ap = u0 + c0 > u1 + c1 ? u0 + c0 : u1 + c1;
		gfloat       am = u0 - c0 < u1 - c1 ? u0 - c0 : u1 - c1;
		gfloat       inv;
		gfloat       both;
		gfloat       f;

		ap = ap > 0.0f ? ap : 0.0f;
		am = am < 0.0f ? am : 0.0f;
		inv = 1.0f / (ap - am + 1e-6f);
		both = ap * am * inv;
		f0[i] = (ap * q0 - am * q1) * inv + both * (hr - hl);
		f = (ap * (q0 * u0 + 0.5f * GRAVITY * hl * hl) - am * (q1 * u1 + 0.5f * GRAVITY * hr * hr)) * inv + both * (q1 - q0);
		f1[i] = f + 0.5f * GRAVITY * (hl0[i] * hl0[i] - hl * hl);
		r1[i] = f + 0.5f * GRAVITY * (hr0[i] * hr0[i] - hr * hr);
		f2[i] = (ap * q0 * v0 - am * q1 * v1) * inv + both * (hr * v1 - hl * v0);
	}
}

static SURF_HOT void
add_change (guint                    n,
            gfloat                   by,
            const gfloat *__restrict in,
            const gfloat *__restrict out_of,
            gfloat *__restrict       rate)
{
	guint i;

	for (i = 0; i < n; i++)
		rate[i] += by * (in[i] - out_of[i]);
}

/* The slope of the ground inside a cell. */
static SURF_HOT void
add_ground (guint                    n,
            gfloat                   by,
            const gfloat *__restrict wm,
            const gfloat *__restrict wp,
            const gfloat *__restrict hm,
            const gfloat *__restrict hp,
            gfloat *__restrict       rate)
{
	guint i;

	for (i = 0; i < n; i++)
		rate[i] -= by * 0.5f * GRAVITY * (hm[i] + hp[i]) * ((wp[i] - hp[i]) - (wm[i] - hm[i]));
}

/* The change of @s with time, a row at a time.  Two cells at each side are
 * copies of their neighbours: what comes there goes out. */
static void
find_rates (LrgSurf     *self,
            const State *s)
{
	const guint  n = self->n;
	const gfloat by = 1.0f / self->cell;
	gfloat      *r = self->rows;
	/* surface, depth, along and across at the low and the high side of each
	 * cell, the flows, and those of the row before */
	gfloat      *m[4], *p[4], *last_p[4], *f[4], *last_f[4];
	guint        z;
	guint        k;

	for (k = 0; k < 4; k++)
	{
		m[k] = r;
		p[k] = m[k] + n + 2;
		f[k] = p[k] + n + 2;
		last_p[k] = f[k] + n + 2;
		last_f[k] = last_p[k] + n + 2;
		r = last_f[k] + n + 2;
	}
	memset (self->rate.w, 0, (gsize) n * n * sizeof (gfloat));
	memset (self->rate.hu, 0, (gsize) n * n * sizeof (gfloat));
	memset (self->rate.hv, 0, (gsize) n * n * sizeof (gfloat));

	/* along x: side x is between cell x - 1 and x */
	for (z = 2; z < n - 2; z++)
	{
		const gsize   row = (gsize) z * n;
		const gfloat *w = s->w + row, *g = self->mid + row, *a = s->hu + row, *b = s->hv + row;

		reconstruct (n - 2, w, w + 1, w + 2, g, g + 1, g + 2, m[0] + 1, p[0] + 1, m[1] + 1, p[1] + 1);
		slopes (n - 2, a, a + 1, a + 2, m[2] + 1, p[2] + 1);
		slopes (n - 2, b, b + 1, b + 2, m[3] + 1, p[3] + 1);
		flow_through (n - 3, p[0] + 1, p[1] + 1, p[2] + 1, p[3] + 1, m[0] + 2, m[1] + 2, m[2] + 2, m[3] + 2, f[0] + 2, f[1] + 2, f[2] + 2,
		              f[3] + 2);
		add_change (n - 4, by, f[0] + 2, f[0] + 3, self->rate.w + row + 2);
		add_change (n - 4, by, f[2] + 2, f[1] + 3, self->rate.hu + row + 2);
		add_change (n - 4, by, f[3] + 2, f[3] + 3, self->rate.hv + row + 2);
		add_ground (n - 4, by, m[0] + 2, p[0] + 2, m[1] + 2, p[1] + 2, self->rate.hu + row + 2);
	}
	/* along z, whole rows side by side */
	for (z = 1; z < n - 1; z++)
	{
		const gsize   row = (gsize) z * n;
		const gfloat *w = s->w + row, *g = self->mid + row, *a = s->hv + row, *b = s->hu + row;
		gfloat       *t;

		reconstruct (n, w - n, w, w + n, g - n, g, g + n, m[0], p[0], m[1], p[1]);
		slopes (n, a - n, a, a + n, m[2], p[2]);
		slopes (n, b - n, b, b + n, m[3], p[3]);
		if (z > 1)
			flow_through (n, last_p[0], last_p[1], last_p[2], last_p[3], m[0], m[1], m[2], m[3], f[0], f[1], f[2], f[3]);
		if (z > 2)
		{
			const gsize before = row - n;

			add_change (n, by, last_f[0], f[0], self->rate.w + before);
			add_change (n, by, last_f[2], f[1], self->rate.hv + before);
			add_change (n, by, last_f[3], f[3], self->rate.hu + before);
		}
		if (z >= 2 && z < n - 2)
			add_ground (n, by, m[0], p[0], m[1], p[1], self->rate.hv + row);
		for (k = 0; k < 4; k++)
		{
			t = last_p[k];
			last_p[k] = p[k];
			p[k] = t;
			t = last_f[k];
			last_f[k] = f[k];
			f[k] = t;
		}
	}
}

/* The two halves of a step (Heun): first the whole way, then the mean. */
static SURF_HOT void
move_on (gsize                    n,
         gfloat                   dt,
         const gfloat *__restrict from,
         const gfloat *__restrict rate,
         gfloat *__restrict       to)
{
	gsize i;

	for (i = 0; i < n; i++)
		to[i] = from[i] + dt * rate[i];
}

static SURF_HOT void
move_mean (gsize                    n,
           gfloat                   dt,
           const gfloat *__restrict from,
           const gfloat *__restrict rate,
           gfloat *__restrict       to)
{
	gsize i;

	for (i = 0; i < n; i++)
		to[i] = 0.5f * (from[i] + to[i] + dt * rate[i]);
}

/* No surface under the ground, no flow in a film, friction (Manning) over
 * @dt. */
static SURF_HOT void
dry_out (gsize                    n,
         gfloat                   drag,
         const gfloat *__restrict mid,
         gfloat *__restrict       w,
         gfloat *__restrict       hu,
         gfloat *__restrict       hv)
{
	gsize i;

	for (i = 0; i < n; i++)
	{
		const gfloat h0 = w[i] - mid[i];
		const gfloat h = h0 > 0.0f ? h0 : 0.0f;
		const gfloat q = __builtin_sqrtf (hu[i] * hu[i] + hv[i] * hv[i]);
		/* h^(7/3) as h2 (h)^(1/3), the root near enough to 4 % by h^(1/4) */
		const gfloat third = __builtin_sqrtf (__builtin_sqrtf (h));
		const gfloat slow = h > FILM ? 1.0f / (1.0f + drag * q / (h * h * third + 1e-6f)) : 0.0f;
		/* faster than 6 (g h)^1/2 no sheet runs */
		const gfloat most = 6.0f * h * __builtin_sqrtf (GRAVITY * h);
		const gfloat keep = q * slow > most ? most / (q + 1e-9f) : slow;

		w[i] = mid[i] + h;
		hu[i] *= keep;
		hv[i] *= keep;
	}
}

/* The two rows and columns at each side are like their neighbour, or a wall
 * without a sea. */
static void
copy_sides (LrgSurf *self,
            State   *s)
{
	const guint  n = self->n;
	const gfloat back = self->sea != NULL ? 1.0f : -1.0f;
	guint        i;
	guint        k;

	for (k = 0; k < 2; k++)
	{
		const gsize row[2] = { (gsize) k * n, (gsize) (n - 1 - k) * n };
		const guint col[2] = { k, n - 1 - k };
		/* a wall is a mirror, an open side goes on as it is */
		const guint near = self->sea != NULL ? 2 : 3 - k;
		const gsize from_row[2] = { (gsize) near * n, (gsize) (n - 1 - near) * n };
		const guint from_col[2] = { near, n - 1 - near };
		guint       e;

		for (e = 0; e < 2; e++)
		{
			for (i = 0; i < n; i++)
			{
				const gsize to = row[e] + i;
				const gsize at = from_row[e] + i;

				s->w[to] = MAX (s->w[at], self->mid[to]);
				s->hu[to] = s->hu[at];
				s->hv[to] = back * s->hv[at];
			}
			for (i = 0; i < n; i++)
			{
				const gsize to = (gsize) i * n + col[e];
				const gsize at = (gsize) i * n + from_col[e];

				s->w[to] = MAX (s->w[at], self->mid[to]);
				s->hu[to] = back * s->hu[at];
				s->hv[to] = s->hv[at];
			}
		}
	}
}

/* ==========================================================================
 * The ground and the sea
 * ========================================================================== */

static gfloat
sea_level (LrgSurf *self)
{
	return self->sea != NULL ? lrg_sea_get_level (self->sea) : self->level;
}

static gfloat
ask_ground (LrgSurf *self,
            gint64   x,
            gint64   z)
{
	const gfloat y = self->ground ((gfloat) ((gdouble) x * self->cell), (gfloat) ((gdouble) z * self->cell), self->ground_data);

	return isfinite (y) ? CLAMP (y, -1e4f, 1e4f) : -1e4f;
}

/* What the sea has over @n places from cell (@x, @z) on, @every cells apart, on
 * their ground: surface and flow.  Where @grounds is NAN nobody asks. */
static void
ask_sea (LrgSurf      *self,
         gint64        x,
         gint64        z,
         guint         every,
         guint         n,
         const gfloat *grounds,
         gfloat       *w,
         gfloat       *hu,
         gfloat       *hv)
{
	const gfloat level = sea_level (self);
	const gfloat high = self->sea != NULL ? lrg_sea_get_significant_height (self->sea) : 0.0f;
	gfloat       depths[MOST_CELLS + 8];
	gboolean     any = FALSE;
	guint        i;

	for (i = 0; i < n; i++)
	{
		const gfloat depth = level - grounds[i];

		depths[i] = self->sea != NULL && depth > 0.02f ? depth : 0.0f;
		any = any || depths[i] > 0.0f;
	}
	if (any)
		_lrg_sea_long_row (self->sea, (gdouble) x * self->cell - self->shift[0], (gdouble) z * self->cell - self->shift[1],
		                   (gdouble) every * self->cell, n, depths, w, hu, hv);
	for (i = 0; i < n; i++)
	{
		const gfloat share = depths[i] > 0.0f ? _lrg_surf_share (depths[i], high) : 0.0f;

		w[i] = share > 0.0f ? MAX (level + share * w[i], grounds[i]) : level;
		hu[i] = share > 0.0f ? share * hu[i] : 0.0f;
		hv[i] = share > 0.0f ? share * hv[i] : 0.0f;
	}
}

/* How deep the sea has to be to be the sea's, and how much each cell follows
 * it. */
static void
part_from_sea (LrgSurf *self)
{
	const guint  n = self->n;
	const gfloat level = sea_level (self);
	const gfloat period = self->sea != NULL ? MAX (_lrg_sea_get_period (self->sea), 3.0f) : 6.0f;
	guint        x;
	guint        z;

	/* shallow water is right to a kh of about 0.8 */
	self->deep = CLAMP (0.53f * GRAVITY * period * period / (4.0f * (gfloat) (G_PI * G_PI)), 1.0f, 8.0f);
	self->near = FALSE;
	for (z = 0; z < n; z++)
		for (x = 0; x < n; x++)
		{
			const gsize  at = (gsize) z * n + x;
			const guint  in = MIN (MIN (x, z), MIN (n - 1 - x, n - 1 - z));
			const gfloat edge = CLAMP (1.0f - ((gfloat) in - 1.0f) / 12.0f, 0.0f, 1.0f);
			const gfloat depth = level - self->mid[at];
			const gfloat far = CLAMP (depth / self->deep - 1.0f, 0.0f, 1.0f);
			/* at the sides the shallows go on as they are: what the sea would
			 * have there is not known */
			const gfloat follow = edge * edge * CLAMP (2.0f * depth / self->deep, 0.0f, 1.0f);

			self->draw[at] = self->sea != NULL ? 6.0f * MAX (follow, far * far) : 0.0f;
			self->count[at] = self->sea != NULL ? (1.0f - CLAMP (edge * 1.6f - 0.3f, 0.0f, 1.0f)) * (1.0f - far) : 1.0f;
			if (depth > -1.0f && depth < 1.5f * self->deep)
				self->near = TRUE;
		}
}

static void
read_target (LrgSurf *self)
{
	const guint m = self->n_target;
	gfloat      grounds[MOST_CELLS / TARGET + 2];
	guint       x;
	guint       z;

	for (z = 0; z < m; z++)
	{
		for (x = 0; x < m; x++)
		{
			const guint cx = MIN (x * TARGET, self->n - 1);
			const guint cz = MIN (z * TARGET, self->n - 1);
			gboolean    used = FALSE;
			gint        i;
			gint        j;

			/* only where some cell around it listens */
			for (j = -TARGET; j <= TARGET && !used; j += 2)
				for (i = -TARGET; i <= TARGET && !used; i += 2)
				{
					const gint ax = CLAMP ((gint) cx + i, 0, (gint) self->n - 1);
					const gint az = CLAMP ((gint) cz + j, 0, (gint) self->n - 1);

					used = self->draw[(gsize) az * self->n + (gsize) ax] > 0.0f;
				}
			grounds[x] = used ? self->mid[(gsize) cz * self->n + cx] : NAN;
		}
		/* the last place is one past the cells, over the ground of the last */
		ask_sea (self, self->corner[0], self->corner[1] + (gint64) (z * TARGET), TARGET, m, grounds, &self->target[0][z * m], &self->target[1][z * m],
		         &self->target[2][z * m]);
	}
}

/* Draws the water towards what the sea has. */
static void
follow_sea (LrgSurf *self,
            State   *s,
            gfloat   dt)
{
	const guint n = self->n;
	const guint m = self->n_target;
	guint       x;
	guint       z;
	guint       k;

	if (self->sea == NULL)
		return;
	for (z = 0; z < n; z++)
	{
		const guint  tz = MIN (z / TARGET, m - 2);
		const gfloat v = (gfloat) (z - tz * TARGET) / TARGET;

		for (x = 0; x < n; x++)
		{
			const gsize  at = (gsize) z * n + x;
			const guint  tx = MIN (x / TARGET, m - 2);
			const gfloat u = (gfloat) (x - tx * TARGET) / TARGET;
			const gsize  t = (gsize) tz * m + tx;
			gfloat       share;
			gfloat       to[3];

			if (!(self->draw[at] > 0.0f))
				continue;
			share = 1.0f - 1.0f / (1.0f + dt * self->draw[at]);
			for (k = 0; k < 3; k++)
			{
				const gfloat *f = self->target[k];

				to[k] = (1.0f - v) * ((1.0f - u) * f[t] + u * f[t + 1]) + v * ((1.0f - u) * f[t + m] + u * f[t + m + 1]);
			}
			to[0] = MAX (to[0], self->mid[at]);
			s->w[at] += share * (to[0] - s->w[at]);
			s->hu[at] += share * (to[1] - s->hu[at]);
			s->hv[at] += share * (to[2] - s->hv[at]);
		}
	}
}

/* Reads the ground of cells [@x0, @x1) x [@z0, @z1) and puts the sea's water
 * on it. */
static void
read_ground (LrgSurf *self,
             gint     x0,
             gint     z0,
             gint     x1,
             gint     z1)
{
	const guint n = self->n;
	gint        x;
	gint        z;

	for (z = z0; z < z1; z++)
	{
		const gsize at = (gsize) z * n + (gsize) x0;

		for (x = x0; x < x1; x++)
			self->mid[(gsize) z * n + (gsize) x] = ask_ground (self, self->corner[0] + x, self->corner[1] + z);
		ask_sea (self, self->corner[0] + x0, self->corner[1] + z, 1, (guint) (x1 - x0), &self->mid[at], &self->now.w[at], &self->now.hu[at],
		         &self->now.hv[at]);
		for (x = x0; x < x1; x++)
		{
			const gsize c = (gsize) z * n + (gsize) x;

			self->now.w[c] = MAX (self->now.w[c], self->mid[c]);
			self->breaking[c] = 0.0f;
		}
	}
}

/* ==========================================================================
 * The object
 * ========================================================================== */

/* A wall is a mirror, for the ground too. */
static void
mirror_ground (LrgSurf *self)
{
	const guint n = self->n;
	guint       i;
	guint       k;

	if (self->sea != NULL)
		return;
	for (k = 0; k < 2; k++)
	{
		for (i = 0; i < n; i++)
		{
			self->mid[(gsize) k * n + i] = self->mid[(gsize) (3 - k) * n + i];
			self->mid[(gsize) (n - 1 - k) * n + i] = self->mid[(gsize) (n - 4 + k) * n + i];
		}
		for (i = 0; i < n; i++)
		{
			self->mid[(gsize) i * n + k] = self->mid[(gsize) i * n + 3 - k];
			self->mid[(gsize) i * n + n - 1 - k] = self->mid[(gsize) i * n + n - 4 + k];
		}
	}
}

static void
state_new (State *s,
           gsize  n)
{
	s->w = g_new0 (gfloat, n);
	s->hu = g_new0 (gfloat, n);
	s->hv = g_new0 (gfloat, n);
}

static void
state_free (State *s)
{
	g_free (s->w);
	g_free (s->hu);
	g_free (s->hv);
}

static void
lrg_surf_finalize (GObject *object)
{
	LrgSurf *self = LRG_SURF (object);
	guint    k;

	if (self->ground_free != NULL)
		self->ground_free (self->ground_data);
	g_clear_object (&self->sea);
	g_free (self->mid);
	state_free (&self->now);
	state_free (&self->then);
	state_free (&self->rate);
	g_free (self->breaking);
	g_free (self->draw);
	g_free (self->count);
	for (k = 0; k < 3; k++)
		g_free (self->target[k]);
	g_free (self->rows);
	G_OBJECT_CLASS (lrg_surf_parent_class)->finalize (object);
}

static void
lrg_surf_class_init (LrgSurfClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_surf_finalize;
}

static void
lrg_surf_init (LrgSurf *self)
{
	self->manning = 0.02f;
	self->deep = 4.0f;
}

LrgSurf *
lrg_surf_new (guint  n_cells,
              gfloat cell)
{
	LrgSurf *self = g_object_new (LRG_TYPE_SURF, NULL);
	gsize    all;
	guint    k;

	self->n = (CLAMP (n_cells, 32u, (guint) MOST_CELLS) + 7u) / 8u * 8u;
	self->cell = isfinite (cell) ? CLAMP (cell, 0.02f, 32.0f) : 0.75f;
	all = (gsize) self->n * self->n;
	self->mid = g_new0 (gfloat, all);
	state_new (&self->now, all);
	state_new (&self->then, all);
	state_new (&self->rate, all);
	self->breaking = g_new0 (gfloat, all);
	self->draw = g_new0 (gfloat, all);
	self->count = g_new0 (gfloat, all);
	self->n_target = (self->n + TARGET - 1) / TARGET + 1;
	for (k = 0; k < 3; k++)
		self->target[k] = g_new0 (gfloat, (gsize) self->n_target * self->n_target);
	self->rows = g_new0 (gfloat, (gsize) (self->n + 4) * 24);
	self->corner[0] = self->corner[1] = -(gint64) (self->n / 2);
	return self;
}

guint
lrg_surf_get_n_cells (LrgSurf *self)
{
	g_return_val_if_fail (LRG_IS_SURF (self), 0);
	return self->n;
}

gfloat
lrg_surf_get_cell_size (LrgSurf *self)
{
	g_return_val_if_fail (LRG_IS_SURF (self), 0.0f);
	return self->cell;
}

static void
begin (LrgSurf *self)
{
	if (self->ground == NULL)
		return;
	read_ground (self, 0, 0, (gint) self->n, (gint) self->n);
	mirror_ground (self);
	part_from_sea (self);
	self->serial++;
}

void
lrg_surf_set_ground (LrgSurf        *self,
                     LrgSurfGround   func,
                     gpointer        user_data,
                     GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_SURF (self));
	if (self->ground_free != NULL && (self->ground_data != user_data || self->ground_free != destroy))
		self->ground_free (self->ground_data);
	self->ground = func;
	self->ground_data = user_data;
	self->ground_free = destroy;
	self->near = FALSE;
	begin (self);
}

void
lrg_surf_set_sea (LrgSurf *self,
                  LrgSea  *sea)
{
	g_return_if_fail (LRG_IS_SURF (self));
	g_return_if_fail (sea == NULL || LRG_IS_SEA (sea));
	if (g_set_object (&self->sea, sea))
		begin (self);
}

void
lrg_surf_set_roughness (LrgSurf *self,
                        gfloat   manning)
{
	g_return_if_fail (LRG_IS_SURF (self));
	if (isfinite (manning))
		self->manning = CLAMP (manning, 0.0f, 1.0f);
}

void
lrg_surf_set_level (LrgSurf *self,
                    gfloat   level)
{
	g_return_if_fail (LRG_IS_SURF (self));
	if (!isfinite (level) || level == self->level)
		return;
	self->level = CLAMP (level, -1e4f, 1e4f);
	if (self->sea == NULL)
		begin (self);
}

void
_lrg_surf_set_shift (LrgSurf *self,
                     gdouble  x,
                     gdouble  z)
{
	self->shift[0] = x;
	self->shift[1] = z;
}

static void
slide (gfloat *field,
       guint   n,
       gint64  dx,
       gint64  dz)
{
	guint row;

	for (row = 0; row < n; row++)
	{
		const gint64 z = dz >= 0 ? (gint64) row : (gint64) n - 1 - row;
		const gint64 from = z + dz;
		const gsize  keep = (gsize) ((gint64) n - ABS (dx));

		if (from < 0 || from >= (gint64) n)
			continue;
		if (dx >= 0)
			memmove (field + z * n, field + from * n + dx, keep * sizeof (gfloat));
		else
			memmove (field + z * n - dx, field + from * n, keep * sizeof (gfloat));
	}
}

void
lrg_surf_move_to (LrgSurf *self,
                  gdouble  x,
                  gdouble  z)
{
	gint64 by[2];
	gint64 n;

	g_return_if_fail (LRG_IS_SURF (self));
	if (!(fabs (x) < 1e9) || !(fabs (z) < 1e9))
		return;
	n = self->n;
	by[0] = (gint64) floor (x / self->cell + 0.5) - n / 2 - self->corner[0];
	by[1] = (gint64) floor (z / self->cell + 0.5) - n / 2 - self->corner[1];
	if (self->placed && ABS (by[0]) < 8 && ABS (by[1]) < 8)
		return;
	self->placed = TRUE;
	self->corner[0] += by[0];
	self->corner[1] += by[1];
	if (self->ground == NULL)
		return;
	if (ABS (by[0]) >= n || ABS (by[1]) >= n)
	{
		begin (self);
		return;
	}
	slide (self->now.w, self->n, by[0], by[1]);
	slide (self->now.hu, self->n, by[0], by[1]);
	slide (self->now.hv, self->n, by[0], by[1]);
	slide (self->breaking, self->n, by[0], by[1]);
	slide (self->mid, self->n, by[0], by[1]);
	/* and the strips that are new, with the two rows that were only copies */
	{
		const gint m = (gint) n;
		const gint cx = (gint) by[0];
		const gint cz = (gint) by[1];

		if (cx > 0)
			read_ground (self, MAX (m - cx - 2, 0), 0, m, m);
		else if (cx < 0)
			read_ground (self, 0, 0, MIN (2 - cx, m), m);
		if (cz > 0)
			read_ground (self, 0, MAX (m - cz - 2, 0), m, m);
		else if (cz < 0)
			read_ground (self, 0, 0, m, MIN (2 - cz, m));
	}
	mirror_ground (self);
	part_from_sea (self);
	self->serial++;
}

void
lrg_surf_get_corner (LrgSurf *self,
                     gdouble *out_x,
                     gdouble *out_z)
{
	g_return_if_fail (LRG_IS_SURF (self));
	if (out_x != NULL)
		*out_x = (gdouble) self->corner[0] * self->cell;
	if (out_z != NULL)
		*out_z = (gdouble) self->corner[1] * self->cell;
}

gboolean
lrg_surf_is_near (LrgSurf *self)
{
	g_return_val_if_fail (LRG_IS_SURF (self), FALSE);
	return self->ground != NULL && self->near;
}

static SURF_HOT gfloat
most_speed (gsize                    n,
            const gfloat *__restrict w,
            const gfloat *__restrict mid,
            const gfloat *__restrict hu,
            const gfloat *__restrict hv)
{
	gfloat top[8] = { 0.0f };
	gfloat most = 0.0f;
	gsize  i;
	guint  l;

	for (i = 0; i + 8 <= n; i += 8)
		for (l = 0; l < 8; l++)
		{
			const gfloat h0 = w[i + l] - mid[i + l];
			const gfloat h = h0 > 0.0f ? h0 : 0.0f;
			const gfloat a = hu[i + l] > 0.0f ? hu[i + l] : -hu[i + l];
			const gfloat b = hv[i + l] > 0.0f ? hv[i + l] : -hv[i + l];
			const gfloat s = (a > b ? a : b) * h / (h * h + 1e-5f) + __builtin_sqrtf (GRAVITY * h);

			top[l] = s > top[l] ? s : top[l];
		}
	for (l = 0; l < 8; l++)
		most = MAX (most, top[l]);
	return most;
}

/* Where the surface rises faster than a wave that holds together makes it
 * (Kennedy and others 2000: from 0.65 (g h)^1/2 on, until 0.15). */
static void
find_bores (LrgSurf *self,
            gfloat   dt)
{
	const guint  n = self->n;
	gdouble      power = 0.0;
	gsize        i;

	for (i = 0; i < (gsize) n * n; i++)
	{
		const gfloat h = self->now.w[i] - self->mid[i];
		const gfloat rise = self->rate.w[i];
		gfloat       b = 0.0f;

		if (h > 0.05f && rise > 0.0f)
		{
			const gfloat c = sqrtf (GRAVITY * h);
			const gfloat from = self->breaking[i] > 0.05f ? 0.15f : 0.35f;

			b = CLAMP ((rise / c - from) / 0.5f, 0.0f, 1.0f);
			if (b > 0.0f)
			{
				/* a bore of height d over h loses rho g c d3 / (4 h) a metre of
				 * its front; d is the rise while it passes a cell */
				const gfloat d = MIN (rise * self->cell / c, h);

				power += 1025.0 * GRAVITY * c * d * d * d / (4.0 * h) * self->cell;
			}
		}
		self->breaking[i] = MAX (b, self->breaking[i] * (1.0f - MIN (4.0f * dt, 1.0f)));
	}
	self->power = (gfloat) (0.9 * self->power + 0.1 * power);
}

guint
lrg_surf_advance (LrgSurf *self,
                  gdouble  dt)
{
	const gsize all = LRG_IS_SURF (self) ? (gsize) self->n * self->n : 0;
	gfloat      left;
	guint       steps = 0;

	g_return_val_if_fail (LRG_IS_SURF (self), 0);
	if (!(dt > 0.0) || self->ground == NULL)
		return 0;
	/* the tide and another sea move the line */
	if (self->serial % 64 == 0)
		part_from_sea (self);
	self->serial++;
	if (!self->near)
	{
		self->power = 0.0f;
		return 0;
	}
	left = (gfloat) MIN (dt, 0.25);
	if (self->sea != NULL)
		read_target (self);
	while (left > 1e-5f && steps < MOST_STEPS)
	{
		const gfloat most = most_speed (all, self->now.w, self->mid, self->now.hu, self->now.hv);
		gfloat       step = MIN (left, 0.25f * self->cell / MAX (most, 0.1f));

		if (!isfinite (most))
		{
			begin (self);
			return steps;
		}
		/* what is too much for one frame goes on in fewer, coarser steps */
		if (steps + 1 == MOST_STEPS)
			step = MIN (left, 0.5f * self->cell / MAX (most, 0.1f));
		copy_sides (self, &self->now);
		find_rates (self, &self->now);
		move_on (all, step, self->now.w, self->rate.w, self->then.w);
		move_on (all, step, self->now.hu, self->rate.hu, self->then.hu);
		move_on (all, step, self->now.hv, self->rate.hv, self->then.hv);
		dry_out (all, 0.0f, self->mid, self->then.w, self->then.hu, self->then.hv);
		copy_sides (self, &self->then);
		find_rates (self, &self->then);
		move_mean (all, step, self->now.w, self->rate.w, self->then.w);
		move_mean (all, step, self->now.hu, self->rate.hu, self->then.hu);
		move_mean (all, step, self->now.hv, self->rate.hv, self->then.hv);
		dry_out (all, step * GRAVITY * self->manning * self->manning, self->mid, self->then.w, self->then.hu, self->then.hv);
		{
			const State t = self->now;

			self->now = self->then;
			self->then = t;
		}
		follow_sea (self, &self->now, step);
		left -= step;
		steps++;
	}
	find_bores (self, (gfloat) MIN (dt, 0.25));
	return steps;
}

void
lrg_surf_set_depth (LrgSurf *self,
                    gdouble  x,
                    gdouble  z,
                    gfloat   depth,
                    gfloat   velocity_x,
                    gfloat   velocity_z)
{
	gdouble cx, cz;
	gsize   at;

	g_return_if_fail (LRG_IS_SURF (self));
	if (!isfinite (depth) || !isfinite (velocity_x) || !isfinite (velocity_z))
		return;
	cx = floor (x / self->cell + 0.5) - (gdouble) self->corner[0];
	cz = floor (z / self->cell + 0.5) - (gdouble) self->corner[1];
	if (!(cx >= 0.0 && cz >= 0.0 && cx < self->n && cz < self->n))
		return;
	at = (gsize) cz * self->n + (gsize) cx;
	depth = CLAMP (depth, 0.0f, 1e3f);
	self->now.w[at] = self->mid[at] + depth;
	self->now.hu[at] = depth * CLAMP (velocity_x, -100.0f, 100.0f);
	self->now.hv[at] = depth * CLAMP (velocity_z, -100.0f, 100.0f);
}

gfloat
lrg_surf_sample (LrgSurf *self,
                 gdouble  x,
                 gdouble  z,
                 gfloat  *out_surface,
                 gfloat  *out_depth,
                 gfloat  *out_velocity)
{
	gdouble cx, cz;
	gfloat  w[4];
	gfloat  surface = 0.0f, depth = 0.0f, hu = 0.0f, hv = 0.0f, count = 0.0f;
	gfloat  wet = 0.0f;
	guint   i;

	g_return_val_if_fail (LRG_IS_SURF (self), 0.0f);
	if (out_surface != NULL)
		*out_surface = sea_level (self);
	if (out_depth != NULL)
		*out_depth = 0.0f;
	if (out_velocity != NULL)
		out_velocity[0] = out_velocity[1] = 0.0f;
	if (self->ground == NULL || !self->near || !isfinite (x) || !isfinite (z))
		return 0.0f;
	cx = x / self->cell - (gdouble) self->corner[0];
	cz = z / self->cell - (gdouble) self->corner[1];
	if (!(cx >= 0.0 && cz >= 0.0 && cx < (gdouble) self->n - 1.0 && cz < (gdouble) self->n - 1.0))
		return 0.0f;
	{
		const gsize  at = (gsize) cz * self->n + (gsize) cx;
		const gfloat u = (gfloat) (cx - floor (cx));
		const gfloat v = (gfloat) (cz - floor (cz));

		w[0] = (1.0f - u) * (1.0f - v);
		w[1] = u * (1.0f - v);
		w[2] = (1.0f - u) * v;
		w[3] = u * v;
		for (i = 0; i < 4; i++)
		{
			const gsize  c = at + (i & 1u) + (gsize) (i >> 1) * self->n;
			const gfloat h = self->now.w[c] - self->mid[c];

			count += w[i] * self->count[c];
			depth += w[i] * h;
			hu += w[i] * self->now.hu[c];
			hv += w[i] * self->now.hv[c];
			/* the surface of dry ground is no water's */
			if (h > FILM)
			{
				wet += w[i];
				surface += w[i] * self->now.w[c];
			}
		}
		if (wet > 0.0f)
			surface /= wet;
		else
			surface = self->now.w[at];
	}
	if (out_surface != NULL)
		*out_surface = surface;
	if (out_depth != NULL)
		*out_depth = depth;
	if (out_velocity != NULL && depth > FILM)
	{
		out_velocity[0] = hu / depth;
		out_velocity[1] = hv / depth;
	}
	return count;
}

gdouble
lrg_surf_get_volume (LrgSurf *self)
{
	gdouble sum = 0.0;
	guint   x, z;

	g_return_val_if_fail (LRG_IS_SURF (self), 0.0);
	for (z = 2; z < self->n - 2; z++)
		for (x = 2; x < self->n - 2; x++)
			sum += (gdouble) self->now.w[(gsize) z * self->n + x] - self->mid[(gsize) z * self->n + x];
	return sum * self->cell * self->cell;
}

gfloat
lrg_surf_get_breaking (LrgSurf *self)
{
	g_return_val_if_fail (LRG_IS_SURF (self), 0.0f);
	return self->power;
}

void
_lrg_surf_write (LrgSurf *self,
                 gfloat  *out)
{
	const gsize all = (gsize) self->n * self->n;
	gsize       i;

	for (i = 0; i < all; i++)
	{
		out[i * 4] = self->now.w[i];
		out[i * 4 + 1] = self->now.w[i] - self->mid[i];
		out[i * 4 + 2] = self->near ? self->count[i] : 0.0f;
		out[i * 4 + 3] = self->breaking[i];
	}
}

guint
_lrg_surf_get_serial (LrgSurf *self)
{
	return self->serial;
}

gfloat
_lrg_surf_listen (LrgSurf *self,
                  gdouble  x,
                  gdouble  z,
                  gfloat  *out_place)
{
	const guint n = self->n;
	gdouble     sum = 0.0;
	gdouble     px = 0.0, pz = 0.0;
	guint       cx, cz;

	for (cz = 0; cz < n; cz += 2)
		for (cx = 0; cx < n; cx += 2)
		{
			const gfloat  b = self->breaking[(gsize) cz * n + cx];
			const gdouble wx = (gdouble) (self->corner[0] + cx) * self->cell;
			const gdouble wz = (gdouble) (self->corner[1] + cz) * self->cell;
			gdouble       e;

			if (b < 0.05f)
				continue;
			e = b / ((wx - x) * (wx - x) + (wz - z) * (wz - z) + 4.0);
			sum += e;
			px += e * wx;
			pz += e * wz;
		}
	if (sum > 0.0)
	{
		out_place[0] = (gfloat) (px / sum);
		out_place[1] = sea_level (self);
		out_place[2] = (gfloat) (pz / sum);
	}
	return (gfloat) sum;
}
