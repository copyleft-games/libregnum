/* lrg-pixel-cleanup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-pixel-cleanup.h"
#include "lrg-palette.h"
#include "lrg-pixelart-private.h"

#include <math.h>
#include <stdlib.h>

G_DEFINE_BOXED_TYPE (LrgPixelGrid, lrg_pixel_grid, lrg_pixel_grid_copy, lrg_pixel_grid_free)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPixelVote, lrg_pixel_vote,
	V (LRG_PIXEL_VOTE_MAJORITY, "majority")
	V (LRG_PIXEL_VOTE_MEDIAN, "median")
	V (LRG_PIXEL_VOTE_CENTER, "center"))

LRG_PIXELART_DEFINE_ENUM (LrgPixelOutline, lrg_pixel_outline,
	V (LRG_PIXEL_OUTLINE_NONE, "none")
	V (LRG_PIXEL_OUTLINE_OUTER, "outer")
	V (LRG_PIXEL_OUTLINE_INNER, "inner")
	V (LRG_PIXEL_OUTLINE_SELECTIVE_OUTER, "selective-outer")
	V (LRG_PIXEL_OUTLINE_SELECTIVE_INNER, "selective-inner"))

LRG_PIXELART_DEFINE_FLAGS (LrgPixelCleanupFlags, lrg_pixel_cleanup_flags,
	V (LRG_PIXEL_CLEANUP_NONE, "none")
	V (LRG_PIXEL_CLEANUP_BACKGROUND, "background")
	V (LRG_PIXEL_CLEANUP_ALPHA, "alpha")
	V (LRG_PIXEL_CLEANUP_ORPHANS, "orphans")
	V (LRG_PIXEL_CLEANUP_JAGGIES, "jaggies")
	V (LRG_PIXEL_CLEANUP_ALL, "all"))
#undef V

/* right, down, left, up, then the corners */
static const gint around[8][2] = {
	{ 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 }
};

static gboolean
open_image (GrlImage  *image,
            guint8   **px,
            gint      *w,
            gint      *h)
{
	*px = grl_image_get_pixels (image, NULL);
	*w = grl_image_get_width (image);
	*h = grl_image_get_height (image);
	return *px != NULL && *w > 0 && *h > 0;
}

/* ==========================================================================
 * The grid
 * ========================================================================== */

static void
grid_count_cells (gdouble  size,
                  gdouble  offset,
                  gint     length,
                  gdouble *first,
                  gint    *n)
{
	/* a partial cell at either end counts when it is at least half there */
	gdouble start = offset >= size * 0.5 ? offset - size : offset;

	*first = start;
	*n = MAX ((gint) floor ((length - start) / size + 0.5), 1);
}

LrgPixelGrid *
lrg_pixel_grid_new (gdouble size,
                    gdouble offset_x,
                    gdouble offset_y,
                    gint    image_width,
                    gint    image_height)
{
	LrgPixelGrid *self;
	gdouble first;

	g_return_val_if_fail (isfinite (size) && size >= 1.0, NULL);
	g_return_val_if_fail (isfinite (offset_x) && isfinite (offset_y), NULL);
	g_return_val_if_fail (image_width > 0 && image_height > 0, NULL);

	self = g_new0 (LrgPixelGrid, 1);
	self->size = size;
	self->offset_x = offset_x - floor (offset_x / size) * size;
	self->offset_y = offset_y - floor (offset_y / size) * size;
	self->confidence = 1.0;
	grid_count_cells (size, self->offset_x, image_width, &first, &self->columns);
	grid_count_cells (size, self->offset_y, image_height, &first, &self->rows);
	return self;
}

LrgPixelGrid *
lrg_pixel_grid_copy (const LrgPixelGrid *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_memdup2 (self, sizeof *self);
}

void
lrg_pixel_grid_free (LrgPixelGrid *self)
{
	g_free (self);
}

/* how different two neighbouring pixels are, 0 to 765 */
static gint
pixel_step (const guint8 *a,
            const guint8 *b)
{
	gint d = ABS ((gint) a[0] - b[0]) + ABS ((gint) a[1] - b[1]) + ABS ((gint) a[2] - b[2]);

	return d * MIN (a[3], b[3]) / 255 + 3 * ABS ((gint) a[3] - b[3]);
}

/*
 * How much the picture changes across each grid position: entry i is the
 * sum of the differences between lines i - 1 and i.  Small differences are
 * compression noise and are left out.
 */
static gdouble *
edge_profile (const guint8 *px,
              gint          w,
              gint          h,
              gboolean      vertical,
              gdouble      *total)
{
	gint n = vertical ? h : w;
	gint m = vertical ? w : h;
	gsize step = vertical ? (gsize) w * 4 : 4;
	gsize across = vertical ? 4 : (gsize) w * 4;
	gdouble *profile = g_new0 (gdouble, (gsize) n + 1);
	gint i;
	gint k;

	*total = 0.0;
	for (i = 1; i < n; i++)
	{
		guint64 sum = 0;

		for (k = 0; k < m; k++)
		{
			const guint8 *b = px + (gsize) i * step + (gsize) k * across;
			gint d = pixel_step (b - step, b);

			if (d > 36)
				sum += (guint64) d;
		}
		profile[i] = (gdouble) sum;
		*total += (gdouble) sum;
	}
	return profile;
}

/* An edge as wide as a blur made it */
typedef struct
{
	gdouble at;         /* its middle: the border between pixels AT - 1 and AT */
	gint    height;     /* how different its two sides are */
} Edge;

/*
 * The edges along one line of N pixels, STEP bytes apart; returns how many
 * were put in EDGES (at most N).  Smooth scaling turns the border of a cell
 * into several small steps the same way; they are one edge again here, in
 * the middle of the steps.
 */
static gint
find_edges (const guint8 *px,
            gint          n,
            gsize         step,
            Edge         *edges)
{
	gint count = 0;
	gint i = 1;

	while (i < n)
	{
		const guint8 *from = px + (gsize) (i - 1) * step;
		gint way[4] = { 0, 0, 0, 0 };
		gdouble weight = 0.0;
		gdouble sum = 0.0;
		gint peak = 0;
		gint last = 0;
		gint first = i;
		gint height;

		for (; i < n && i - first < 40; i++)
		{
			const guint8 *p = px + (gsize) (i - 1) * step;
			const guint8 *q = p + step;
			gint size = pixel_step (p, q);
			gint along = 0;
			guint c;

			for (c = 0; c < 4; c++)
				along += way[c] * ((gint) q[c] - p[c]);
			/* flat, turning back, or rising again after the edge had passed */
			if (size < 6 || (i > first && along <= 0)
			    || (last * 5 < peak * 3 && size * 2 > last * 3))
				break;
			for (c = 0; c < 4; c++)
				way[c] += (gint) q[c] - p[c];
			sum += (gdouble) i * size;
			weight += size;
			peak = MAX (peak, size);
			last = size;
		}
		if (i == first)
		{
			i++;
			continue;
		}
		height = pixel_step (from, px + (gsize) (i - 1) * step);
		if (height <= 36)
			continue;
		edges[count].at = sum / weight;
		edges[count++].height = height;
	}
	return count;
}

/* edge_profile() of the edges find_edges() sees */
static gdouble *
blurred_profile (const guint8 *px,
                 gint          w,
                 gint          h,
                 gboolean      vertical,
                 gdouble      *total)
{
	gint n = vertical ? h : w;
	gint m = vertical ? w : h;
	gsize step = vertical ? (gsize) w * 4 : 4;
	gsize across = vertical ? 4 : (gsize) w * 4;
	gdouble *profile = g_new0 (gdouble, (gsize) n + 1);
	g_autofree Edge *edges = g_new (Edge, n);
	gint k;

	*total = 0.0;
	for (k = 0; k < m; k++)
	{
		gint count = find_edges (px + (gsize) k * across, n, step, edges);
		gint i;

		for (i = 0; i < count; i++)
		{
			gint at = (gint) edges[i].at;
			gdouble part = edges[i].at - at;

			profile[at] += edges[i].height * (1.0 - part);
			profile[at + 1] += edges[i].height * part;
			*total += edges[i].height;
		}
	}
	return profile;
}

/* the share of the edges on lines OFFSET, OFFSET + SIZE, ..., at the best
 * whole offset */
static gdouble
exact_coverage (const gdouble *profile,
                gint           n,
                gdouble        total,
                gint           size,
                gint          *offset)
{
	gdouble best = 0.0;
	gint o;

	*offset = 0;
	if (total <= 0.0)
		return 1.0;
	for (o = 0; o < size; o++)
	{
		gdouble sum = 0.0;
		gint i;

		for (i = o; i < n; i += size)
			sum += profile[i];
		if (sum > best)
		{
			best = sum;
			*offset = o;
		}
	}
	return best / total;
}

/*
 * A profile seen through windows of several widths.  Large cells may have
 * wide, blurred and wandering borders; small ones need a narrow window, or
 * everything would lie near some line.  Entry q of a level is the edges
 * around position q / 4, fully counted up to half the reach away and not at
 * all beyond it.
 */
#define SUBPIXELS (4)

static const gdouble window_reach[] = { 1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0 };

static int
compare_doubles (const void *a,
                 const void *b)
{
	gdouble x = *(const gdouble *) a;
	gdouble y = *(const gdouble *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

typedef struct
{
	gdouble *smooth[G_N_ELEMENTS (window_reach)];
	/* the same of a profile that is 1 everywhere, by the quarter pixel */
	gdouble  even[G_N_ELEMENTS (window_reach)][SUBPIXELS];
	gint     n;          /* image pixels covered */
	gdouble  total;
} Search;

static guint
window_level (gdouble size)
{
	guint level = 0;

	while (level + 1 < G_N_ELEMENTS (window_reach) && window_reach[level + 1] <= size / 8.0)
		level++;
	return level;
}

/* the share of all positions within the windows of a grid */
static gdouble
window_share (gdouble size)
{
	return 1.5 * window_reach[window_level (size)] / size;
}

static void
search_init (Search        *s,
             const gdouble *raw,
             gint           length,
             gint           limit)
{
	g_autofree gdouble *profile = NULL;
	gdouble floor_level;
	gint start;
	guint level;
	gint q;

	s->n = MIN (length, limit);
	start = (length - s->n) / 2;
	/* noise is the same everywhere: what the quiet third of the positions
	 * has does not come from edges */
	profile = g_memdup2 (raw + start, (gsize) s->n * sizeof (gdouble));
	qsort (profile, (gsize) s->n, sizeof (gdouble), compare_doubles);
	floor_level = profile[s->n * 3 / 10];
	s->total = 0.0;
	for (q = 0; q < s->n; q++)
	{
		profile[q] = MAX (raw[start + q] - floor_level, 0.0);
		/* part of the noise counts as edges off the grid, or the little left
		 * of an image that is all noise would look like a picture */
		s->total += profile[q] + 0.25 * MIN (raw[start + q], floor_level);
	}
	for (level = 0; level < G_N_ELEMENTS (window_reach); level++)
	{
		gdouble reach = window_reach[level];

		for (q = 0; q < SUBPIXELS; q++)
		{
			gint i;

			s->even[level][q] = 0.0;
			for (i = -16; i <= 16; i++)
			{
				gdouble d = fabs ((gdouble) q / SUBPIXELS - i) / reach;

				if (d < 1.0)
					s->even[level][q] += d <= 0.5 ? 1.0 : 2.0 - 2.0 * d;
			}
		}
		s->smooth[level] = g_new0 (gdouble, (gsize) s->n * SUBPIXELS + 1);
		for (q = 0; q <= s->n * SUBPIXELS; q++)
		{
			gdouble at = (gdouble) q / SUBPIXELS;
			gint last = MIN ((gint) (at + reach), s->n - 1);
			gint i;

			for (i = MAX ((gint) ceil (at - reach), 0); i <= last; i++)
			{
				gdouble d = fabs (at - i) / reach;

				s->smooth[level][q] += profile[i] * (d <= 0.5 ? 1.0 : 2.0 - 2.0 * d);
			}
		}
	}
}

static void
search_clear (Search *s)
{
	guint level;

	for (level = 0; level < G_N_ELEMENTS (window_reach); level++)
		g_free (s->smooth[level]);
}

/*
 * The best offset for a size.  Its score is the share of the edges near the
 * lines less the share of all positions that are near them.
 */
static gdouble
search_offset (const Search *s,
               gdouble       size,
               gdouble      *offset,
               gdouble      *coverage)
{
	guint level = window_level (size);
	const gdouble *smooth = s->smooth[level];
	const gdouble *even = s->even[level];
	gdouble best = 0.0;
	gint steps = (gint) (size * SUBPIXELS);
	gdouble advance = size * SUBPIXELS;
	gint limit = s->n * SUBPIXELS;
	gint first = 0;
	gint last = 0;
	gint o;

	*offset = 0.0;
	*coverage = 0.0;
	if (s->total <= 0.0)
		return 0.0;
	for (o = 0; o < steps; o++)
	{
		gdouble sum = 0.0;
		gdouble chance = 0.0;
		gdouble score;
		gdouble p;

		for (p = o + 0.5; p < limit; p += advance)
		{
			sum += smooth[(gint) p];
			chance += even[(guint) (gint) p % SUBPIXELS];
		}
		score = sum / s->total - chance / s->n;
		if (score > best + 1e-9)
		{
			best = score;
			*coverage = sum / s->total;
			first = last = o;
		}
		else if (score >= best - 1e-9 && last == o - 1)
			last = o;      /* a run of equally good ones: take its middle */
	}
	*offset = (gdouble) (first + last) * 0.5 / SUBPIXELS;
	return best;
}

/*
 * The best size between LO and HI.  From one size to the next the last line
 * moves by a quarter of a pixel.
 */
static gdouble
search_size (const Search *x,
             const Search *y,
             gdouble       lo,
             gdouble       hi,
             gdouble      *best_size,
             gdouble      *best_x,
             gdouble      *best_y,
             gdouble      *best_coverage)
{
	gdouble best = 0.0;
	gdouble axes = (x->total > 0.0 ? 1.0 : 0.0) + (y->total > 0.0 ? 1.0 : 0.0);
	gdouble size;
	gint n = MAX (x->n, y->n);

	if (axes == 0.0)
		return 0.0;
	for (size = lo; size <= hi; size += size * 0.25 / n)
	{
		gdouble ox;
		gdouble oy;
		gdouble cx;
		gdouble cy;
		gdouble score = (search_offset (x, size, &ox, &cx) + search_offset (y, size, &oy, &cy)) / axes;

		if (score > best)
		{
			best = score;
			*best_coverage = (cx + cy) / axes;
			*best_size = size;
			*best_x = ox;
			*best_y = oy;
		}
	}
	return best;
}

/*
 * Whether the cells are full of detail.  A tile map or a brick wall in its
 * real size has strong lines on a grid too, but its cells are pictures; the
 * cells of enlarged art are plain, so strong edges are rare inside them.
 */
static gboolean
cells_have_detail (const guint8 *px,
                   gint          w,
                   gint          h,
                   gdouble       size,
                   gdouble       offset_x,
                   gdouble       offset_y,
                   gboolean      blurred)
{
	gdouble margin = MAX (size * 0.25, 1.0);
	guint64 pairs[2] = { 0, 0 };        /* all, and inside the cells */
	guint64 strong[2] = { 0, 0 };
	g_autofree Edge *edges = g_new (Edge, MAX (w, h));
	guint axis;

	for (axis = 0; axis < 2; axis++)
	{
		gint n = axis == 0 ? w : h;
		gint m = axis == 0 ? h : w;
		gsize step = axis == 0 ? 4 : (gsize) w * 4;
		gsize across = axis == 0 ? (gsize) w * 4 : 4;
		gdouble offset = axis == 0 ? offset_x : offset_y;
		gint i;
		gint k;

#define INSIDE(at) (fabs (((at) - offset) / size - floor (((at) - offset) / size + 0.5)) * size >= margin)
		for (i = 1; i < n; i++)
		{
			pairs[0] += (guint64) m;
			pairs[1] += INSIDE (i) ? (guint64) m : 0;
		}
		for (k = 0; k < m; k++)
		{
			const guint8 *line = px + (gsize) k * across;
			gint count = 0;

			if (blurred)
				count = find_edges (line, n, step, edges);
			else
				for (i = 1; i < n; i++)
				{
					edges[count].at = i;
					edges[count++].height = pixel_step (line + (gsize) (i - 1) * step,
					                                    line + (gsize) i * step);
				}
			for (i = 0; i < count; i++)
			{
				/* twice what compression noise reaches */
				if (edges[i].height <= 72)
					continue;
				strong[0]++;
				strong[1] += INSIDE (edges[i].at);
			}
		}
#undef INSIDE
	}
	return pairs[1] > 0
	       && (gdouble) strong[1] / pairs[1] > 0.5 * (gdouble) strong[0] / pairs[0];
}

/* the grid that explains the edge profiles best, or NULL */
static LrgPixelGrid *
search_grid (const gdouble *px_x,
             const gdouble *px_y,
             gint           w,
             gint           h,
             gint           max_size)
{
	LrgPixelGrid *grid;
	Search sx;
	Search sy;
	gdouble size = 0.0;
	gdouble ox = 0.0;
	gdouble oy = 0.0;
	gdouble score;
	gdouble coverage = 0.0;
	gdouble limit;
	gint s;

	limit = MIN ((gdouble) max_size, MIN (w, h) / 3.0);
	if (limit < 3.0)
		return NULL;
	search_init (&sx, px_x, w, 1024);
	search_init (&sy, px_y, h, 1024);
	score = search_size (&sx, &sy, 2.5, limit, &size, &ox, &oy, &coverage);
	/* Half the true size covers the edges as well.  If the lines of a
	 * multiple still hold nearly all of them, that is the size. */
	for (s = 5; s >= 2 && score > 0.0; s--)
	{
		gdouble multiple = 0.0;
		gdouble mx;
		gdouble my;
		gdouble covered = 0.0;
		gdouble other;

		if (size * s > limit)
			continue;
		other = search_size (&sx, &sy, size * s * 0.99, size * s * 1.01, &multiple, &mx, &my,
		                     &covered);
		if (other <= 0.0 || covered < 0.85 * coverage)
			continue;
		score = other;
		size = multiple;
		ox = mx;
		oy = my;
		break;
	}
	search_clear (&sx);
	search_clear (&sy);
	if (score <= 0.0)
		return NULL;
	if (w > 1024 || h > 1024)
	{
		/* the same again over the whole length, close to the first answer */
		gdouble slack = size * 0.5 / 1024.0;

		search_init (&sx, px_x, w, G_MAXINT);
		search_init (&sy, px_y, h, G_MAXINT);
		score = search_size (&sx, &sy, size - slack, size + slack, &size, &ox, &oy, &coverage);
		search_clear (&sx);
		search_clear (&sy);
	}
	/* against the best a perfect grid of this size scores */
	score /= 1.0 - window_share (size);
	/* by chance a short profile fits some grid quite well */
	if (score < MAX (0.22, 5.0 / sqrt (MIN (MAX (w, h), 1024))))
		return NULL;
	grid = lrg_pixel_grid_new (size, ox, oy, w, h);
	grid->confidence = MIN (score, 1.0);
	return grid;
}

/* whether a pixel looks different from another: what a transparent one hides
 * does not matter */
static gboolean
pixels_differ (const guint8 *a,
               const guint8 *b)
{
	return memcmp (a, b, 4) != 0 && (a[3] != 0 || b[3] != 0);
}

/* The lines that have any change at all between pixels i - 1 and i.  STEP
 * receives the distance all of them are multiples of, 0 when there are less
 * than two, and FIRST the first one, 0 for none. */
static gboolean *
changed_lines (const guint8 *px,
               gint          w,
               gint          h,
               gboolean      vertical,
               gint         *first,
               gint         *step)
{
	gint n = vertical ? h : w;
	gint m = vertical ? w : h;
	gsize along = vertical ? (gsize) w * 4 : 4;
	gsize across = vertical ? 4 : (gsize) w * 4;
	gboolean *changed = g_new0 (gboolean, n);
	gint i;
	gint k;

	*first = 0;
	*step = 0;
	for (i = 1; i < n; i++)
	{
		gint a;

		for (k = 0; k < m && !changed[i]; k++)
		{
			const guint8 *p = px + (gsize) i * along + (gsize) k * across;

			changed[i] = pixels_differ (p - along, p);
		}
		if (!changed[i])
			continue;
		if (*first == 0)
			*first = i;
		/* the greatest common divisor */
		for (a = i - *first; a != 0; )
		{
			gint rest = *step % a;

			*step = a;
			a = rest;
		}
	}
	return changed;
}

/* whether the cells keep both ends of the picture: grid_count_cells() leaves
 * out less than half a cell, which matters when it differs from the next */
static gboolean
keeps_ends (const gboolean *changed,
            gint            n,
            gint            offset,
            gint            size)
{
	gint rest = (n - offset) % size;

	return (offset * 2 >= size || !changed[offset])
	       && (rest == 0 || rest * 2 >= size || !changed[n - rest]);
}

/*
 * Whether the picture is drawn on a grid.  A few shapes fit many of them:
 * between its first and its last line a grid needs edges on others, too.
 * Counts the lines between them and those that have edges, which must be at
 * least LEAST.
 */
static void
count_used_lines (const gdouble *profile,
                  gint           n,
                  gdouble        size,
                  gdouble        offset,
                  gint          *lines,
                  gint          *used)
{
	gint count = MAX ((gint) ceil ((n - offset) / size), 0);
	g_autofree gdouble *sums = g_new0 (gdouble, (gsize) count + 1);
	gdouble most = 0.0;
	gint first = -1;
	gint last = -1;
	gint i;

	for (i = 1; i < n; i++)
	{
		gint k = (gint) floor ((i - offset) / size + 0.5);

		if (k >= 0 && k <= count && fabs (offset + k * size - i) <= MAX (size * 0.25, 1.0))
			sums[k] += profile[i];
	}
	for (i = 0; i <= count; i++)
		most = MAX (most, sums[i]);
	for (i = 0; i <= count; i++)
		if (sums[i] > most * 0.02)
		{
			first = first < 0 ? i : first;
			last = i;
		}
	for (i = first + 1; first >= 0 && i < last; i++)
	{
		(*lines)++;
		*used += sums[i] > most * 0.02;
	}
}

static gboolean
is_drawn_on (const LrgPixelGrid *grid,
             const gdouble      *profile_x,
             const gdouble      *profile_y,
             gint                w,
             gint                h,
             gint                least)
{
	gint lines = 0;
	gint used = 0;

	count_used_lines (profile_x, w, grid->size, grid->offset_x, &lines, &used);
	count_used_lines (profile_y, h, grid->size, grid->offset_y, &lines, &used);
	return used >= least && used * 3 >= lines;
}

LrgPixelGrid *
lrg_pixel_detect_grid (GrlImage *image,
                       gint      max_size)
{
	g_autofree gdouble *px_x = NULL;
	g_autofree gdouble *px_y = NULL;
	g_autofree gdouble *smooth_x = NULL;
	g_autofree gdouble *smooth_y = NULL;
	g_autofree gboolean *changed_x = NULL;
	g_autofree gboolean *changed_y = NULL;
	LrgPixelGrid *grid = NULL;
	guint8 *px;
	gint first_x;
	gint first_y;
	gint step_x;
	gint step_y;
	gdouble total_x;
	gdouble total_y;
	gint blurred;
	gint w;
	gint h;
	gint s;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);

	if (!open_image (image, &px, &w, &h))
		return NULL;
	max_size = MIN (CLAMP (max_size, 2, 256), MAX (w, h) / 2);

	/* clean enlargements: the largest grid whose cells are all of one colour,
	 * so that nothing is lost.  Only a picture that clearly follows the grid may
	 * lose the slivers of cells that were cut off at its border. */
	changed_x = changed_lines (px, w, h, FALSE, &first_x, &step_x);
	changed_y = changed_lines (px, w, h, TRUE, &first_y, &step_y);
	if (first_x == 0 && first_y == 0)
		return NULL;
	px_x = edge_profile (px, w, h, FALSE, &total_x);
	px_y = edge_profile (px, w, h, TRUE, &total_y);
	for (s = max_size; s >= 2; s--)
	{
		if (step_x % s != 0 || step_y % s != 0)
			continue;
		grid = lrg_pixel_grid_new (s, first_x % s, first_y % s, w, h);
		if ((keeps_ends (changed_x, w, first_x % s, s) && keeps_ends (changed_y, h, first_y % s, s))
		    || is_drawn_on (grid, px_x, px_y, w, h, 4))
			return grid;
		g_clear_pointer (&grid, lrg_pixel_grid_free);
	}
	if (total_x + total_y <= 0.0)
		return NULL;

	/* the same with a little noise */
	for (s = max_size; s >= 2; s--)
	{
		gint ix;
		gint iy;
		gdouble cx = exact_coverage (px_x, w, total_x, s, &ix);
		gdouble cy = cx >= 0.998 ? exact_coverage (px_y, h, total_y, s, &iy) : 0.0;

		if (cy < 0.998)
			continue;
		grid = lrg_pixel_grid_new (s, ix, iy, w, h);
		grid->confidence = MIN (cx, cy);
		if (is_drawn_on (grid, px_x, px_y, w, h, 1))
			return grid;
		g_clear_pointer (&grid, lrg_pixel_grid_free);
	}

	/* the edges that smooth scaling has spread, put together again; or else
	 * every step by itself */
	for (blurred = 1; blurred >= 0; blurred--)
	{
		if (blurred)
		{
			smooth_x = blurred_profile (px, w, h, FALSE, &total_x);
			smooth_y = blurred_profile (px, w, h, TRUE, &total_y);
		}
		grid = search_grid (blurred ? smooth_x : px_x, blurred ? smooth_y : px_y, w, h, max_size);
		if (grid != NULL
		    && is_drawn_on (grid, blurred ? smooth_x : px_x, blurred ? smooth_y : px_y, w, h, 1)
		    && !cells_have_detail (px, w, h, grid->size, grid->offset_x, grid->offset_y, blurred))
			return grid;
		g_clear_pointer (&grid, lrg_pixel_grid_free);
	}
	return NULL;
}

/* the N + 1 borders of the cells along one side */
static gint *
grid_lines (const LrgPixelGrid *grid,
            gdouble             offset,
            gint                n,
            gint                length,
            const gdouble      *profile)
{
	gint *lines = g_new (gint, (gsize) n + 1);
	gdouble first;
	gint count;
	gint k;

	grid_count_cells (grid->size, offset, length, &first, &count);
	for (k = 0; k <= n; k++)
		lines[k] = (gint) CLAMP (floor (first + k * grid->size + 0.5), 0.0, (gdouble) length);

	if (profile != NULL && grid->size >= 3.0 && grid->size <= length && n >= 2)
	{
		/* Each line may move to an edge near it; keeping the cells even
		 * pulls against that.  Best path over all lines at once. */
		gint reach = MAX ((gint) (grid->size * 0.45), 1);
		gint wide = reach * 2 + 1;
		g_autofree gdouble *cost = g_new (gdouble, (gsize) (n + 1) * wide);
		g_autofree gint *from = g_new0 (gint, (gsize) (n + 1) * wide);
		gdouble mean = 0.0;
		gdouble least = G_MAXDOUBLE;
		gint at = 0;
		gint i;
		gint j;

		for (i = 0; i < length; i++)
			mean += profile[i];
		mean = MAX (mean / n, 1e-9);
		for (k = 0; k <= n; k++)
			for (i = 0; i < wide; i++)
			{
				gint x = lines[k] + i - reach;
				gdouble *c = &cost[(gsize) k * wide + i];
				gdouble gain = x > 0 && x < length ? MIN (profile[x] / mean, 3.0) : 0.0;
				gdouble best = 0.0;

				/* the outer borders stay */
				if ((k == 0 || k == n || x < 0 || x > length) && i != reach)
				{
					*c = 1e12;
					continue;
				}
				if (k > 0)
				{
					best = G_MAXDOUBLE;
					for (j = 0; j < wide; j++)
					{
						gdouble gap = x - (lines[k - 1] + j - reach);
						gdouble uneven = (gap - grid->size) / grid->size;
						gdouble v = cost[(gsize) (k - 1) * wide + j];

						if (gap < 1.0)
							continue;
						v += 3.0 * uneven * uneven;
						if (v < best)
						{
							best = v;
							from[(gsize) k * wide + i] = j;
						}
					}
				}
				*c = MIN (best, 1e12) - gain;
			}
		for (i = 0; i < wide; i++)
			if (cost[(gsize) n * wide + i] < least)
			{
				least = cost[(gsize) n * wide + i];
				at = i;
			}
		if (least < 1e11)
			for (k = n; k >= 0; k--)
			{
				i = at;
				at = from[(gsize) k * wide + i];
				lines[k] = CLAMP (lines[k] + i - reach, 0, length);
			}
	}
	return lines;
}

static int
compare_u32 (const void *a,
             const void *b)
{
	guint32 x = *(const guint32 *) a;
	guint32 y = *(const guint32 *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

/* the longest run in a sorted list */
static guint32
most_common (const guint32 *v,
             guint          n,
             guint         *out_count)
{
	guint32 best = v[0];
	guint count = 0;
	guint run = 0;
	guint i;

	for (i = 0; i < n; i++)
	{
		run = i > 0 && v[i] == v[i - 1] ? run + 1 : 1;
		if (run > count)
		{
			count = run;
			best = v[i];
		}
	}
	if (out_count != NULL)
		*out_count = count;
	return best;
}

/* similar colours together: the upper four bits of each channel, the bin
 * centred so that black and white do not split */
static guint32
coarse_key (guint32 v)
{
	guint8 c[4];

	_lrg_pixel_put (c, v);
	if (c[3] < 128)
		return 0;
	return 0x1000u | ((((guint) c[0] + 8) >> 4) << 16) | ((((guint) c[1] + 8) >> 4) << 21)
	       | ((((guint) c[2] + 8) >> 4) << 26);
}

static void
vote_cell (const guint8 *px,
           gint          w,
           gint          x0,
           gint          y0,
           gint          x1,
           gint          y1,
           LrgPixelVote  vote,
           guint32      *scratch,
           guint32      *scratch2,
           guint8       *out)
{
	guint n = 0;
	guint k = 0;
	guint count = 0;
	gboolean plain = TRUE;
	guint32 key;
	guint i;
	gint x;
	gint y;

	if (vote == LRG_PIXEL_VOTE_CENTER)
	{
		memcpy (out, px + ((gsize) ((y0 + y1) / 2) * w + (x0 + x1) / 2) * 4, 4);
		return;
	}
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
		{
			const guint8 *p = px + ((gsize) y * w + x) * 4;

			plain = plain && !pixels_differ (p, px + ((gsize) y0 * w + x0) * 4);
			scratch[n++] = _lrg_pixel_get (p);
		}
	/* nothing to vote about, and faint colours stay */
	if (plain)
	{
		memcpy (out, px + ((gsize) y0 * w + x0) * 4, 4);
		return;
	}
	if (vote == LRG_PIXEL_VOTE_MEDIAN)
	{
		guint visible = 0;
		guint c;

		for (i = 0; i < n; i++)
		{
			_lrg_pixel_put (out, scratch[i]);
			visible += out[3] >= 128;
		}
		if (visible * 2 < n)
		{
			memset (out, 0, 4);
			return;
		}
		for (c = 0; c < 4; c++)
		{
			guint8 p[4];
			guint histogram[256];
			guint seen = 0;

			memset (histogram, 0, sizeof histogram);
			for (i = 0; i < n; i++)
			{
				_lrg_pixel_put (p, scratch[i]);
				if (p[3] >= 128)
					histogram[p[c]]++;
			}
			for (i = 0; i < 255; i++)
			{
				seen += histogram[i];
				if (seen * 2 > visible)
					break;
			}
			out[c] = (guint8) i;
		}
		return;
	}
	for (i = 0; i < n; i++)
		scratch2[i] = coarse_key (scratch[i]);
	qsort (scratch2, n, sizeof (guint32), compare_u32);
	key = most_common (scratch2, n, NULL);
	if (key == 0)
	{
		memset (out, 0, 4);
		return;
	}
	for (i = 0; i < n; i++)
		if (coarse_key (scratch[i]) == key)
			scratch2[k++] = scratch[i];
	qsort (scratch2, k, sizeof (guint32), compare_u32);
	_lrg_pixel_put (out, most_common (scratch2, k, &count));
	if (count * 3 < k)
	{
		/* noise: no colour stands out, so the average is nearer the truth
		 * than any single pixel */
		guint sum[4] = { 0, 0, 0, 0 };
		guint c;

		for (i = 0; i < k; i++)
		{
			guint8 p[4];

			_lrg_pixel_put (p, scratch2[i]);
			for (c = 0; c < 4; c++)
				sum[c] += p[c];
		}
		for (c = 0; c < 4; c++)
			out[c] = (guint8) ((sum[c] + k / 2) / k);
	}
}

GrlImage *
lrg_pixel_snap_to_grid (GrlImage           *image,
                        const LrgPixelGrid *grid,
                        LrgPixelVote        vote,
                        gboolean            adaptive)
{
	g_autofree gdouble *profile_x = NULL;
	g_autofree gdouble *profile_y = NULL;
	g_autofree gint *xs = NULL;
	g_autofree gint *ys = NULL;
	guint8 *px;
	guint8 *out;
	gdouble total;
	gint w;
	gint h;
	gint x;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
	g_return_val_if_fail (grid != NULL && grid->size >= 1.0, NULL);
	g_return_val_if_fail (grid->columns > 0 && grid->rows > 0, NULL);
	g_return_val_if_fail (grid->columns <= 65536 && grid->rows <= 65536, NULL);

	if (!open_image (image, &px, &w, &h))
		return NULL;
	/* the fields can be written: no more cells than the image has pixels */
	if (grid->columns > w + 1 || grid->rows > h + 1
	    || !isfinite (grid->size) || !isfinite (grid->offset_x) || !isfinite (grid->offset_y))
		return NULL;
	if (adaptive)
	{
		profile_x = blurred_profile (px, w, h, FALSE, &total);
		profile_y = blurred_profile (px, w, h, TRUE, &total);
	}
	xs = grid_lines (grid, grid->offset_x, grid->columns, w, profile_x);
	ys = grid_lines (grid, grid->offset_y, grid->rows, h, profile_y);
	out = g_malloc0 ((gsize) grid->columns * grid->rows * 4);
	for (y = 0; y < grid->rows; y++)
		for (x = 0; x < grid->columns; x++)
		{
			g_autofree guint32 *scratch = NULL;
			gint x0 = MIN (xs[x], w - 1);
			gint y0 = MIN (ys[y], h - 1);
			gint x1 = CLAMP (xs[x + 1], x0 + 1, w);
			gint y1 = CLAMP (ys[y + 1], y0 + 1, h);
			gint in_x = (x1 - x0) >= 4 ? (x1 - x0) / 5 : 0;
			gint in_y = (y1 - y0) >= 4 ? (y1 - y0) / 5 : 0;
			gsize n;

			/* blurred edges are no voters */
			if ((x1 - x0) >= 4)
				in_x = MAX (in_x, 1);
			if ((y1 - y0) >= 4)
				in_y = MAX (in_y, 1);
			x0 += in_x;
			x1 -= in_x;
			y0 += in_y;
			y1 -= in_y;
			n = (gsize) (x1 - x0) * (gsize) (y1 - y0);
			scratch = g_new (guint32, n * 2);
			vote_cell (px, w, x0, y0, x1, y1, vote, scratch, scratch + n,
			           out + ((gsize) y * grid->columns + x) * 4);
		}
	return _lrg_pixel_image_take (grid->columns, grid->rows, out);
}

/* ==========================================================================
 * Pixels
 * ========================================================================== */

guint
lrg_pixel_threshold_alpha (GrlImage *image,
                           guint8    threshold)
{
	guint changed = 0;
	guint8 *px;
	gint w;
	gint h;
	gsize i;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);

	if (!open_image (image, &px, &w, &h))
		return 0;
	for (i = 0; i < (gsize) w * h; i++)
	{
		guint8 *p = px + i * 4;

		if (p[3] == 255 || p[3] == 0)
			continue;
		if (p[3] < threshold)
			memset (p, 0, 4);
		else
			p[3] = 255;
		changed++;
	}
	return changed;
}

guint
lrg_pixel_remove_orphans (GrlImage *image,
                          guint     max_pixels,
                          gfloat    max_distance)
{
	g_autofree guint8 *old = NULL;
	g_autofree guint8 *seen = NULL;
	g_autoptr(GArray) group = NULL;
	guint changed = 0;
	guint8 *px;
	gint w;
	gint h;
	gint i;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);

	if (!open_image (image, &px, &w, &h) || max_pixels == 0)
		return 0;
	old = g_memdup2 (px, (gsize) w * h * 4);
	seen = g_malloc0 ((gsize) w * h);
	group = g_array_new (FALSE, FALSE, sizeof (gint));
	for (i = 0; i < w * h; i++)
	{
		guint32 colors[16];
		guint counts[16];
		guint n_colors = 0;
		guint best = 0;
		guint at;
		guint k;

		if (seen[i] != 0)
			continue;
		g_array_set_size (group, 0);
		g_array_append_val (group, i);
		seen[i] = 1;
		for (at = 0; at < group->len; at++)
		{
			gint c = g_array_index (group, gint, at);

			for (k = 0; k < 8; k++)
			{
				gint nx = c % w + around[k][0];
				gint ny = c / w + around[k][1];
				gint j = ny * w + nx;

				if (nx < 0 || ny < 0 || nx >= w || ny >= h)
					continue;
				if (_lrg_pixel_same (old + (gsize) j * 4, old + (gsize) i * 4))
				{
					if (seen[j] == 0)
					{
						seen[j] = 1;
						g_array_append_val (group, j);
					}
				}
				else if (group->len <= max_pixels && k < 4)
				{
					guint32 v = old[(gsize) j * 4 + 3] == 0 ? 0 : _lrg_pixel_get (old + (gsize) j * 4);
					guint q;

					for (q = 0; q < n_colors && colors[q] != v; q++)
						;
					if (q == n_colors && n_colors < G_N_ELEMENTS (colors))
					{
						colors[n_colors] = v;
						counts[n_colors++] = 0;
					}
					if (q < n_colors)
						counts[q]++;
				}
			}
		}
		if (group->len > max_pixels || n_colors == 0)
			continue;
		for (k = 1; k < n_colors; k++)
			if (counts[k] > counts[best])
				best = k;
		{
			guint8 to[4];

			_lrg_pixel_put (to, colors[best]);
			if (_lrg_pixel_distance (to, old + (gsize) i * 4) > max_distance)
				continue;
			for (at = 0; at < group->len; at++)
				memcpy (px + (gsize) g_array_index (group, gint, at) * 4, to, 4);
			changed += group->len;
		}
	}
	return changed;
}

/* whether (x, y) is inside and equal to P */
static gboolean
is_like (const guint8 *px,
         gint          w,
         gint          h,
         gint          x,
         gint          y,
         const guint8 *p)
{
	return x >= 0 && y >= 0 && x < w && y < h
	       && _lrg_pixel_same (px + ((gsize) y * w + x) * 4, p);
}

/* a stair's spare corner pixel: returns the colour to give it, or NULL */
static const guint8 *
stair_corner (const guint8 *px,
              gint          w,
              gint          h,
              gint          x,
              gint          y)
{
	const guint8 *p = px + ((gsize) y * w + x) * 4;
	gboolean like[4];
	guint count = 0;
	guint a;
	guint side;

	for (a = 0; a < 4; a++)
	{
		like[a] = is_like (px, w, h, x + around[a][0], y + around[a][1], p);
		count += like[a];
	}
	if (count != 2 || like[0] == like[2])
		return NULL;
	for (a = 0; a < 4; a++)
	{
		guint b = (a + 1) % 4;

		if (!like[a] || !like[b])
			continue;
		/* inside a filled area the pixel between the arms is the same */
		if (is_like (px, w, h, x + around[a][0] + around[b][0], y + around[a][1] + around[b][1], p))
			return NULL;
		for (side = 0; side < 2; side++)
		{
			const gint *u = around[side == 0 ? a : b];
			const gint *v = around[side == 0 ? b : a];
			const guint8 *out;

			/* one arm is a single pixel, from where the line goes on away
			 * from the other arm: a step, not a corner */
			if (is_like (px, w, h, x + 2 * u[0], y + 2 * u[1], p)
			    || !is_like (px, w, h, x + u[0] - v[0], y + u[1] - v[1], p))
				continue;
			if (x - u[0] >= 0 && y - u[1] >= 0 && x - u[0] < w && y - u[1] < h)
				out = px + ((gsize) (y - u[1]) * w + x - u[0]) * 4;
			else if (x - v[0] >= 0 && y - v[1] >= 0 && x - v[0] < w && y - v[1] < h)
				out = px + ((gsize) (y - v[1]) * w + x - v[0]) * 4;
			else
				return NULL;
			return out;
		}
	}
	return NULL;
}

/* a pixel out of line with a straight edge: returns the colour for it */
static const guint8 *
edge_bump (const guint8 *px,
           gint          w,
           gint          h,
           gint          x,
           gint          y)
{
	const guint8 *p = px + ((gsize) y * w + x) * 4;
	guint a;

	for (a = 0; a < 4; a++)
	{
		const gint *u = around[a];
		const gint *v = around[(a + 1) % 4];
		const guint8 *other;
		gint k;

		/* U leads to the pixels like P, everything else around is OTHER */
		if (!is_like (px, w, h, x + u[0], y + u[1], p))
			continue;
		if (x + v[0] < 0 || y + v[1] < 0 || x + v[0] >= w || y + v[1] >= h)
			continue;
		other = px + ((gsize) (y + v[1]) * w + x + v[0]) * 4;
		if (_lrg_pixel_same (other, p) || !is_like (px, w, h, x - u[0], y - u[1], other))
			continue;
		for (k = -2; k <= 2; k++)
			if (!is_like (px, w, h, x + u[0] + k * v[0], y + u[1] + k * v[1], p)
			    || (k != 0 && !is_like (px, w, h, x + k * v[0], y + k * v[1], other)))
				break;
		if (k == 3)
			return other;
	}
	return NULL;
}

guint
lrg_pixel_fix_jaggies (GrlImage *image,
                       gboolean  smooth_edges)
{
	guint changed = 0;
	guint8 *px;
	gint w;
	gint h;
	gint x;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);

	if (!open_image (image, &px, &w, &h))
		return 0;
	/* in place, so that taking one corner keeps its neighbours in the line */
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			guint8 *p = px + ((gsize) y * w + x) * 4;
			const guint8 *to = p[3] != 0 ? stair_corner (px, w, h, x, y) : NULL;

			if (to == NULL && smooth_edges)
				to = edge_bump (px, w, h, x, y);
			if (to != NULL)
			{
				_lrg_pixel_put (p, _lrg_pixel_get (to));
				changed++;
			}
		}
	return changed;
}

/* how many line pixels lie in a row through (x, y), counted to 128 each way */
static gint
line_run (const guint8 *line,
          gint          w,
          gint          h,
          gint          x,
          gint          y,
          gint          dx,
          gint          dy)
{
	gint n = 1;
	gint side;
	gint k;

	for (side = -1; side <= 1; side += 2)
		for (k = 1; k <= 128; k++)
		{
			gint nx = x + k * side * dx;
			gint ny = y + k * side * dy;

			if (nx < 0 || ny < 0 || nx >= w || ny >= h || line[(gsize) ny * w + nx] == 0)
				break;
			n++;
		}
	return n;
}

/* whether a line pixel can go without breaking or shortening the line */
static gboolean
is_spare (const guint8 *mask,
          gint          w,
          gint          h,
          gint          x,
          gint          y)
{
	/* clockwise from north */
	static const gint ring[8][2] = {
		{ 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }
	};
	gboolean p[8];
	guint set = 0;
	guint turns = 0;
	guint k;

	for (k = 0; k < 8; k++)
	{
		gint nx = x + ring[k][0];
		gint ny = y + ring[k][1];

		p[k] = nx >= 0 && ny >= 0 && nx < w && ny < h && mask[(gsize) ny * w + nx] != 0;
		set += p[k];
	}
	for (k = 0; k < 8; k++)
		turns += !p[k] && p[(k + 1) % 8];
	return set >= 2 && turns == 1;
}

/* SUMS[(y + 1) * (w + 1) + x + 1] is the number of pixels with something in
 * MASK in the rectangle from the corner to (x, y) */
static void
sum_mask (const guint8 *mask,
          gint          w,
          gint          h,
          guint        *sums)
{
	gsize stride = (gsize) w + 1;
	gint x;
	gint y;

	memset (sums, 0, stride * sizeof (guint));
	for (y = 0; y < h; y++)
	{
		guint *row = sums + ((gsize) y + 1) * stride;

		row[0] = 0;
		for (x = 0; x < w; x++)
			row[x + 1] = row[x + 1 - (gssize) stride] + row[x] - row[x - (gssize) stride]
			             + (mask[(gsize) y * w + x] != 0);
	}
}

/* from (x0, y0) up to but not including (x1, y1) */
static guint
sum_in (const guint *sums,
        gint         w,
        gint         x0,
        gint         y0,
        gint         x1,
        gint         y1)
{
	const guint *top = sums + (gsize) y0 * ((gsize) w + 1);
	const guint *bottom = sums + (gsize) y1 * ((gsize) w + 1);

	return bottom[x1] - bottom[x0] - top[x1] + top[x0];
}

/* sets the pixels of every full square with sides of SIDE to 2 */
static void
mark_areas (guint8 *mask,
            gint    w,
            gint    h,
            gint    side)
{
	g_autofree guint *sums = g_new (guint, ((gsize) w + 1) * ((gsize) h + 1));
	g_autofree guint8 *corners = g_malloc0 ((gsize) w * h);
	gint x;
	gint y;

	sum_mask (mask, w, h, sums);
	for (y = 0; y + side <= h; y++)
		for (x = 0; x + side <= w; x++)
			corners[(gsize) y * w + x] = sum_in (sums, w, x, y, x + side, y + side) == (guint) (side * side);
	/* a pixel is in one when it is at most a side away from such a corner */
	sum_mask (corners, w, h, sums);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			if (sum_in (sums, w, MAX (x + 1 - side, 0), MAX (y + 1 - side, 0), x + 1, y + 1) > 0)
				mask[(gsize) y * w + x] = 2;
}

guint
lrg_pixel_thin_lines (GrlImage       *image,
                      const GrlColor *color,
                      gfloat          tolerance,
                      gint            max_width)
{
	g_autofree guint8 *mask = NULL;     /* 1 line, 2 too thick to touch */
	g_autofree guint8 *line = NULL;
	guint8 *px;
	guint changed = 0;
	guint freed = 0;
	gboolean again = TRUE;
	gint w;
	gint h;
	gint x;
	gint y;
	gint i;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);
	g_return_val_if_fail (color != NULL, 0);

	if (!open_image (image, &px, &w, &h) || max_width < 2)
		return 0;
	max_width = MIN (max_width, 64);
	mask = g_malloc0 ((gsize) w * h);
	for (i = 0; i < w * h; i++)
		mask[i] = px[(gsize) i * 4 + 3] != 0
		          && _lrg_pixel_distance (px + (gsize) i * 4, &color->r) <= tolerance;
	/* every full square wider than a line marks an area */
	mark_areas (mask, w, h, max_width + 1);
	line = g_memdup2 (mask, (gsize) w * h);

	/* Peel the lines from below, right, above and left in turn.  A pixel goes
	 * when the ones around it stay connected without it, and only across the
	 * line, so that lines keep their length. */
	while (again)
	{
		guint pass;

		again = FALSE;
		for (pass = 0; pass < 4; pass++)
		{
			static const gint sides[4][2] = { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } };
			g_autoptr(GArray) drop = g_array_new (FALSE, FALSE, sizeof (gint));
			guint at;

			/* the pixels on this side as the pass begins */
			for (y = 0; y < h; y++)
				for (x = 0; x < w; x++)
				{
					gint nx = x + sides[pass][0];
					gint ny = y + sides[pass][1];
					gint across;
					gint along;

					i = y * w + x;
					if (mask[i] != 1 || (nx >= 0 && ny >= 0 && nx < w && ny < h && mask[(gsize) ny * w + nx] != 0))
						continue;
					across = line_run (line, w, h, x, y, sides[pass][0], sides[pass][1]);
					along = line_run (line, w, h, x, y, sides[pass][1], sides[pass][0]);
					if (across <= along)
						g_array_append_val (drop, i);
				}
			for (at = 0; at < drop->len; at++)
			{
				i = g_array_index (drop, gint, at);
				if (!is_spare (mask, w, h, i % w, i / w))
					continue;
				mask[i] = 0;
				again = TRUE;
			}
		}
	}

	/* freed pixels take the most common settled colour beside them, layer by
	 * layer from the outside */
	for (i = 0; i < w * h; i++)
		if (line[i] != 0 && mask[i] == 0)
		{
			mask[i] = 3;
			freed++;
		}
	while (freed > 0)
	{
		guint settled = 0;

		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++)
			{
				guint best = 0;
				guint k;
				guint q;

				i = y * w + x;
				if (mask[i] != 3)
					continue;
				for (k = 0; k < 8; k++)
				{
					gint kx = x + around[k][0];
					gint ky = y + around[k][1];
					const guint8 *c;
					guint votes = 0;

					if (kx < 0 || ky < 0 || kx >= w || ky >= h || mask[(gsize) ky * w + kx] != 0)
						continue;
					c = px + ((gsize) ky * w + kx) * 4;
					for (q = 0; q < 8; q++)
					{
						gint qx = x + around[q][0];
						gint qy = y + around[q][1];

						if (qx >= 0 && qy >= 0 && qx < w && qy < h && mask[(gsize) qy * w + qx] == 0
						    && _lrg_pixel_same (px + ((gsize) qy * w + qx) * 4, c))
							votes += q < 4 ? 3 : 2;
					}
					if (votes > best)
					{
						best = votes;
						_lrg_pixel_put (px + (gsize) i * 4, _lrg_pixel_get (c));
					}
				}
				if (best > 0)
				{
					mask[i] = 4;        /* settled, but not a voter this round */
					settled++;
				}
			}
		for (i = 0; i < w * h; i++)
			if (mask[i] == 4)
				mask[i] = 0;
		changed += settled;
		freed -= settled;
		if (settled == 0)
			break;
	}
	return changed;
}

gboolean
lrg_pixel_find_outline_color (GrlImage *image,
                              GrlColor *out_color)
{
	g_autoptr(GArray) found = NULL;
	guint32 v;
	guint8 *px;
	gint w;
	gint h;
	gint x;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), FALSE);
	g_return_val_if_fail (out_color != NULL, FALSE);

	if (!open_image (image, &px, &w, &h))
		return FALSE;
	found = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			const guint8 *p = px + ((gsize) y * w + x) * 4;
			guint k;

			if (p[3] == 0)
				continue;
			for (k = 0; k < 4; k++)
			{
				gint nx = x + around[k][0];
				gint ny = y + around[k][1];

				if (nx < 0 || ny < 0 || nx >= w || ny >= h || px[((gsize) ny * w + nx) * 4 + 3] != 0)
					continue;
				v = _lrg_pixel_get (p);
				g_array_append_val (found, v);
				break;
			}
		}
	if (found->len == 0)
		return FALSE;
	g_array_sort (found, compare_u32);
	v = most_common ((const guint32 *) (gpointer) found->data, found->len, NULL);
	memcpy (out_color, &v, 4);
	return TRUE;
}

/* the most common colour of the image's border; FALSE when most of it is
 * transparent */
static gboolean
border_color (const guint8 *px,
              gint          w,
              gint          h,
              guint8       *out)
{
	g_autofree guint32 *v = g_new (guint32, ((gsize) w + h) * 4);
	guint n = 0;
	guint k = 0;
	guint32 key;
	guint i;
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x += (y == 0 || y == h - 1) ? 1 : MAX (w - 1, 1))
			v[n++] = _lrg_pixel_get (px + ((gsize) y * w + x) * 4);
	for (i = 0; i < n; i++)
		v[n + i] = coarse_key (v[i]);
	qsort (v + n, n, sizeof (guint32), compare_u32);
	key = most_common (v + n, n, NULL);
	if (key == 0)
		return FALSE;
	for (i = 0; i < n; i++)
		if (coarse_key (v[i]) == key)
			v[k++] = v[i];
	qsort (v, k, sizeof (guint32), compare_u32);
	_lrg_pixel_put (out, most_common (v, k, NULL));
	return TRUE;
}

guint
lrg_pixel_remove_background (GrlImage       *image,
                             const GrlColor *key,
                             gfloat          tolerance,
                             gboolean        contiguous)
{
	g_autoptr(GArray) stack = NULL;
	g_autofree guint8 *gone = NULL;
	guint8 bg[4];
	guint8 *px;
	guint removed = 0;
	gint w;
	gint h;
	gint i;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);

	if (!open_image (image, &px, &w, &h))
		return 0;
	if (key != NULL)
		memcpy (bg, key, 4);
	else if (!border_color (px, w, h, bg))
		return 0;
	/* alpha is not part of the match: a faint edge of the background is still
	 * background */
	bg[3] = 255;
	gone = g_malloc0 ((gsize) w * h);
	stack = g_array_new (FALSE, FALSE, sizeof (gint));
	for (i = 0; i < w * h; i++)
	{
		guint8 c[4];
		gint x = i % w;
		gint y = i / w;

		memcpy (c, px + (gsize) i * 4, 4);
		if (c[3] == 0)
			gone[i] = 2;        /* clear already: the flood passes through */
		else
		{
			c[3] = 255;
			gone[i] = _lrg_pixel_distance (c, bg) <= tolerance;
		}
		if (gone[i] != 0 && (x == 0 || y == 0 || x == w - 1 || y == h - 1))
			g_array_append_val (stack, i);
	}
	if (!contiguous)
	{
		for (i = 0; i < w * h; i++)
			if (gone[i] == 1)
			{
				memset (px + (gsize) i * 4, 0, 4);
				removed++;
			}
		return removed;
	}
	while (stack->len > 0)
	{
		gint c = g_array_index (stack, gint, stack->len - 1);
		guint k;

		g_array_set_size (stack, stack->len - 1);
		if (gone[c] == 0)
			continue;
		if (gone[c] == 1)
		{
			memset (px + (gsize) c * 4, 0, 4);
			removed++;
		}
		gone[c] = 0;
		for (k = 0; k < 4; k++)
		{
			gint nx = c % w + around[k][0];
			gint ny = c / w + around[k][1];
			gint j = ny * w + nx;

			if (nx >= 0 && ny >= 0 && nx < w && ny < h && gone[j] != 0)
				g_array_append_val (stack, j);
		}
	}
	return removed;
}

/* ==========================================================================
 * Outlines
 * ========================================================================== */

static void
darker_shade (const guint8 *from,
              guint8       *to)
{
	LrgOklab lab;

	_lrg_oklab_from_rgb (from, &lab);
	lab.l *= 0.55f;
	lab.a *= 0.8f;
	/* shadows lean towards blue */
	lab.b = lab.b * 0.8f - 0.015f;
	_lrg_oklab_to_rgb (&lab, to);
	to[3] = 255;
}

guint
lrg_pixel_add_outline (GrlImage        *image,
                       LrgPixelOutline  kind,
                       const GrlColor  *color,
                       gboolean         corners)
{
	static const guint8 black[4] = { 0, 0, 0, 255 };
	g_autofree guint8 *old = NULL;
	gboolean outer = kind == LRG_PIXEL_OUTLINE_OUTER || kind == LRG_PIXEL_OUTLINE_SELECTIVE_OUTER;
	gboolean selective = kind == LRG_PIXEL_OUTLINE_SELECTIVE_OUTER
	                     || kind == LRG_PIXEL_OUTLINE_SELECTIVE_INNER;
	guint changed = 0;
	guint8 *px;
	gint w;
	gint h;
	gint x;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), 0);

	if (kind == LRG_PIXEL_OUTLINE_NONE || !open_image (image, &px, &w, &h))
		return 0;
	old = g_memdup2 (px, (gsize) w * h * 4);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			guint8 *p = px + ((gsize) y * w + x) * 4;
			const guint8 *next = NULL;
			gboolean solid = old[((gsize) y * w + x) * 4 + 3] != 0;
			guint k;

			if (solid == outer)
				continue;
			for (k = 0; k < (corners ? 8u : 4u) && next == NULL; k++)
			{
				gint nx = x + around[k][0];
				gint ny = y + around[k][1];

				if (nx < 0 || ny < 0 || nx >= w || ny >= h)
				{
					/* beyond the image counts as transparent */
					if (!outer)
						next = p;
					continue;
				}
				if ((old[((gsize) ny * w + nx) * 4 + 3] != 0) == outer)
					next = outer ? old + ((gsize) ny * w + nx) * 4 : p;
			}
			if (next == NULL)
				continue;
			if (selective)
			{
				guint8 shade[4];

				darker_shade (next, shade);
				memcpy (p, shade, 4);
			}
			else
				memcpy (p, color != NULL ? &color->r : black, 4);
			changed++;
		}
	return changed;
}

GrlImage *
lrg_pixel_pad (GrlImage *image,
               gint      pixels)
{
	guint8 *px;
	guint8 *out;
	gint w;
	gint h;
	gint y;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
	g_return_val_if_fail (pixels >= 0 && pixels <= 4096, NULL);

	if (!open_image (image, &px, &w, &h)
	    || ((gint64) w + 2 * pixels) * ((gint64) h + 2 * pixels) > LRG_PIXEL_MAX_AREA)
		return NULL;
	out = g_malloc0 ((gsize) (w + 2 * pixels) * (gsize) (h + 2 * pixels) * 4);
	for (y = 0; y < h; y++)
		memcpy (out + ((gsize) (y + pixels) * (w + 2 * pixels) + pixels) * 4,
		        px + (gsize) y * w * 4, (gsize) w * 4);
	return _lrg_pixel_image_take (w + 2 * pixels, h + 2 * pixels, out);
}

/*
 * Noise leaves many shades of each colour, and an extraction that has
 * entries to spare spends them on those: one flat area comes back mottled.
 * When the image had more colours than the palette, entries that look the
 * same become one.
 */
static void
merge_shades (LrgPalette *palette,
              GrlImage   *image)
{
	g_autoptr(GHashTable) colors = g_hash_table_new (NULL, NULL);
	guint n = lrg_palette_get_n_colors (palette);
	guint8 *px;
	gint w;
	gint h;
	gsize i;
	guint k;

	if (!open_image (image, &px, &w, &h))
		return;
	for (i = 0; i < (gsize) w * h && g_hash_table_size (colors) <= n; i++)
		if (px[i * 4 + 3] != 0)
			g_hash_table_add (colors, GUINT_TO_POINTER (_lrg_pixel_get (px + i * 4)));
	if (g_hash_table_size (colors) <= n)
		return;
	for (k = 1; k < lrg_palette_get_n_colors (palette); k++)
	{
		GrlColor a;
		guint q;

		lrg_palette_get_color (palette, k, &a);
		for (q = 0; q < k; q++)
		{
			GrlColor b;

			lrg_palette_get_color (palette, q, &b);
			if (_lrg_pixel_distance (&a.r, &b.r) >= 0.035f)
				continue;
			lrg_palette_remove_color (palette, k--);
			break;
		}
	}
}

void
_lrg_pixel_clean (GrlImage             *out,
                  guint                 max_colors,
                  LrgPalette           *given,
                  LrgPixelCleanupFlags  flags)
{
	if ((flags & LRG_PIXEL_CLEANUP_ALPHA) != 0)
		lrg_pixel_threshold_alpha (out, 128);
	if ((flags & LRG_PIXEL_CLEANUP_BACKGROUND) != 0)
		lrg_pixel_remove_background (out, NULL, 0.08f, TRUE);
	if (given != NULL)
		lrg_palette_remap_image (given, out, LRG_PIXEL_DITHER_NONE, 0.0f);
	else if (max_colors > 0)
	{
		g_autoptr(LrgPalette) palette =
			lrg_palette_new_from_image (out, max_colors, LRG_PALETTE_EXTRACTION_KMEANS);

		merge_shades (palette, out);
		lrg_palette_remap_image (palette, out, LRG_PIXEL_DITHER_NONE, 0.0f);
	}
	if ((flags & LRG_PIXEL_CLEANUP_ORPHANS) != 0)
		lrg_pixel_remove_orphans (out, 1, 0.12f);
	if ((flags & LRG_PIXEL_CLEANUP_JAGGIES) != 0)
		lrg_pixel_fix_jaggies (out, FALSE);
}

GrlImage *
lrg_pixel_cleanup (GrlImage             *image,
                   guint                 max_colors,
                   LrgPixelCleanupFlags  flags)
{
	g_autoptr(LrgPixelGrid) grid = NULL;
	GrlImage *out;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
	g_return_val_if_fail (max_colors <= 256, NULL);

	grid = lrg_pixel_detect_grid (image, 256);
	out = grid != NULL ? lrg_pixel_snap_to_grid (image, grid, LRG_PIXEL_VOTE_MAJORITY, TRUE)
	                   : grl_image_copy (image);
	if (out == NULL)
		return NULL;
	_lrg_pixel_clean (out, max_colors, NULL, flags);
	return out;
}
