/* lrg-tile-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-tile-generator.h"
#include "lrg-pixelart-private.h"
#include "../atlas/lrg-sheet-file-private.h"

#include <gio/gio.h>
#include <math.h>

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgTileSetLayout, lrg_tile_set_layout,
	V (LRG_TILE_SET_LAYOUT_EDGES16, "edges16")
	V (LRG_TILE_SET_LAYOUT_BLOB47, "blob47"))
#undef V

/* sides and corners in the order of the clockwise neighbour bits */
enum { TOP, RIGHT, BOTTOM, LEFT };

enum { PIECE_ISOLATED, PIECE_VERTICAL, PIECE_HORIZONTAL, PIECE_CROSSING, PIECE_FULL, N_PIECES };

struct _LrgTileGenerator
{
	GObject   parent_instance;

	gint      w;
	gint      h;
	GrlImage *fill;
	GrlImage *background;
	GrlImage *rim;
	gint      rim_depth[4];
	GrlColor  outline;
	gint      outline_width;
	gfloat    inset;
	gfloat    radius;
	gfloat    roughness;
	guint     seed;
	GrlImage *pieces[N_PIECES];

	gfloat   *edge[4];       /* the edge's distance from each side of the tile */
	gfloat    corner_radius;
};

G_DEFINE_TYPE (LrgTileGenerator, lrg_tile_generator, G_TYPE_OBJECT)

static void
clear_edges (LrgTileGenerator *self)
{
	guint i;

	for (i = 0; i < 4; i++)
		g_clear_pointer (&self->edge[i], g_free);
}

static void
lrg_tile_generator_finalize (GObject *object)
{
	LrgTileGenerator *self = LRG_TILE_GENERATOR (object);
	guint i;

	g_clear_object (&self->fill);
	g_clear_object (&self->background);
	g_clear_object (&self->rim);
	for (i = 0; i < N_PIECES; i++)
		g_clear_object (&self->pieces[i]);
	clear_edges (self);

	G_OBJECT_CLASS (lrg_tile_generator_parent_class)->finalize (object);
}

static void
lrg_tile_generator_class_init (LrgTileGeneratorClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_tile_generator_finalize;
}

static void
lrg_tile_generator_init (LrgTileGenerator *self)
{
	self->inset = 2.0f;
	self->radius = 3.0f;
}

LrgTileGenerator *
lrg_tile_generator_new (gint tile_width,
                        gint tile_height)
{
	LrgTileGenerator *self;

	g_return_val_if_fail (tile_width >= 4 && tile_width <= 512, NULL);
	g_return_val_if_fail (tile_height >= 4 && tile_height <= 512, NULL);

	self = g_object_new (LRG_TYPE_TILE_GENERATOR, NULL);
	self->w = tile_width;
	self->h = tile_height;
	return self;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

static gboolean
texture_fits (LrgTileGenerator *self,
              GrlImage         *image)
{
	gint w = grl_image_get_width (image);
	gint h = grl_image_get_height (image);

	return grl_image_get_pixels (image, NULL) != NULL && w > 0 && h > 0
	       && self->w % w == 0 && self->h % h == 0;
}

static void
replace_image (GrlImage **slot,
               GrlImage  *image)
{
	g_clear_object (slot);
	if (image != NULL)
		*slot = grl_image_copy (image);
}

gboolean
lrg_tile_generator_set_materials (LrgTileGenerator *self,
                                  GrlImage         *fill,
                                  GrlImage         *background)
{
	guint i;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), FALSE);
	g_return_val_if_fail (GRL_IS_IMAGE (fill), FALSE);
	g_return_val_if_fail (background == NULL || GRL_IS_IMAGE (background), FALSE);

	if (!texture_fits (self, fill) || (background != NULL && !texture_fits (self, background)))
		return FALSE;
	replace_image (&self->fill, fill);
	replace_image (&self->background, background);
	for (i = 0; i < N_PIECES; i++)
		g_clear_object (&self->pieces[i]);
	return TRUE;
}

gboolean
lrg_tile_generator_set_rim (LrgTileGenerator *self,
                            GrlImage         *rim,
                            gint              top,
                            gint              right,
                            gint              bottom,
                            gint              left)
{
	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), FALSE);
	g_return_val_if_fail (rim == NULL || GRL_IS_IMAGE (rim), FALSE);

	if (rim != NULL && !texture_fits (self, rim))
		return FALSE;
	replace_image (&self->rim, rim);
	self->rim_depth[TOP] = CLAMP (top, 0, self->h);
	self->rim_depth[RIGHT] = CLAMP (right, 0, self->w);
	self->rim_depth[BOTTOM] = CLAMP (bottom, 0, self->h);
	self->rim_depth[LEFT] = CLAMP (left, 0, self->w);
	return TRUE;
}

void
lrg_tile_generator_set_outline (LrgTileGenerator *self,
                                const GrlColor   *color,
                                gint              width)
{
	g_return_if_fail (LRG_IS_TILE_GENERATOR (self));

	self->outline_width = color != NULL ? CLAMP (width, 0, 64) : 0;
	if (color != NULL)
		self->outline = *color;
}

void
lrg_tile_generator_set_shape (LrgTileGenerator *self,
                              gfloat            inset,
                              gfloat            radius,
                              gfloat            roughness,
                              guint             seed)
{
	g_return_if_fail (LRG_IS_TILE_GENERATOR (self));
	g_return_if_fail (isfinite (inset) && isfinite (radius) && isfinite (roughness));

	self->inset = MAX (inset, 0.0f);
	self->radius = MAX (radius, 0.0f);
	self->roughness = MAX (roughness, 0.0f);
	self->seed = seed;
	clear_edges (self);
}

gboolean
lrg_tile_generator_set_pieces (LrgTileGenerator *self,
                               GrlImage         *isolated,
                               GrlImage         *vertical,
                               GrlImage         *horizontal,
                               GrlImage         *crossing,
                               GrlImage         *full)
{
	GrlImage *images[N_PIECES];
	guint i;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), FALSE);

	images[PIECE_ISOLATED] = isolated;
	images[PIECE_VERTICAL] = vertical;
	images[PIECE_HORIZONTAL] = horizontal;
	images[PIECE_CROSSING] = crossing;
	images[PIECE_FULL] = full;
	for (i = 0; i < N_PIECES; i++)
	{
		g_return_val_if_fail (GRL_IS_IMAGE (images[i]), FALSE);
		if (grl_image_get_pixels (images[i], NULL) == NULL
		    || grl_image_get_width (images[i]) != self->w
		    || grl_image_get_height (images[i]) != self->h)
			return FALSE;
	}
	for (i = 0; i < N_PIECES; i++)
		replace_image (&self->pieces[i], images[i]);
	return TRUE;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static gfloat
lattice (guint seed,
         guint side,
         guint i)
{
	guint32 v = seed * 0x9e3779b1u + side * 0x85ebca77u + i * 0xc2b2ae3du;

	v ^= v >> 15;
	v *= 0x2c1b3c6du;
	v ^= v >> 12;
	v *= 0x297a2d39u;
	v ^= v >> 15;
	return (gfloat) (v & 0xffff) / 32767.5f - 1.0f;
}

/*
 * The edges as distances from the tile's sides.  Each repeats with the
 * tile, so the edge of one tile runs on in the next, and every tile of the
 * set uses the same ones.
 */
static void
prepare_edges (LrgTileGenerator *self)
{
	gfloat half = (gfloat) MIN (self->w, self->h) * 0.5f;
	gfloat inset = MIN (self->inset, half - 1.0f);
	gfloat rough = MIN (self->roughness, MIN (half - 1.0f - inset, half * 0.27f));
	guint side;

	if (self->edge[0] != NULL)
		return;
	self->corner_radius = MIN (self->radius, half - inset - rough);
	for (side = 0; side < 4; side++)
	{
		gint n = side == TOP || side == BOTTOM ? self->w : self->h;
		/* so far apart that the edge never moves by a whole pixel from one
		 * column to the next, which would tear the outline */
		gint points = MAX (n / MAX ((gint) ceilf (rough * 3.4f), 4), 2);
		gint i;

		self->edge[side] = g_new (gfloat, n);
		for (i = 0; i < n; i++)
		{
			gfloat at = ((gfloat) i + 0.5f) * (gfloat) points / (gfloat) n;
			gint k = (gint) at;
			gfloat t = at - (gfloat) k;
			gfloat a = lattice (self->seed, side, (guint) (k % points));
			gfloat b = lattice (self->seed, side, (guint) ((k + 1) % points));

			t = t * t * (3.0f - 2.0f * t);
			self->edge[side][i] = MAX (inset + rough * (a + (b - a) * t), 0.0f);
		}
	}
}

static void
sample (GrlImage *texture,
        gint      x,
        gint      y,
        guint8   *out)
{
	gint w = grl_image_get_width (texture);

	memcpy (out, grl_image_get_pixels (texture, NULL)
	             + ((gsize) (y % grl_image_get_height (texture)) * w + x % w) * 4, 4);
}

static void
draw_material_tile (LrgTileGenerator *self,
                    guint             mask,
                    guint8           *out,
                    gsize             stride)
{
	g_autofree gfloat *depths = g_new (gfloat, (gsize) self->w * self->h);
	gint x;
	gint y;

	prepare_edges (self);
	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			guint8 *p = out + (gsize) y * stride + (gsize) x * 4;
			gfloat depth = G_MAXFLOAT;      /* distance inside the terrain */
			gboolean rim = FALSE;
			gfloat in[4];
			guint side;

			/* how far inside each side's edge, had it one */
			in[TOP] = (gfloat) y + 0.5f - self->edge[TOP][x];
			in[RIGHT] = (gfloat) (self->w - x) - 0.5f - self->edge[RIGHT][y];
			in[BOTTOM] = (gfloat) (self->h - y) - 0.5f - self->edge[BOTTOM][x];
			in[LEFT] = (gfloat) x + 0.5f - self->edge[LEFT][y];

			for (side = 0; side < 4; side++)
			{
				/* this side and the next one clockwise, with the corner
				 * between them */
				guint next = (side + 1) % 4;
				gboolean here = (mask & (1u << (side * 2))) != 0;
				gboolean there = (mask & (1u << (next * 2))) != 0;
				gboolean corner = (mask & (1u << (side * 2 + 1))) != 0;
				gfloat a = in[side];
				gfloat b = in[next];
				gfloat ra = (gfloat) (self->rim_depth[side] + self->outline_width);
				gfloat rb = (gfloat) (self->rim_depth[next] + self->outline_width);

				if (!here)
				{
					depth = MIN (depth, a);
					rim = rim || (self->rim_depth[side] > 0 && a < ra);
				}
				if (!here && !there)
				{
					gfloat r = self->corner_radius;

					/* an outer corner, rounded */
					if (a < r && b < r)
						depth = MIN (depth, r - sqrtf ((r - a) * (r - a) + (r - b) * (r - b)));
				}
				else if (here && there && !corner)
				{
					/* an inner corner: the outside pokes in from the corner */
					gfloat r = MIN (self->corner_radius, MAX (self->inset - self->roughness - 1.0f, 0.0f));
					gfloat d;

					if (a > -r && b > -r)
						d = sqrtf ((a + r) * (a + r) + (b + r) * (b + r)) - r;
					else
						d = MAX (a, b);
					depth = MIN (depth, d);
					if (a <= 0.0f)
						rim = rim || (self->rim_depth[next] > 0 && b < rb);
					else if (b <= 0.0f)
						rim = rim || (self->rim_depth[side] > 0 && a < ra);
					else if (self->rim_depth[side] > 0 && self->rim_depth[next] > 0)
						rim = rim || (a / ra) * (a / ra) + (b / rb) * (b / rb) < 1.0f;
				}
			}
			depths[(gsize) y * self->w + x] = depth;

			if (depth < 0.0f)
			{
				if (self->background != NULL)
					sample (self->background, x, y, p);
				else
					memset (p, 0, 4);
			}
			else if (depth < (gfloat) self->outline_width)
				memcpy (p, &self->outline, 4);
			else
				sample (rim && self->rim != NULL ? self->rim : self->fill, x, y, p);
		}

	/* In a corner both edges can turn at once, and the depth then grows by
	 * more than a pixel from one pixel to the next: a thin outline would have
	 * a hole there. */
	for (y = 0; y < self->h && self->outline_width > 0; y++)
		for (x = 0; x < self->w; x++)
		{
			const gfloat *d = depths + (gsize) y * self->w + x;

			if (*d >= (gfloat) self->outline_width
			    && ((x > 0 && d[-1] < 0.0f) || (x + 1 < self->w && d[1] < 0.0f)
			        || (y > 0 && d[-self->w] < 0.0f) || (y + 1 < self->h && d[self->w] < 0.0f)))
				memcpy (out + (gsize) y * stride + (gsize) x * 4, &self->outline, 4);
		}
}

static void
draw_piece_tile (LrgTileGenerator *self,
                 guint             mask,
                 guint8           *out,
                 gsize             stride)
{
	gint x;
	gint y;

	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			gboolean top = y < self->h / 2;
			gboolean left = x < self->w / 2;
			gboolean v = (mask & (top ? LRG_TILE_NEIGHBOR_N : LRG_TILE_NEIGHBOR_S)) != 0;
			gboolean h = (mask & (left ? LRG_TILE_NEIGHBOR_W : LRG_TILE_NEIGHBOR_E)) != 0;
			guint corner = top ? (left ? LRG_TILE_NEIGHBOR_NW : LRG_TILE_NEIGHBOR_NE)
			                   : (left ? LRG_TILE_NEIGHBOR_SW : LRG_TILE_NEIGHBOR_SE);
			guint piece;

			if (v && h)
				piece = (mask & corner) != 0 ? PIECE_FULL : PIECE_CROSSING;
			else if (v)
				piece = PIECE_VERTICAL;
			else
				piece = h ? PIECE_HORIZONTAL : PIECE_ISOLATED;
			sample (self->pieces[piece], x, y, out + (gsize) y * stride + (gsize) x * 4);
		}
}

static gboolean
draw_tile (LrgTileGenerator *self,
           guint             mask,
           guint8           *out,
           gsize             stride)
{
	if (self->pieces[0] != NULL)
		draw_piece_tile (self, mask, out, stride);
	else if (self->fill != NULL)
		draw_material_tile (self, mask, out, stride);
	else
		return FALSE;
	return TRUE;
}

GrlImage *
lrg_tile_generator_render_tile (LrgTileGenerator *self,
                                LrgTileNeighbor   mask)
{
	g_autofree guint8 *out = NULL;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), NULL);

	out = g_malloc0 ((gsize) self->w * self->h * 4);
	if (!draw_tile (self, (guint) mask, out, (gsize) self->w * 4))
		return NULL;
	return _lrg_pixel_image_take (self->w, self->h, g_steal_pointer (&out));
}

static guint
layout_count (LrgTileSetLayout layout)
{
	return layout == LRG_TILE_SET_LAYOUT_BLOB47 ? LRG_RULE_TILE_BLOB47_COUNT
	                                            : LRG_RULE_TILE_EDGES16_COUNT;
}

static guint
layout_mask (LrgTileSetLayout layout,
             guint            index)
{
	guint mask = 0;

	if (layout == LRG_TILE_SET_LAYOUT_BLOB47)
		return (guint) lrg_rule_tile_blob47_mask (index);
	/* north, east, south, west are bits 0 to 3 there; corners are not told
	 * apart, so none is drawn as missing */
	mask |= (index & 1) != 0 ? LRG_TILE_NEIGHBOR_N : 0;
	mask |= (index & 2) != 0 ? LRG_TILE_NEIGHBOR_E : 0;
	mask |= (index & 4) != 0 ? LRG_TILE_NEIGHBOR_S : 0;
	mask |= (index & 8) != 0 ? LRG_TILE_NEIGHBOR_W : 0;
	return mask | LRG_TILE_NEIGHBOR_NE | LRG_TILE_NEIGHBOR_SE | LRG_TILE_NEIGHBOR_SW
	       | LRG_TILE_NEIGHBOR_NW;
}

GrlImage *
lrg_tile_generator_render_sheet (LrgTileGenerator *self,
                                 LrgTileSetLayout  layout,
                                 guint             columns)
{
	g_autofree guint8 *out = NULL;
	guint n = layout_count (layout);
	guint rows;
	guint i;
	gsize stride;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), NULL);

	columns = columns == 0 ? 8 : MIN (columns, n);
	rows = (n + columns - 1) / columns;
	stride = (gsize) columns * self->w * 4;
	out = g_malloc0 (stride * rows * self->h);
	for (i = 0; i < n; i++)
		if (!draw_tile (self, layout_mask (layout, i),
		                out + (gsize) (i / columns) * self->h * stride
		                + (gsize) (i % columns) * self->w * 4, stride))
			return NULL;
	return _lrg_pixel_image_take ((gint) columns * self->w, (gint) rows * self->h,
	                              g_steal_pointer (&out));
}

LrgTileset *
lrg_tile_generator_build_tileset (LrgTileGenerator  *self,
                                  LrgTileSetLayout   layout,
                                  const gchar       *name,
                                  guint              columns,
                                  GrlImage         **out_image)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(LrgRuleTile) rule_tile = NULL;
	LrgTileset *tileset;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	if (out_image != NULL)
		*out_image = NULL;
	image = lrg_tile_generator_render_sheet (self, layout, columns);
	if (image == NULL)
		return NULL;
	tileset = lrg_tileset_new_empty ((guint) self->w, (guint) self->h,
	                                 (guint) (grl_image_get_width (image) / self->w),
	                                 layout_count (layout));
	lrg_tileset_set_name (tileset, name);
	rule_tile = layout == LRG_TILE_SET_LAYOUT_BLOB47 ? lrg_rule_tile_new_blob47 (name, 1)
	                                                 : lrg_rule_tile_new_edges16 (name, 1);
	lrg_tileset_add_rule_tile (tileset, rule_tile);
	if (out_image != NULL)
		*out_image = g_steal_pointer (&image);
	return tileset;
}

gboolean
lrg_tile_generator_save (LrgTileGenerator  *self,
                         LrgTileSetLayout   layout,
                         const gchar       *name,
                         const gchar       *image_path,
                         const gchar       *tileset_path,
                         GError           **error)
{
	g_autoptr(LrgTileset) tileset = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *tileset_dir = NULL;
	g_autofree gchar *relative = NULL;

	g_return_val_if_fail (LRG_IS_TILE_GENERATOR (self), FALSE);
	g_return_val_if_fail (name != NULL && image_path != NULL && tileset_path != NULL, FALSE);

	tileset = lrg_tile_generator_build_tileset (self, layout, name, 0, &image);
	if (tileset == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
		                     "the tile generator has neither materials nor pieces");
		return FALSE;
	}
	if (!grl_image_export (image, image_path))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "could not write '%s'", image_path);
		return FALSE;
	}
	/* the path in the file is relative to the file */
	tileset_dir = g_path_get_dirname (tileset_path);
	relative = _lrg_sheet_relative_path (image_path, tileset_dir);
	lrg_tileset_set_image_path (tileset, relative);
	return lrg_tileset_save_to_file (tileset, tileset_path, error);
}

/* ==========================================================================
 * Seamless textures
 * ========================================================================== */

/*
 * Joins the left and right sides over OVERLAP columns.  In each row the
 * right side's pixels are used up to a cut and the left side's after it;
 * the cut takes the path of least difference, moves by at most one column
 * per row, and ends where it began so that the rows wrap too.
 */
static guint8 *
join_sides (const guint8 *px,
            gint          w,
            gint          h,
            gint          overlap)
{
	gint ow = w - overlap;
	guint8 *out = g_malloc ((gsize) ow * h * 4);
	g_autofree gfloat *cost = g_new (gfloat, (gsize) overlap * h);
	g_autofree gfloat *sum = g_new (gfloat, (gsize) overlap * h);
	g_autofree gint *cut = g_new0 (gint, h);
	gfloat best = G_MAXFLOAT;
	gint start;
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < overlap; x++)
			cost[(gsize) y * overlap + x] =
				_lrg_pixel_distance (px + ((gsize) y * w + x) * 4,
				                     px + ((gsize) y * w + ow + x) * 4) + 1e-4f;
	for (start = 0; start < overlap; start++)
	{
		gfloat total;

		for (x = 0; x < overlap; x++)
			sum[x] = x == start ? cost[x] : G_MAXFLOAT;
		for (y = 1; y < h; y++)
			for (x = 0; x < overlap; x++)
			{
				const gfloat *up = sum + (gsize) (y - 1) * overlap;
				gfloat least = up[x];

				if (x > 0)
					least = MIN (least, up[x - 1]);
				if (x < overlap - 1)
					least = MIN (least, up[x + 1]);
				sum[(gsize) y * overlap + x] =
					least == G_MAXFLOAT ? G_MAXFLOAT : least + cost[(gsize) y * overlap + x];
			}
		total = sum[(gsize) (h - 1) * overlap + start];
		if (total >= best)
			continue;
		best = total;
		x = start;
		for (y = h - 1; y >= 0; y--)
		{
			const gfloat *up = sum + (gsize) MAX (y - 1, 0) * overlap;
			gint to = x;

			cut[y] = x;
			if (y == 0)
				break;
			if (x > 0 && up[x - 1] < up[to])
				to = x - 1;
			if (x < overlap - 1 && up[x + 1] < up[to])
				to = x + 1;
			x = to;
		}
	}
	for (y = 0; y < h; y++)
		for (x = 0; x < ow; x++)
			memcpy (out + ((gsize) y * ow + x) * 4,
			        px + ((gsize) y * w + (x < cut[y] ? ow + x : x)) * 4, 4);
	return out;
}

static guint8 *
transpose (const guint8 *px,
           gint          w,
           gint          h)
{
	guint8 *out = g_malloc ((gsize) w * h * 4);
	gint x;
	gint y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			memcpy (out + ((gsize) x * h + y) * 4, px + ((gsize) y * w + x) * 4, 4);
	return out;
}

GrlImage *
lrg_pixel_make_seamless (GrlImage *image,
                         gint      overlap)
{
	g_autofree guint8 *wide = NULL;
	g_autofree guint8 *turned = NULL;
	g_autofree guint8 *joined = NULL;
	const guint8 *px;
	gint w;
	gint h;

	g_return_val_if_fail (GRL_IS_IMAGE (image), NULL);

	px = grl_image_get_pixels (image, NULL);
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	if (px == NULL || overlap < 1 || overlap > MIN (w, h) / 3)
		return NULL;
	wide = join_sides (px, w, h, overlap);
	turned = transpose (wide, w - overlap, h);
	joined = join_sides (turned, h, w - overlap, overlap);
	return _lrg_pixel_image_take (w - overlap, h - overlap,
	                              transpose (joined, h - overlap, w - overlap));
}

static gfloat
seam_ratio (const guint8 *px,
            gint          n,
            gint          m,
            gsize         step,
            gsize         across)
{
	gdouble seam = 0.0;
	gdouble inside = 0.0;
	gint i;
	gint k;

	for (k = 0; k < m; k++)
	{
		const guint8 *line = px + (gsize) k * across;

		seam += _lrg_pixel_distance (line, line + (gsize) (n - 1) * step);
		for (i = 1; i < n; i++)
			inside += _lrg_pixel_distance (line + (gsize) i * step, line + (gsize) (i - 1) * step);
	}
	if (seam == 0.0)
		return 0.0f;
	/* a flat inside makes any seam visible */
	return (gfloat) (seam / MAX (inside / MAX (n - 1, 1), 1e-3 * m));
}

void
lrg_pixel_measure_seams (GrlImage *image,
                         gfloat   *horizontal,
                         gfloat   *vertical)
{
	const guint8 *px;
	gint w;
	gint h;

	g_return_if_fail (GRL_IS_IMAGE (image));

	px = grl_image_get_pixels (image, NULL);
	w = grl_image_get_width (image);
	h = grl_image_get_height (image);
	if (horizontal != NULL)
		*horizontal = px != NULL ? seam_ratio (px, w, h, 4, (gsize) w * 4) : 0.0f;
	if (vertical != NULL)
		*vertical = px != NULL ? seam_ratio (px, h, w, (gsize) w * 4, 4) : 0.0f;
}
