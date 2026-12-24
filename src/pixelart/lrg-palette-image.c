/* lrg-palette-image.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Palette extraction (median cut and k-means in OKLab) and remapping with
 * ordered and error diffusion dithers.
 */

#include "config.h"
#include "lrg-palette-private.h"

#include <math.h>
#include <stdlib.h>

/* ==========================================================================
 * Extraction
 * ========================================================================== */

/* above this many distinct colours, similar ones are averaged first */
#define MAX_DISTINCT  (65536)
#define KMEANS_ROUNDS (32)

typedef struct
{
	LrgOklab lab;
	guint64  count;
	guint8   rgb[3];
	guint8   cluster;
} ColorBin;

typedef struct
{
	guint   first;
	guint   n;
	guint   axis;
	gdouble error;
} ColorBox;

static gfloat
bin_axis (const ColorBin *bin,
          guint           axis)
{
	return axis == 0 ? bin->lab.l : (axis == 1 ? bin->lab.a : bin->lab.b);
}

static int
compare_axis (const ColorBin *a,
              const ColorBin *b,
              guint           axis)
{
	gfloat va = bin_axis (a, axis);
	gfloat vb = bin_axis (b, axis);

	if (va != vb)
		return va < vb ? -1 : 1;
	return memcmp (a->rgb, b->rgb, 3);
}

static int
compare_l (const void *a, const void *b)
{
	return compare_axis (a, b, 0);
}

static int
compare_a (const void *a, const void *b)
{
	return compare_axis (a, b, 1);
}

static int
compare_b (const void *a, const void *b)
{
	return compare_axis (a, b, 2);
}

/* the box's squared error around its mean, and its widest axis */
static void
box_measure (ColorBox       *box,
             const ColorBin *bins)
{
	gdouble mean[3] = { 0.0, 0.0, 0.0 };
	gdouble var[3] = { 0.0, 0.0, 0.0 };
	gdouble total = 0.0;
	guint axis;
	guint i;

	for (i = 0; i < box->n; i++)
	{
		const ColorBin *bin = &bins[box->first + i];

		total += (gdouble) bin->count;
		for (axis = 0; axis < 3; axis++)
			mean[axis] += (gdouble) bin->count * bin_axis (bin, axis);
	}
	for (axis = 0; axis < 3; axis++)
		mean[axis] /= MAX (total, 1.0);
	for (i = 0; i < box->n; i++)
		for (axis = 0; axis < 3; axis++)
		{
			gdouble d = bin_axis (&bins[box->first + i], axis) - mean[axis];

			var[axis] += (gdouble) bins[box->first + i].count * d * d;
		}
	box->axis = var[1] > var[0] ? 1 : 0;
	if (var[2] > var[box->axis])
		box->axis = 2;
	box->error = var[0] + var[1] + var[2];
}

/*
 * Where to cut a box sorted along its axis: the place that leaves the least
 * squared error in the two halves.  Cutting at the middle pixel, as the
 * plain median cut does, runs through the middle of a large, slightly noisy
 * area and spends palette entries on noise.
 */
static guint
best_cut (const ColorBin *bins,
          guint           n)
{
	gdouble sum[3] = { 0.0, 0.0, 0.0 };
	gdouble left[3] = { 0.0, 0.0, 0.0 };
	gdouble total = 0.0;
	gdouble weight = 0.0;
	gdouble best = -1.0;
	guint cut = 1;
	guint axis;
	guint i;

	for (i = 0; i < n; i++)
	{
		total += (gdouble) bins[i].count;
		for (axis = 0; axis < 3; axis++)
			sum[axis] += (gdouble) bins[i].count * bin_axis (&bins[i], axis);
	}
	for (i = 0; i + 1 < n; i++)
	{
		gdouble gain = 0.0;

		weight += (gdouble) bins[i].count;
		for (axis = 0; axis < 3; axis++)
		{
			gdouble right;

			left[axis] += (gdouble) bins[i].count * bin_axis (&bins[i], axis);
			right = sum[axis] - left[axis];
			gain += left[axis] * left[axis] / weight + right * right / (total - weight);
		}
		if (gain > best)
		{
			best = gain;
			cut = i + 1;
		}
	}
	return cut;
}

static guint
median_cut (ColorBin *bins,
            guint     n_bins,
            guint     max_colors)
{
	ColorBox boxes[256];
	guint n_boxes = 1;
	guint i;
	guint k;

	boxes[0].first = 0;
	boxes[0].n = n_bins;
	box_measure (&boxes[0], bins);
	while (n_boxes < max_colors)
	{
		ColorBox *box = NULL;
		guint cut;

		for (i = 0; i < n_boxes; i++)
			if (boxes[i].n > 1 && (box == NULL || boxes[i].error > box->error))
				box = &boxes[i];
		if (box == NULL)
			break;
		qsort (bins + box->first, box->n, sizeof (ColorBin),
		       box->axis == 0 ? compare_l : (box->axis == 1 ? compare_a : compare_b));
		cut = best_cut (bins + box->first, box->n);
		boxes[n_boxes].first = box->first + cut;
		boxes[n_boxes].n = box->n - cut;
		box->n = cut;
		box_measure (box, bins);
		box_measure (&boxes[n_boxes], bins);
		n_boxes++;
	}
	for (i = 0; i < n_boxes; i++)
		for (k = 0; k < boxes[i].n; k++)
			bins[boxes[i].first + k].cluster = (guint8) i;
	return n_boxes;
}

static void
cluster_means (const ColorBin *bins,
               guint           n_bins,
               LrgOklab       *centers,
               guint           n)
{
	g_autofree gdouble *sums = g_new0 (gdouble, n * 4);
	guint i;

	for (i = 0; i < n_bins; i++)
	{
		gdouble *s = sums + bins[i].cluster * 4;
		gdouble w = (gdouble) bins[i].count;

		s[0] += w * bins[i].lab.l;
		s[1] += w * bins[i].lab.a;
		s[2] += w * bins[i].lab.b;
		s[3] += w;
	}
	for (i = 0; i < n; i++)
		if (sums[i * 4 + 3] > 0.0)
		{
			centers[i].l = (gfloat) (sums[i * 4] / sums[i * 4 + 3]);
			centers[i].a = (gfloat) (sums[i * 4 + 1] / sums[i * 4 + 3]);
			centers[i].b = (gfloat) (sums[i * 4 + 2] / sums[i * 4 + 3]);
		}
}

static void
kmeans (ColorBin *bins,
        guint     n_bins,
        LrgOklab *centers,
        guint     n)
{
	guint round;

	for (round = 0; round < KMEANS_ROUNDS; round++)
	{
		gboolean moved = FALSE;
		guint i;

		for (i = 0; i < n_bins; i++)
		{
			gfloat best = _lrg_oklab_dist2 (&bins[i].lab, &centers[bins[i].cluster]);
			guint to = bins[i].cluster;
			guint k;

			for (k = 0; k < n; k++)
			{
				gfloat d = _lrg_oklab_dist2 (&bins[i].lab, &centers[k]);

				if (d < best)
				{
					best = d;
					to = k;
				}
			}
			if (to != bins[i].cluster)
			{
				bins[i].cluster = (guint8) to;
				moved = TRUE;
			}
		}
		if (!moved)
			break;
		cluster_means (bins, n_bins, centers, n);
	}
}

/* the distinct visible colours of all images with their pixel counts */
static GArray *
collect_bins (GrlImage **images,
              guint      n_images,
              gboolean  *out_averaged)
{
	g_autoptr(GHashTable) seen = g_hash_table_new (NULL, NULL);
	GArray *bins = g_array_new (FALSE, TRUE, sizeof (ColorBin));
	gboolean averaged = FALSE;
	guint i;

	for (i = 0; i < n_images; i++)
	{
		gsize size = 0;
		const guint8 *px = images[i] != NULL ? grl_image_get_pixels (images[i], &size) : NULL;
		guint32 last_key = 0;
		guint last = 0;
		gsize p;

		if (px == NULL)
			continue;
		for (p = 0; p + 3 < size; p += 4)
		{
			guint32 key = ((guint32) px[p] << 16) | ((guint32) px[p + 1] << 8) | px[p + 2];
			guint at;

			if (px[p + 3] == 0)
				continue;
			key++;       /* never a NULL hash key */
			at = key == last_key ? last
			     : GPOINTER_TO_UINT (g_hash_table_lookup (seen, GUINT_TO_POINTER (key)));
			if (at == 0)
			{
				ColorBin bin;

				memset (&bin, 0, sizeof bin);
				memcpy (bin.rgb, px + p, 3);
				g_array_append_val (bins, bin);
				at = bins->len;
				g_hash_table_insert (seen, GUINT_TO_POINTER (key), GUINT_TO_POINTER (at));
			}
			g_array_index (bins, ColorBin, at - 1).count++;
			last_key = key;
			last = at;
		}
	}
	if (bins->len > MAX_DISTINCT)
	{
		/* 5 bits per channel; the bin holds the average of its colours */
		g_autofree guint64 *sums = g_new0 (guint64, 32768 * 4);

		for (i = 0; i < bins->len; i++)
		{
			const ColorBin *bin = &g_array_index (bins, ColorBin, i);
			guint64 *s = sums + ((((guint) bin->rgb[0] >> 3) << 10)
			                     | (((guint) bin->rgb[1] >> 3) << 5)
			                     | ((guint) bin->rgb[2] >> 3)) * 4;

			s[0] += bin->rgb[0] * bin->count;
			s[1] += bin->rgb[1] * bin->count;
			s[2] += bin->rgb[2] * bin->count;
			s[3] += bin->count;
		}
		g_array_set_size (bins, 0);
		for (i = 0; i < 32768; i++)
		{
			const guint64 *s = sums + i * 4;
			ColorBin bin;

			if (s[3] == 0)
				continue;
			memset (&bin, 0, sizeof bin);
			bin.rgb[0] = (guint8) ((s[0] + s[3] / 2) / s[3]);
			bin.rgb[1] = (guint8) ((s[1] + s[3] / 2) / s[3]);
			bin.rgb[2] = (guint8) ((s[2] + s[3] / 2) / s[3]);
			bin.count = s[3];
			g_array_append_val (bins, bin);
		}
		averaged = TRUE;
	}
	for (i = 0; i < bins->len; i++)
	{
		ColorBin *bin = &g_array_index (bins, ColorBin, i);

		_lrg_oklab_from_rgb (bin->rgb, &bin->lab);
	}
	*out_averaged = averaged;
	return bins;
}

LrgPalette *
lrg_palette_new_from_images (GrlImage            **images,
                             guint                 n_images,
                             guint                 max_colors,
                             LrgPaletteExtraction  method)
{
	g_autoptr(GArray) bins = NULL;
	LrgPalette *self;
	LrgOklab centers[256];
	gfloat best[256];
	GrlColor colors[256];
	gboolean averaged;
	guint n;
	guint i;

	g_return_val_if_fail (images != NULL || n_images == 0, NULL);
	g_return_val_if_fail (max_colors >= 1 && max_colors <= 256, NULL);

	self = lrg_palette_new (NULL);
	bins = collect_bins (images, n_images, &averaged);
	if (bins->len == 0)
		return self;
	memset (centers, 0, sizeof centers);
	n = median_cut ((ColorBin *) (gpointer) bins->data, bins->len, max_colors);
	cluster_means ((ColorBin *) (gpointer) bins->data, bins->len, centers, n);
	if (method == LRG_PALETTE_EXTRACTION_KMEANS && bins->len > n)
		kmeans ((ColorBin *) (gpointer) bins->data, bins->len, centers, n);

	/* the entry is the member nearest to the mean, a colour of the image,
	 * so pixel art keeps its exact colours */
	for (i = 0; i < n; i++)
		best[i] = G_MAXFLOAT;
	memset (colors, 0, sizeof colors);
	for (i = 0; i < bins->len; i++)
	{
		const ColorBin *bin = &g_array_index (bins, ColorBin, i);
		gfloat d = _lrg_oklab_dist2 (&bin->lab, &centers[bin->cluster]);

		if (d < best[bin->cluster])
		{
			best[bin->cluster] = d;
			memcpy (&colors[bin->cluster].r, bin->rgb, 3);
			colors[bin->cluster].a = 255;
		}
	}
	for (i = 0; i < n; i++)
	{
		if (best[i] == G_MAXFLOAT)
			continue;
		if (averaged)
			_lrg_oklab_to_rgb (&centers[i], &colors[i].r);
		lrg_palette_add_color (self, &colors[i], NULL);
	}
	lrg_palette_sort (self, LRG_PALETTE_SORT_LIGHTNESS);
	return self;
}

LrgPalette *
lrg_palette_new_from_image (GrlImage             *image,
                            guint                 max_colors,
                            LrgPaletteExtraction  method)
{
	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);
	return lrg_palette_new_from_images (&image, 1, max_colors, method);
}

/* ==========================================================================
 * Remapping
 * ========================================================================== */

typedef struct
{
	gint dx;
	gint dy;
	gint weight;
} DiffusionStep;

static const DiffusionStep floyd_steinberg[] = {
	{ 1, 0, 7 }, { -1, 1, 3 }, { 0, 1, 5 }, { 1, 1, 1 }, { 0, 0, 0 }
};
static const DiffusionStep atkinson[] = {
	{ 1, 0, 1 }, { 2, 0, 1 }, { -1, 1, 1 }, { 0, 1, 1 }, { 1, 1, 1 }, { 0, 2, 1 }, { 0, 0, 0 }
};
static const DiffusionStep sierra_lite[] = {
	{ 1, 0, 2 }, { -1, 1, 1 }, { 0, 1, 1 }, { 0, 0, 0 }
};

static gint
nearest_rgb (LrgPalette  *self,
             GHashTable  *cache,
             const gint  *rgb)
{
	guint8 c[3];
	guint32 key;
	gpointer hit;
	LrgOklab lab;
	gint index;

	c[0] = (guint8) CLAMP (rgb[0], 0, 255);
	c[1] = (guint8) CLAMP (rgb[1], 0, 255);
	c[2] = (guint8) CLAMP (rgb[2], 0, 255);
	key = (((guint32) c[0] << 16) | ((guint32) c[1] << 8) | c[2]) + 1;
	hit = g_hash_table_lookup (cache, GUINT_TO_POINTER (key));
	if (hit != NULL)
		return GPOINTER_TO_INT (hit) - 1;
	_lrg_oklab_from_rgb (c, &lab);
	index = _lrg_palette_nearest_lab (self, &lab);
	/* a photo has millions of colours: start over rather than grow */
	if (g_hash_table_size (cache) > 262144)
		g_hash_table_remove_all (cache);
	g_hash_table_insert (cache, GUINT_TO_POINTER (key), GINT_TO_POINTER (index + 1));
	return index;
}

static void
remap_diffuse (LrgPalette          *self,
               guint8              *px,
               gint                 w,
               gint                 h,
               const DiffusionStep *steps,
               gint                 divisor,
               gfloat               strength)
{
	g_autoptr(GHashTable) cache = g_hash_table_new (NULL, NULL);
	g_autofree gfloat *errors = g_new0 (gfloat, (gsize) w * 3 * 3);
	gint y;

	for (y = 0; y < h; y++)
	{
		gint dir = (y & 1) != 0 ? -1 : 1;
		gfloat *row = errors + (gsize) (y % 3) * w * 3;
		gint i;

		for (i = 0; i < w; i++)
		{
			gint x = dir > 0 ? i : w - 1 - i;
			guint8 *p = px + ((gsize) y * w + x) * 4;
			const GrlColor *c;
			gfloat want[3];
			gint rgb[3];
			gint k;

			if (p[3] == 0)
				continue;
			for (k = 0; k < 3; k++)
			{
				/* bounded, or colours far outside the palette build up
				 * error that smears over the next area */
				want[k] = (gfloat) p[k] + CLAMP (row[x * 3 + k], -96.0f, 96.0f);
				rgb[k] = (gint) floorf (want[k] + 0.5f);
			}
			c = &_lrg_palette_get_entry (self, (guint) nearest_rgb (self, cache, rgb))->color;
			for (k = 0; k < 3; k++)
			{
				gfloat e = (want[k] - (gfloat) (&c->r)[k]) * strength / (gfloat) divisor;
				const DiffusionStep *s;

				for (s = steps; s->weight != 0; s++)
				{
					gint nx = x + s->dx * dir;

					if (nx < 0 || nx >= w || y + s->dy >= h)
						continue;
					errors[((gsize) ((y + s->dy) % 3) * w + nx) * 3 + k] += e * (gfloat) s->weight;
				}
				p[k] = (&c->r)[k];
			}
		}
		memset (row, 0, (gsize) w * 3 * sizeof (gfloat));
	}
}

/* One colour's ordered dither pattern: which entries mix to it, dark to
 * light.  The candidates are found by feeding back the error of the mix so
 * far, so any palette works, not only evenly spaced ones. */
typedef struct
{
	gfloat l;
	guint  index;
} OrderedPick;

static int
ordered_pick_compare (const void *pa,
                      const void *pb)
{
	const OrderedPick *a = pa;
	const OrderedPick *b = pb;

	if (a->l != b->l)
		return a->l < b->l ? -1 : 1;
	return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

static void
ordered_pattern (LrgPalette   *self,
                 GHashTable   *cache,
                 const guint8 *rgb,
                 guint         n,
                 gfloat        strength,
                 guint        *out)
{
	const LrgOklab *labs = _lrg_palette_get_labs (self);
	OrderedPick picks[64];
	gfloat error[3] = { 0.0f, 0.0f, 0.0f };
	guint i;
	guint k;

	for (i = 0; i < n; i++)
	{
		gint want[3];
		guint index;

		for (k = 0; k < 3; k++)
			want[k] = (gint) floorf ((gfloat) rgb[k] + error[k] * strength + 0.5f);
		index = (guint) nearest_rgb (self, cache, want);
		picks[i].index = index;
		picks[i].l = labs[index].l;
		for (k = 0; k < 3; k++)
			error[k] += (gfloat) rgb[k]
			            - (gfloat) (&_lrg_palette_get_entry (self, index)->color.r)[k];
	}
	qsort (picks, n, sizeof (OrderedPick), ordered_pick_compare);
	for (i = 0; i < n; i++)
		out[i] = picks[i].index;
}

static void
remap_ordered (LrgPalette *self,
               guint8     *px,
               gint        w,
               gint        h,
               guint       log2,
               gfloat      strength)
{
	g_autoptr(GHashTable) cache = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable) patterns = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	guint n = 1u << (2 * log2);
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			guint8 *p = px + ((gsize) y * w + x) * 4;
			guint32 key;
			guint *pattern;
			const GrlColor *c;

			if (p[3] == 0)
				continue;
			key = (((guint32) p[0] << 16) | ((guint32) p[1] << 8) | p[2]) + 1;
			pattern = g_hash_table_lookup (patterns, GUINT_TO_POINTER (key));
			if (pattern == NULL)
			{
				if (g_hash_table_size (patterns) > 65536)
					g_hash_table_remove_all (patterns);
				pattern = g_new (guint, n);
				ordered_pattern (self, cache, p, n, strength, pattern);
				g_hash_table_insert (patterns, GUINT_TO_POINTER (key), pattern);
			}
			c = &_lrg_palette_get_entry (self, pattern[_lrg_bayer_rank (log2, x, y)])->color;
			memcpy (p, &c->r, 3);
		}
}

gboolean
lrg_palette_remap_image (LrgPalette     *self,
                         GrlImage       *image,
                         LrgPixelDither  dither,
                         gfloat          strength)
{
	static const LrgOklab grey = { 0.5f, 0.0f, 0.0f };
	guint8 *px;
	gint w;
	gint h;

	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);
	g_return_val_if_fail (GRL_IS_IMAGE (image), FALSE);

	if (_lrg_palette_nearest_lab (self, &grey) < 0)
		return FALSE;
	px = grl_image_get_pixels (image, NULL);
	if (px == NULL)
		return FALSE;
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	strength = CLAMP (strength, 0.0f, 1.0f);
	if (strength == 0.0f)
		dither = LRG_PIXEL_DITHER_NONE;
	switch (dither)
	{
	case LRG_PIXEL_DITHER_BAYER_2:
	case LRG_PIXEL_DITHER_BAYER_4:
	case LRG_PIXEL_DITHER_BAYER_8:
		remap_ordered (self, px, w, h, (guint) dither - LRG_PIXEL_DITHER_BAYER_2 + 1, strength);
		break;
	case LRG_PIXEL_DITHER_FLOYD_STEINBERG:
		remap_diffuse (self, px, w, h, floyd_steinberg, 16, strength);
		break;
	case LRG_PIXEL_DITHER_ATKINSON:
		remap_diffuse (self, px, w, h, atkinson, 8, strength);
		break;
	case LRG_PIXEL_DITHER_SIERRA_LITE:
		remap_diffuse (self, px, w, h, sierra_lite, 4, strength);
		break;
	case LRG_PIXEL_DITHER_NONE:
	default:
		remap_diffuse (self, px, w, h, sierra_lite, 4, 0.0f);
		break;
	}
	return TRUE;
}

GBytes *
lrg_palette_index_image (LrgPalette *self,
                         GrlImage   *image)
{
	g_autoptr(GHashTable) cache = NULL;
	const guint8 *px;
	guint8 *out;
	gsize size = 0;
	gint transparent;
	gsize i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);
	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);

	if (lrg_palette_get_n_colors (self) == 0 || lrg_palette_get_n_colors (self) > 256)
		return NULL;
	px = grl_image_get_pixels (image, &size);
	if (px == NULL)
		return NULL;
	transparent = lrg_palette_get_transparent_index (self);
	if (transparent < 0 || transparent >= (gint) lrg_palette_get_n_colors (self))
		transparent = 0;
	cache = g_hash_table_new (NULL, NULL);
	out = g_malloc (size / 4);
	for (i = 0; i < size / 4; i++)
	{
		gint rgb[3];

		if (px[i * 4 + 3] < 128)
		{
			out[i] = (guint8) transparent;
			continue;
		}
		rgb[0] = px[i * 4];
		rgb[1] = px[i * 4 + 1];
		rgb[2] = px[i * 4 + 2];
		out[i] = (guint8) MAX (nearest_rgb (self, cache, rgb), 0);
	}
	return g_bytes_new_take (out, size / 4);
}

GrlImage *
lrg_palette_render_swatch (LrgPalette *self,
                           guint       cell,
                           guint       columns)
{
	guint8 *out;
	guint n;
	guint rows;
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);
	g_return_val_if_fail (cell >= 1 && cell <= 64, NULL);

	n = lrg_palette_get_n_colors (self);
	if (n == 0)
		return NULL;
	if (columns == 0)
		columns = lrg_palette_get_columns (self);
	if (columns == 0)
		columns = 16;
	columns = MIN (columns, n);
	rows = (n + columns - 1) / columns;
	out = g_malloc0 ((gsize) columns * cell * rows * cell * 4);
	for (i = 0; i < n; i++)
	{
		const GrlColor *c = &_lrg_palette_get_entry (self, i)->color;
		guint x;
		guint y;

		for (y = 0; y < cell; y++)
			for (x = 0; x < cell; x++)
				memcpy (out + (((gsize) (i / columns) * cell + y) * columns * cell
				               + (i % columns) * cell + x) * 4, &c->r, 4);
	}
	return _lrg_pixel_image_take ((gint) (columns * cell), (gint) (rows * cell), out);
}
