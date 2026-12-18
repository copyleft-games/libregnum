/* lrg-destructible-terrain2d.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleTerrain2D.
 *
 * Outline: marching squares over the pixel centres. Cell (i, j) has the
 * pixels (i, j), (i+1, j), (i+1, j+1), (i, j+1) at its corners (outside
 * the terrain is air, so cells run from -1, which closes the border);
 * each cell gives at most two segments between the midpoints of its
 * edges. A chunk owns the cells whose lower-right pixel is in it, so
 * every segment belongs to exactly one chunk; segments are stitched into
 * polylines by their shared endpoints (open where they leave the chunk,
 * loops inside it), simplified (Douglas-Peucker) and each becomes a static
 * chain body. Only dirty chunks are rebuilt.
 *
 * Islands: after a change every solid pixel joined (4-neighbours) to the
 * bottom row or to bedrock stands; every other component falls: a
 * dynamic polygon body (the convex hull of its pixels, at most 32
 * corners) drawn with its own pixels, or dust when it is small.
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <raylib.h>

#include "lrg-destructible-terrain2d.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include <graylib.h>
#include "../physics/lrg-rigid-body.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-destruction-body2d-private.h"

#define STATE_MAGIC   (0x4c524432u)   /* "LRD2" */
#define MAX_HULL      (32)

typedef struct
{
	gfloat       *pts;      /* world space, 2 per point */
	guint         n;
	gboolean      loop;
	LrgRigidBody *body;
} Outline;

typedef struct
{
	GPtrArray *outlines;    /* Outline* */
	gboolean   dirty;
	Texture2D  tex;
	gboolean   has_tex;
	gboolean   tex_dirty;
} Chunk;

typedef struct
{
	LrgRigidBody *body;
	guint8       *pixels;   /* w x h material indices of its box */
	gint          w;
	gint          h;
	gfloat        cx;       /* the body origin inside the box, in pixels */
	gfloat        cy;
	gdouble       age;
	Texture2D     tex;
	gboolean      has_tex;
} Island;

struct _LrgDestructibleTerrain2D
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgDestructionMaterial *material;
	LrgDestructibleState    state;
	gint                    w;
	gint                    h;
	gfloat                  ps;
	gfloat                  ox;
	gfloat                  oy;
	guint8                 *pix;
	guint8                 *original;     /* before the first carve */
	guint8                  palette[256][4];
	gboolean                bedrock[256];
	gint                    cs;
	gint                    ncx;
	gint                    ncy;
	Chunk                  *chunks;
	GPtrArray              *islands;      /* Island* */
	gboolean                islands_dirty;
	LrgPhysicsWorld        *physics;
	guint                   craters;

	gdouble                 simplify;
	guint                   min_island;
	gdouble                 island_lifetime;
	guint                   max_islands;
	gdouble                 crater_scale;
	gdouble                 units_per_meter;
};

enum
{
	PROP_0,
	PROP_SIMPLIFY,
	PROP_MIN_ISLAND,
	PROP_ISLAND_LIFETIME,
	PROP_MAX_ISLANDS,
	PROP_CRATER_SCALE,
	PROP_UNITS_PER_METER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_destructible_terrain2d_destructible_init (LrgDestructibleInterface *iface);
static void lrg_destructible_terrain2d_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructibleTerrain2D, lrg_destructible_terrain2d, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destructible_terrain2d_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE,
                                                      lrg_destructible_terrain2d_destructible_init))

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static guint8
px (LrgDestructibleTerrain2D *self,
    gint                      x,
    gint                      y)
{
	if (x < 0 || y < 0 || x >= self->w || y >= self->h)
		return 0;
	return self->pix[y * self->w + x];
}

static void
outline_free (gpointer data)
{
	Outline *o = data;

	g_free (o->pts);
	g_clear_object (&o->body);
	g_free (o);
}

static void
remove_outline_bodies (LrgDestructibleTerrain2D *self,
                       Chunk                    *c)
{
	guint i;

	for (i = 0; i < c->outlines->len; i++)
	{
		Outline *o = g_ptr_array_index (c->outlines, i);

		if (o->body != NULL && self->physics != NULL)
			lrg_physics_world_remove_body (self->physics, o->body);
	}
	g_ptr_array_set_size (c->outlines, 0);
}

static void
island_free (LrgDestructibleTerrain2D *self,
             Island                   *is)
{
	if (is->body != NULL && self->physics != NULL)
		lrg_physics_world_remove_body (self->physics, is->body);
	g_clear_object (&is->body);
	if (is->has_tex && IsWindowReady ())
		UnloadTexture (is->tex);
	g_free (is->pixels);
	g_free (is);
}

static void
clear_islands (LrgDestructibleTerrain2D *self)
{
	guint i;

	for (i = 0; i < self->islands->len; i++)
		island_free (self, g_ptr_array_index (self->islands, i));
	g_ptr_array_set_size (self->islands, 0);
}

/* mark_dirty:
 * The chunks a pixel box touches (and the neighbours whose border cells
 * read its pixels) need new outlines and textures. */
static void
mark_dirty (LrgDestructibleTerrain2D *self,
            gint                      x0,
            gint                      y0,
            gint                      x1,
            gint                      y1)
{
	gint cx;
	gint cy;
	gint a0 = CLAMP ((x0 - 1) / self->cs, 0, self->ncx - 1);
	gint a1 = CLAMP ((x1 + 1) / self->cs, 0, self->ncx - 1);
	gint b0 = CLAMP ((y0 - 1) / self->cs, 0, self->ncy - 1);
	gint b1 = CLAMP ((y1 + 1) / self->cs, 0, self->ncy - 1);

	for (cy = b0; cy <= b1; cy++)
		for (cx = a0; cx <= a1; cx++)
		{
			self->chunks[cy * self->ncx + cx].dirty = TRUE;
			self->chunks[cy * self->ncx + cx].tex_dirty = TRUE;
		}
	self->islands_dirty = TRUE;
}

static void
ensure_original (LrgDestructibleTerrain2D *self)
{
	if (self->original == NULL)
		self->original = g_memdup2 (self->pix, (gsize) self->w * self->h);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_destructible_terrain2d_dispose (GObject *object)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (object);
	gint                      i;

	if (self->chunks != NULL)
		for (i = 0; i < self->ncx * self->ncy; i++)
			remove_outline_bodies (self, &self->chunks[i]);
	if (self->islands != NULL)
		clear_islands (self);
	g_clear_object (&self->physics);
	G_OBJECT_CLASS (lrg_destructible_terrain2d_parent_class)->dispose (object);
}

static void
lrg_destructible_terrain2d_finalize (GObject *object)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (object);
	gint                      i;

	lrg_destructible_terrain2d_release_gpu (self);
	if (self->chunks != NULL)
		for (i = 0; i < self->ncx * self->ncy; i++)
			g_ptr_array_unref (self->chunks[i].outlines);
	g_free (self->chunks);
	g_clear_pointer (&self->islands, g_ptr_array_unref);
	g_free (self->pix);
	g_free (self->original);
	g_free (self->id);
	g_clear_object (&self->material);
	G_OBJECT_CLASS (lrg_destructible_terrain2d_parent_class)->finalize (object);
}

static void
lrg_destructible_terrain2d_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (object);

	switch (prop_id)
	{
	case PROP_SIMPLIFY:
		g_value_set_double (value, self->simplify);
		break;
	case PROP_MIN_ISLAND:
		g_value_set_uint (value, self->min_island);
		break;
	case PROP_ISLAND_LIFETIME:
		g_value_set_double (value, self->island_lifetime);
		break;
	case PROP_MAX_ISLANDS:
		g_value_set_uint (value, self->max_islands);
		break;
	case PROP_CRATER_SCALE:
		g_value_set_double (value, self->crater_scale);
		break;
	case PROP_UNITS_PER_METER:
		g_value_set_double (value, self->units_per_meter);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_terrain2d_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (object);

	switch (prop_id)
	{
	case PROP_SIMPLIFY:
		self->simplify = g_value_get_double (value);
		break;
	case PROP_MIN_ISLAND:
		self->min_island = g_value_get_uint (value);
		break;
	case PROP_ISLAND_LIFETIME:
		self->island_lifetime = g_value_get_double (value);
		break;
	case PROP_MAX_ISLANDS:
		self->max_islands = g_value_get_uint (value);
		break;
	case PROP_CRATER_SCALE:
		self->crater_scale = g_value_get_double (value);
		break;
	case PROP_UNITS_PER_METER:
		self->units_per_meter = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_terrain2d_class_init (LrgDestructibleTerrain2DClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_destructible_terrain2d_dispose;
	object_class->finalize = lrg_destructible_terrain2d_finalize;
	object_class->get_property = lrg_destructible_terrain2d_get_property;
	object_class->set_property = lrg_destructible_terrain2d_set_property;

	/**
	 * LrgDestructibleTerrain2D:simplify:
	 *
	 * Douglas-Peucker tolerance of the outlines, in pixels (0: every
	 * marching-squares point).
	 *
	 * Since: 0.16
	 */
	properties[PROP_SIMPLIFY] = g_param_spec_double ("simplify", NULL, NULL, 0.0, 100.0, 0.75, rw);
	/**
	 * LrgDestructibleTerrain2D:min-island:
	 *
	 * Falling pieces smaller than this many pixels turn to dust.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MIN_ISLAND] = g_param_spec_uint ("min-island", NULL, NULL, 1, G_MAXUINT, 12, rw);
	/**
	 * LrgDestructibleTerrain2D:island-lifetime:
	 *
	 * Seconds a falling piece lives (0: until restore).
	 *
	 * Since: 0.16
	 */
	properties[PROP_ISLAND_LIFETIME] = g_param_spec_double ("island-lifetime", NULL, NULL, 0.0, 1.0e6, 20.0, rw);
	/**
	 * LrgDestructibleTerrain2D:max-islands:
	 *
	 * The most falling pieces at once; the oldest go first.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_ISLANDS] = g_param_spec_uint ("max-islands", NULL, NULL, 0, 100000, 64, rw);
	/**
	 * LrgDestructibleTerrain2D:crater-scale:
	 *
	 * Multiplies the radius a hit carves.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CRATER_SCALE] = g_param_spec_double ("crater-scale", NULL, NULL, 0.01, 100.0, 1.0, rw);
	/**
	 * LrgDestructibleTerrain2D:units-per-meter:
	 *
	 * World units in a metre (1 when the world is in metres, 32 for a
	 * world in 32-pixel-a-metre units): craters, masses and push speeds
	 * are worked out in metres and converted with it.
	 *
	 * Since: 0.16
	 */
	properties[PROP_UNITS_PER_METER] = g_param_spec_double ("units-per-meter", NULL, NULL, 1e-6, 1e6, 1.0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_terrain2d_init (LrgDestructibleTerrain2D *self)
{
	guint i;

	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->islands = g_ptr_array_new ();
	self->cs = 64;
	self->simplify = 0.75;
	self->min_island = 12;
	self->island_lifetime = 20.0;
	self->max_islands = 64;
	self->crater_scale = 1.0;
	self->units_per_meter = 1.0;
	for (i = 1; i < 256; i++)
	{
		self->palette[i][0] = 120;
		self->palette[i][1] = 88;
		self->palette[i][2] = 60;
		self->palette[i][3] = 255;
	}
}

LrgDestructibleTerrain2D *
lrg_destructible_terrain2d_new (const gchar            *id,
                                guint                   width,
                                guint                   height,
                                gfloat                  pixel_size,
                                LrgDestructionMaterial *material)
{
	LrgDestructibleTerrain2D *self;
	gint                      i;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	if (width < 1 || height < 1 || width > 16384 || height > 16384 || !(pixel_size > 0.0f) || !isfinite (pixel_size))
		return NULL;
	self = g_object_new (LRG_TYPE_DESTRUCTIBLE_TERRAIN2D, NULL);
	self->id = g_strdup (id);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("dirt", NULL);
	self->w = (gint) width;
	self->h = (gint) height;
	self->ps = pixel_size;
	self->pix = g_new0 (guint8, (gsize) width * height);
	self->ncx = (self->w + self->cs - 1) / self->cs;
	self->ncy = (self->h + self->cs - 1) / self->cs;
	self->chunks = g_new0 (Chunk, (gsize) self->ncx * self->ncy);
	for (i = 0; i < self->ncx * self->ncy; i++)
	{
		self->chunks[i].outlines = g_ptr_array_new_with_free_func (outline_free);
		self->chunks[i].dirty = TRUE;
		self->chunks[i].tex_dirty = TRUE;
	}
	return self;
}

guint
lrg_destructible_terrain2d_get_width (LrgDestructibleTerrain2D *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	return (guint) self->w;
}

guint
lrg_destructible_terrain2d_get_height (LrgDestructibleTerrain2D *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	return (guint) self->h;
}

void
lrg_destructible_terrain2d_set_origin (LrgDestructibleTerrain2D *self,
                                       gfloat                    x,
                                       gfloat                    y)
{
	gint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	self->ox = x;
	self->oy = y;
	for (i = 0; i < self->ncx * self->ncy; i++)
		self->chunks[i].dirty = TRUE;
}

void
lrg_destructible_terrain2d_set_palette (LrgDestructibleTerrain2D *self,
                                        guint8                    index,
                                        const guint8             *rgba,
                                        gboolean                  indestructible)
{
	gint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	g_return_if_fail (rgba != NULL);
	if (index == 0)
		return;
	memcpy (self->palette[index], rgba, 4);
	self->bedrock[index] = indestructible;
	for (i = 0; i < self->ncx * self->ncy; i++)
		self->chunks[i].tex_dirty = TRUE;
	self->islands_dirty = TRUE;
}

guint8
lrg_destructible_terrain2d_get_pixel (LrgDestructibleTerrain2D *self,
                                      gint                      x,
                                      gint                      y)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	return px (self, x, y);
}

void
lrg_destructible_terrain2d_fill_rect (LrgDestructibleTerrain2D *self,
                                      gint                      x,
                                      gint                      y,
                                      gint                      width,
                                      gint                      height,
                                      guint8                    index)
{
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	gint i;
	gint j;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	x0 = MAX (x, 0);
	y0 = MAX (y, 0);
	x1 = MIN (x + width, self->w);
	y1 = MIN (y + height, self->h);
	if (x0 >= x1 || y0 >= y1)
		return;
	for (j = y0; j < y1; j++)
		for (i = x0; i < x1; i++)
			self->pix[j * self->w + i] = index;
	/* painting is authoring: the new picture is what restore gives back */
	g_clear_pointer (&self->original, g_free);
	mark_dirty (self, x0, y0, x1, y1);
}

void
lrg_destructible_terrain2d_fill_heights (LrgDestructibleTerrain2D *self,
                                         const gint               *heights,
                                         guint                     n_heights,
                                         guint8                    index)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	g_return_if_fail (heights != NULL || n_heights == 0);
	for (i = 0; i < n_heights && i < (guint) self->w; i++)
		lrg_destructible_terrain2d_fill_rect (self, (gint) i, heights[i], 1, self->h, index);
}

/* ==========================================================================
 * Carving
 * ========================================================================== */

guint
lrg_destructible_terrain2d_carve_circle (LrgDestructibleTerrain2D *self,
                                         gfloat                    x,
                                         gfloat                    y,
                                         gfloat                    radius)
{
	gfloat cx;
	gfloat cy;
	gfloat r;
	gint   x0;
	gint   y0;
	gint   x1;
	gint   y1;
	gint   i;
	gint   j;
	guint  removed = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	if (!(radius > 0.0f) || !isfinite (radius) || !isfinite (x) || !isfinite (y) ||
	    fabsf (x) > 1e9f || fabsf (y) > 1e9f || radius > 1e9f)
		return 0;
	cx = (x - self->ox) / self->ps;
	cy = (y - self->oy) / self->ps;
	r = radius / self->ps;
	x0 = MAX ((gint) floorf (cx - r), 0);
	y0 = MAX ((gint) floorf (cy - r), 0);
	x1 = MIN ((gint) ceilf (cx + r), self->w - 1);
	y1 = MIN ((gint) ceilf (cy + r), self->h - 1);
	ensure_original (self);
	for (j = y0; j <= y1; j++)
		for (i = x0; i <= x1; i++)
		{
			guint8 *p = &self->pix[j * self->w + i];
			gfloat  dx = i + 0.5f - cx;
			gfloat  dy = j + 0.5f - cy;

			if (*p == 0 || self->bedrock[*p] || dx * dx + dy * dy > r * r)
				continue;
			*p = 0;
			removed++;
		}
	if (removed > 0)
		mark_dirty (self, x0, y0, x1 + 1, y1 + 1);
	return removed;
}

guint
lrg_destructible_terrain2d_carve_polygon (LrgDestructibleTerrain2D *self,
                                          const gfloat             *points,
                                          guint                     n_floats)
{
	guint  n = n_floats / 2;
	gfloat lo[2] = { G_MAXFLOAT, G_MAXFLOAT };
	gfloat hi[2] = { -G_MAXFLOAT, -G_MAXFLOAT };
	gint   x0;
	gint   y0;
	gint   x1;
	gint   y1;
	gint   i;
	gint   j;
	guint  k;
	guint  removed = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	g_return_val_if_fail (points != NULL || n_floats == 0, 0);
	if (n < 3)
		return 0;
	for (k = 0; k < n_floats; k++)
		if (!isfinite (points[k]) || fabsf (points[k]) > 1e9f)
			return 0;
	for (k = 0; k < n; k++)
	{
		lo[0] = MIN (lo[0], points[2 * k]);
		lo[1] = MIN (lo[1], points[2 * k + 1]);
		hi[0] = MAX (hi[0], points[2 * k]);
		hi[1] = MAX (hi[1], points[2 * k + 1]);
	}
	x0 = MAX ((gint) floorf ((lo[0] - self->ox) / self->ps), 0);
	y0 = MAX ((gint) floorf ((lo[1] - self->oy) / self->ps), 0);
	x1 = MIN ((gint) ceilf ((hi[0] - self->ox) / self->ps), self->w - 1);
	y1 = MIN ((gint) ceilf ((hi[1] - self->oy) / self->ps), self->h - 1);
	ensure_original (self);
	for (j = y0; j <= y1; j++)
		for (i = x0; i <= x1; i++)
		{
			guint8  *p = &self->pix[j * self->w + i];
			gfloat   wx = self->ox + (i + 0.5f) * self->ps;
			gfloat   wy = self->oy + (j + 0.5f) * self->ps;
			gboolean inside = FALSE;

			if (*p == 0 || self->bedrock[*p])
				continue;
			/* even-odd crossing test */
			for (k = 0; k < n; k++)
			{
				const gfloat *a = points + 2 * k;
				const gfloat *b = points + 2 * ((k + 1) % n);

				if ((a[1] > wy) != (b[1] > wy) && wx < a[0] + (wy - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
					inside = !inside;
			}
			if (!inside)
				continue;
			*p = 0;
			removed++;
		}
	if (removed > 0)
		mark_dirty (self, x0, y0, x1 + 1, y1 + 1);
	return removed;
}

guint
lrg_destructible_terrain2d_get_solid_count (LrgDestructibleTerrain2D *self)
{
	gsize i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	for (i = 0; i < (gsize) self->w * self->h; i++)
		n += self->pix[i] != 0 ? 1 : 0;
	return n;
}

/* ==========================================================================
 * Outlines: marching squares, stitching, simplification
 * ========================================================================== */

/* points are kept in doubled pixel coordinates (midpoints are integers) */
static gint64
pkey (gint x2,
      gint y2)
{
	return ((gint64) (guint32) x2 << 32) | (guint32) y2;
}

/* dp_keep:
 * Douglas-Peucker: marks the points of @p[a..b] to keep. */
static void
dp_keep (const gint *p,
         guint       a,
         guint       b,
         gdouble     eps,
         gboolean   *keep)
{
	gdouble ax = p[2 * a] * 0.5;
	gdouble ay = p[2 * a + 1] * 0.5;
	gdouble bx = p[2 * b] * 0.5;
	gdouble by = p[2 * b + 1] * 0.5;
	gdouble dx = bx - ax;
	gdouble dy = by - ay;
	gdouble len = sqrt (dx * dx + dy * dy);
	gdouble best = -1.0;
	guint   idx = a;
	guint   i;

	if (b <= a + 1)
		return;
	for (i = a + 1; i < b; i++)
	{
		gdouble x = p[2 * i] * 0.5;
		gdouble y = p[2 * i + 1] * 0.5;
		gdouble d = len > 1e-12 ? fabs (dy * (x - ax) - dx * (y - ay)) / len : sqrt ((x - ax) * (x - ax) + (y - ay) * (y - ay));

		if (d > best)
		{
			best = d;
			idx = i;
		}
	}
	if (best > eps)
	{
		keep[idx] = TRUE;
		dp_keep (p, a, idx, eps, keep);
		dp_keep (p, idx, b, eps, keep);
	}
}

/* emit_outline:
 * Simplifies a stitched polyline and makes it a chain body. */
static void
emit_outline (LrgDestructibleTerrain2D *self,
              Chunk                    *c,
              GArray                   *pts,
              gboolean                  loop)
{
	g_autofree gboolean *keep = NULL;
	Outline             *o;
	const gint          *p = (const gint *) pts->data;
	guint                n = pts->len / 2;
	guint                i;
	guint                w = 0;

	if (n < 2)
		return;
	keep = g_new0 (gboolean, n + 1);
	keep[0] = TRUE;
	keep[n - 1] = TRUE;
	if (loop && n >= 4)
	{
		/* a loop: split at its middle point so both halves simplify */
		keep[n / 2] = TRUE;
		dp_keep (p, 0, n / 2, self->simplify, keep);
		dp_keep (p, n / 2, n - 1, self->simplify, keep);
	}
	else
		dp_keep (p, 0, n - 1, self->simplify, keep);
	o = g_new0 (Outline, 1);
	o->pts = g_new (gfloat, 2 * (gsize) n);
	for (i = 0; i < n; i++)
	{
		if (!keep[i])
			continue;
		o->pts[2 * w] = self->ox + (gfloat) (p[2 * i] * 0.5) * self->ps;
		o->pts[2 * w + 1] = self->oy + (gfloat) (p[2 * i + 1] * 0.5) * self->ps;
		w++;
	}
	/* a loop repeats its first point at the end: drop it */
	if (loop && w >= 2 && o->pts[0] == o->pts[2 * (w - 1)] && o->pts[1] == o->pts[2 * (w - 1) + 1])
		w--;
	o->n = w;
	o->loop = loop && w >= 3;
	if (o->n < 2)
	{
		g_free (o->pts);
		g_free (o);
		return;
	}
	if (self->physics != NULL)
	{
		o->body = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
		/* outlines are rebuilt from the pixels: not world state */
		lrg_rigid_body_set_transient (o->body, TRUE);
		lrg_rigid_body_set_friction (o->body, 0.8f);
		if (lrg_rigid_body_set_chain_shape (o->body, o->pts, 2 * o->n, o->loop))
			lrg_physics_world_add_body (self->physics, o->body);
		else
			g_clear_object (&o->body);
	}
	g_ptr_array_add (c->outlines, o);
}

/* build_chunk:
 * Marching squares over the chunk's cells, stitched into polylines. */
static void
build_chunk (LrgDestructibleTerrain2D *self,
             gint                      cx,
             gint                      cy)
{
	Chunk                *c = &self->chunks[cy * self->ncx + cx];
	g_autoptr(GArray)     seg = g_array_new (FALSE, FALSE, sizeof (gint));   /* 4 per segment */
	g_autoptr(GHashTable) ends = NULL;
	g_autofree gboolean  *used = NULL;
	gint                  i1a = cx * self->cs;
	gint                  i1b = cx == self->ncx - 1 ? self->w + 1 : (cx + 1) * self->cs;
	gint                  j1a = cy * self->cs;
	gint                  j1b = cy == self->ncy - 1 ? self->h + 1 : (cy + 1) * self->cs;
	gint                  i1;
	gint                  j1;
	guint                 n;
	guint                 s;

	remove_outline_bodies (self, c);
	c->dirty = FALSE;

	for (j1 = j1a; j1 < j1b; j1++)
		for (i1 = i1a; i1 < i1b; i1++)
		{
			gint i = i1 - 1;
			gint j = j1 - 1;
			gint code = (px (self, i, j) ? 1 : 0) | (px (self, i + 1, j) ? 2 : 0) | (px (self, i + 1, j + 1) ? 4 : 0) |
			            (px (self, i, j + 1) ? 8 : 0);
			/* edge midpoints, doubled: top, right, bottom, left */
			gint e[4][2] = { { 2 * i + 2, 2 * j + 1 }, { 2 * i + 3, 2 * j + 2 }, { 2 * i + 2, 2 * j + 3 },
			                 { 2 * i + 1, 2 * j + 2 } };
			static const gint table[16][4] = {
				{ -1, -1, -1, -1 }, { 3, 0, -1, -1 }, { 0, 1, -1, -1 }, { 3, 1, -1, -1 },
				{ 1, 2, -1, -1 },   { 3, 0, 1, 2 },   { 0, 2, -1, -1 }, { 3, 2, -1, -1 },
				{ 2, 3, -1, -1 },   { 0, 2, -1, -1 }, { 0, 1, 2, 3 },   { 1, 2, -1, -1 },
				{ 3, 1, -1, -1 },   { 0, 1, -1, -1 }, { 3, 0, -1, -1 }, { -1, -1, -1, -1 }
			};
			gint k;

			for (k = 0; k < 4 && table[code][k] >= 0; k += 2)
			{
				gint sv[4] = { e[table[code][k]][0], e[table[code][k]][1], e[table[code][k + 1]][0],
				               e[table[code][k + 1]][1] };

				g_array_append_vals (seg, sv, 4);
			}
		}

	n = seg->len / 4;
	if (n == 0)
		return;
	/* endpoint -> the segments ending there */
	ends = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, (GDestroyNotify) g_array_unref);
	for (s = 0; s < n; s++)
	{
		guint e;

		for (e = 0; e < 2; e++)
		{
			gint64  key = pkey (g_array_index (seg, gint, 4 * s + 2 * e), g_array_index (seg, gint, 4 * s + 2 * e + 1));
			GArray *list = g_hash_table_lookup (ends, &key);

			if (list == NULL)
			{
				gint64 *k = g_new (gint64, 1);

				*k = key;
				list = g_array_new (FALSE, FALSE, sizeof (guint));
				g_hash_table_insert (ends, k, list);
			}
			g_array_append_val (list, s);
		}
	}
	used = g_new0 (gboolean, n);

	/* two passes: open polylines from their free ends, then loops */
	{
		guint pass;

		for (pass = 0; pass < 2; pass++)
			for (s = 0; s < n; s++)
			{
				g_autoptr(GArray) pts = NULL;
				guint             cur = s;
				gint              at[2];
				guint             start_end = 0;
				gboolean          loop = FALSE;

				if (used[s])
					continue;
				if (pass == 0)
				{
					/* an open polyline starts at an end used once */
					gint64  k0 = pkey (g_array_index (seg, gint, 4 * s), g_array_index (seg, gint, 4 * s + 1));
					gint64  k1 = pkey (g_array_index (seg, gint, 4 * s + 2), g_array_index (seg, gint, 4 * s + 3));
					GArray *l0 = g_hash_table_lookup (ends, &k0);
					GArray *l1 = g_hash_table_lookup (ends, &k1);

					if (l0->len == 1)
						start_end = 0;
					else if (l1->len == 1)
						start_end = 1;
					else
						continue;
				}
				pts = g_array_new (FALSE, FALSE, sizeof (gint));
				at[0] = g_array_index (seg, gint, 4 * s + 2 * start_end);
				at[1] = g_array_index (seg, gint, 4 * s + 2 * start_end + 1);
				g_array_append_vals (pts, at, 2);
				while (TRUE)
				{
					gint    nx;
					gint    ny;
					gint64  key;
					GArray *list;
					guint   q;
					guint   next = G_MAXUINT;

					used[cur] = TRUE;
					/* the segment's other end */
					if (g_array_index (seg, gint, 4 * cur) == at[0] && g_array_index (seg, gint, 4 * cur + 1) == at[1])
					{
						nx = g_array_index (seg, gint, 4 * cur + 2);
						ny = g_array_index (seg, gint, 4 * cur + 3);
					}
					else
					{
						nx = g_array_index (seg, gint, 4 * cur);
						ny = g_array_index (seg, gint, 4 * cur + 1);
					}
					at[0] = nx;
					at[1] = ny;
					g_array_append_vals (pts, at, 2);
					key = pkey (nx, ny);
					list = g_hash_table_lookup (ends, &key);
					for (q = 0; list != NULL && q < list->len; q++)
						if (!used[g_array_index (list, guint, q)])
						{
							next = g_array_index (list, guint, q);
							break;
						}
					if (next == G_MAXUINT)
					{
						loop = pass == 1;
						break;
					}
					cur = next;
				}
				emit_outline (self, c, pts, loop);
			}
	}
}

/* ==========================================================================
 * Islands
 * ========================================================================== */

static gint
corner_compare (gconstpointer a,
                gconstpointer b)
{
	const gfloat *x = a;
	const gfloat *y = b;

	if (x[0] != y[0])
		return x[0] < y[0] ? -1 : 1;
	return x[1] < y[1] ? -1 : (x[1] > y[1] ? 1 : 0);
}

static gfloat
cross3 (const gfloat *o,
        const gfloat *a,
        const gfloat *b)
{
	return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

/* hull:
 * Monotone chain convex hull of @pts (n points, 2 floats each) into
 * @out (counter-clockwise); returns its size. */
static guint
hull (gfloat *pts,
      guint   n,
      gfloat *out)
{
	guint k = 0;
	guint i;
	guint t;

	qsort (pts, n, 2 * sizeof (gfloat), corner_compare);
	for (i = 0; i < n; i++)
	{
		while (k >= 2 && cross3 (out + 2 * (k - 2), out + 2 * (k - 1), pts + 2 * i) <= 0.0f)
			k--;
		out[2 * k] = pts[2 * i];
		out[2 * k + 1] = pts[2 * i + 1];
		k++;
	}
	for (i = n - 1, t = k + 1; i > 0; i--)
	{
		while (k >= t && cross3 (out + 2 * (k - 2), out + 2 * (k - 1), pts + 2 * (i - 1)) <= 0.0f)
			k--;
		out[2 * k] = pts[2 * (i - 1)];
		out[2 * k + 1] = pts[2 * (i - 1) + 1];
		k++;
	}
	return k > 1 ? k - 1 : k;
}

/* spawn_island:
 * A component of pixels (indices into the terrain) that lost its
 * support: dust, or a falling polygon body. The pixels go either way. */
static void
spawn_island (LrgDestructibleTerrain2D *self,
              const guint              *cells,
              guint                     n)
{
	gint                x0 = G_MAXINT;
	gint                y0 = G_MAXINT;
	gint                x1 = G_MININT;
	gint                y1 = G_MININT;
	Island             *is;
	g_autofree gfloat  *corners = NULL;
	g_autofree gfloat  *hl = NULL;
	guint               nh;
	guint               nc = 0;
	guint               i;
	gdouble             area = 0.0;
	gdouble             gx = 0.0;
	gdouble             gy = 0.0;

	for (i = 0; i < n; i++)
	{
		gint x = (gint) (cells[i] % (guint) self->w);
		gint y = (gint) (cells[i] / (guint) self->w);

		x0 = MIN (x0, x);
		y0 = MIN (y0, y);
		x1 = MAX (x1, x);
		y1 = MAX (y1, y);
	}
	mark_dirty (self, x0, y0, x1 + 1, y1 + 1);
	if (n < self->min_island || self->physics == NULL ||
	    (self->max_islands == 0))
	{
		for (i = 0; i < n; i++)
			self->pix[cells[i]] = 0;
		return;
	}

	is = g_new0 (Island, 1);
	is->w = x1 - x0 + 1;
	is->h = y1 - y0 + 1;
	is->pixels = g_new0 (guint8, (gsize) is->w * is->h);
	corners = g_new (gfloat, 8 * (gsize) n);
	for (i = 0; i < n; i++)
	{
		gint x = (gint) (cells[i] % (guint) self->w);
		gint y = (gint) (cells[i] / (guint) self->w);
		gint c;

		is->pixels[(y - y0) * is->w + (x - x0)] = self->pix[cells[i]];
		self->pix[cells[i]] = 0;
		for (c = 0; c < 4; c++)
		{
			corners[2 * nc] = (gfloat) (x - x0 + (c & 1));
			corners[2 * nc + 1] = (gfloat) (y - y0 + (c >> 1));
			nc++;
		}
	}
	hl = g_new (gfloat, 2 * (gsize) nc + 4);
	nh = hull (corners, nc, hl);
	/* at most MAX_HULL corners: drop the one that changes least */
	while (nh > MAX_HULL)
	{
		guint   best = 0;
		gdouble least = G_MAXDOUBLE;

		for (i = 0; i < nh; i++)
		{
			gdouble a = fabs (cross3 (hl + 2 * ((i + nh - 1) % nh), hl + 2 * i, hl + 2 * ((i + 1) % nh)));

			if (a < least)
			{
				least = a;
				best = i;
			}
		}
		memmove (hl + 2 * best, hl + 2 * (best + 1), 2 * sizeof (gfloat) * (nh - best - 1));
		nh--;
	}
	/* the hull's centroid is the body origin */
	for (i = 0; i < nh; i++)
	{
		const gfloat *a = hl + 2 * i;
		const gfloat *b = hl + 2 * ((i + 1) % nh);
		gdouble       cr = (gdouble) a[0] * b[1] - (gdouble) b[0] * a[1];

		area += cr;
		gx += (a[0] + b[0]) * cr;
		gy += (a[1] + b[1]) * cr;
	}
	if (nh < 3 || !(fabs (area) > 1e-6))
	{
		island_free (self, is);
		return;
	}
	gx /= 3.0 * area;
	gy /= 3.0 * area;
	is->cx = (gfloat) gx;
	is->cy = (gfloat) gy;
	for (i = 0; i < nh; i++)
	{
		hl[2 * i] = (hl[2 * i] - (gfloat) gx) * self->ps;
		hl[2 * i + 1] = (hl[2 * i + 1] - (gfloat) gy) * self->ps;
	}
	is->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	/* falling pieces are this terrain's state (saved below) */
	lrg_rigid_body_set_transient (is->body, TRUE);
	if (!lrg_rigid_body_set_polygon_shape (is->body, hl, 2 * nh))
	{
		island_free (self, is);
		return;
	}
	/* mass in kg: the pixels' area in m² (one metre deep) */
	lrg_rigid_body_set_mass (is->body, (gfloat) MAX (n * (self->ps / self->units_per_meter) * (self->ps / self->units_per_meter) *
	                                                 lrg_destruction_material_get_density (self->material), 1e-3));
	lrg_rigid_body_set_friction (is->body, 0.7f);
	lrg_rigid_body_set_position (is->body, self->ox + (x0 + (gfloat) gx) * self->ps,
	                             self->oy + (y0 + (gfloat) gy) * self->ps);
	lrg_physics_world_add_body (self->physics, is->body);
	g_ptr_array_add (self->islands, is);
	/* over budget: the oldest go */
	while (self->islands->len > self->max_islands)
	{
		island_free (self, g_ptr_array_index (self->islands, 0));
		g_ptr_array_remove_index (self->islands, 0);
	}
}

/* update_islands:
 * Every solid pixel not joined to the bottom row or to bedrock falls. */
static void
update_islands (LrgDestructibleTerrain2D *self)
{
	gsize              total = (gsize) self->w * self->h;
	g_autofree guint8 *seen = g_new0 (guint8, total);
	g_autofree guint  *queue = g_new (guint, total);
	gsize              head = 0;
	gsize              tail = 0;
	gsize              i;
	static const gint  dx[4] = { 1, -1, 0, 0 };
	static const gint  dy[4] = { 0, 0, 1, -1 };

	/* the supported part: flood from the bottom row and bedrock */
	for (i = 0; i < total; i++)
	{
		guint8 v = self->pix[i];

		if (v != 0 && (self->bedrock[v] || i / (gsize) self->w == (gsize) self->h - 1))
		{
			seen[i] = 1;
			queue[tail++] = (guint) i;
		}
	}
	while (head < tail)
	{
		guint c = queue[head++];
		gint  x = (gint) (c % (guint) self->w);
		gint  y = (gint) (c / (guint) self->w);
		gint  d;

		for (d = 0; d < 4; d++)
		{
			gint nx = x + dx[d];
			gint ny = y + dy[d];
			gsize ni;

			if (nx < 0 || ny < 0 || nx >= self->w || ny >= self->h)
				continue;
			ni = (gsize) ny * self->w + nx;
			if (seen[ni] || self->pix[ni] == 0)
				continue;
			seen[ni] = 1;
			queue[tail++] = (guint) ni;
		}
	}
	/* every unseen solid component falls, in pixel order */
	for (i = 0; i < total; i++)
	{
		if (seen[i] || self->pix[i] == 0)
			continue;
		head = 0;
		tail = 0;
		seen[i] = 1;
		queue[tail++] = (guint) i;
		while (head < tail)
		{
			guint c = queue[head++];
			gint  x = (gint) (c % (guint) self->w);
			gint  y = (gint) (c / (guint) self->w);
			gint  d;

			for (d = 0; d < 4; d++)
			{
				gint  nx = x + dx[d];
				gint  ny = y + dy[d];
				gsize ni;

				if (nx < 0 || ny < 0 || nx >= self->w || ny >= self->h)
					continue;
				ni = (gsize) ny * self->w + nx;
				if (seen[ni] || self->pix[ni] == 0)
					continue;
				seen[ni] = 1;
				queue[tail++] = (guint) ni;
			}
		}
		spawn_island (self, queue, (guint) tail);
	}
	/* spawning marks the cut chunks dirty (outlines, textures); what
	 * remains is all supported */
	self->islands_dirty = FALSE;
}

void
lrg_destructible_terrain2d_update (LrgDestructibleTerrain2D *self)
{
	gint cx;
	gint cy;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	if (self->islands_dirty)
		update_islands (self);
	for (cy = 0; cy < self->ncy; cy++)
		for (cx = 0; cx < self->ncx; cx++)
			if (self->chunks[cy * self->ncx + cx].dirty)
				build_chunk (self, cx, cy);
}

void
lrg_destructible_terrain2d_set_physics (LrgDestructibleTerrain2D *self,
                                        LrgPhysicsWorld          *world)
{
	gint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	g_return_if_fail (world == NULL || LRG_IS_PHYSICS_WORLD (world));
	if (world == self->physics)
		return;
	for (i = 0; i < self->ncx * self->ncy; i++)
	{
		remove_outline_bodies (self, &self->chunks[i]);
		self->chunks[i].dirty = TRUE;
	}
	clear_islands (self);
	g_set_object (&self->physics, world);
	self->islands_dirty = TRUE;
}

guint
lrg_destructible_terrain2d_get_outline_count (LrgDestructibleTerrain2D *self)
{
	gint  i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	for (i = 0; i < self->ncx * self->ncy; i++)
		n += self->chunks[i].outlines->len;
	return n;
}

const gfloat *
lrg_destructible_terrain2d_get_outline (LrgDestructibleTerrain2D *self,
                                        guint                     index,
                                        guint                    *n_floats,
                                        gboolean                 *loop)
{
	gint i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), NULL);
	g_return_val_if_fail (n_floats != NULL, NULL);
	*n_floats = 0;
	for (i = 0; i < self->ncx * self->ncy; i++)
	{
		GPtrArray *list = self->chunks[i].outlines;

		if (index < list->len)
		{
			Outline *o = g_ptr_array_index (list, index);

			*n_floats = 2 * o->n;
			if (loop != NULL)
				*loop = o->loop;
			return o->pts;
		}
		index -= list->len;
	}
	return NULL;
}

guint
lrg_destructible_terrain2d_get_island_count (LrgDestructibleTerrain2D *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), 0);
	return self->islands->len;
}

/* ==========================================================================
 * Images
 * ========================================================================== */

/* the image, read whole as RGBA8 (NULL with an IO error) */
static GrlImage *
read_image (const gchar  *path,
            GError      **error)
{
	GrlImage *img;

	if (path == NULL || !g_file_test (path, G_FILE_TEST_IS_REGULAR) ||
	    (img = grl_image_new_from_file (path)) == NULL || grl_image_get_width (img) <= 0 ||
	    grl_image_get_height (img) <= 0)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO, "Cannot read the image %s",
		             path != NULL ? path : "(null)");
		return NULL;
	}
	return img;
}

LrgDestructibleTerrain2D *
lrg_destructible_terrain2d_new_from_image (const gchar            *id,
                                           const gchar            *path,
                                           gfloat                  pixel_size,
                                           LrgDestructionMaterial *material,
                                           GError                **error)
{
	g_autoptr(GrlImage)                 img = NULL;
	g_autoptr(LrgDestructibleTerrain2D) self = NULL;
	const guint8                       *rgba;
	guint                               colours = 0;
	gint                                w;
	gint                                h;
	gint                                i;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	img = read_image (path, error);
	if (img == NULL)
		return NULL;
	w = grl_image_get_width (img);
	h = grl_image_get_height (img);
	if (w > 16384 || h > 16384 || !(pixel_size > 0.0f))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "%s: %d x %d pixels (at most 16384 a side) or a bad pixel size", path, w, h);
		return NULL;
	}
	rgba = grl_image_get_pixels (img, NULL);
	self = lrg_destructible_terrain2d_new (id, (guint) w, (guint) h, pixel_size, material);
	/* the palette: distinct opaque colours in raster order */
	for (i = 0; i < w * h; i++)
	{
		const guint8 *c = rgba + 4 * i;
		guint         k;
		guint8        index = 0;

		if (c[3] < 128)
		{
			self->pix[i] = 0;
			continue;
		}
		for (k = 1; k <= colours; k++)
			if (memcmp (self->palette[k], c, 3) == 0)
			{
				index = (guint8) k;
				break;
			}
		if (index == 0)
		{
			guint8 col[4] = { c[0], c[1], c[2], 255 };

			if (colours == 255)
			{
				g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
				             "%s: more than 255 colours", path);
				return NULL;
			}
			index = (guint8) ++colours;
			memcpy (self->palette[index], col, 4);
		}
		self->pix[i] = index;
	}
	g_clear_pointer (&self->original, g_free);
	mark_dirty (self, 0, 0, w, h);
	return g_steal_pointer (&self);
}

gboolean
lrg_destructible_terrain2d_load_image (LrgDestructibleTerrain2D  *self,
                                       const gchar               *path,
                                       GError                   **error)
{
	g_autoptr(GrlImage) img = NULL;
	const guint8       *rgba;
	gint                i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), FALSE);
	img = read_image (path, error);
	if (img == NULL)
		return FALSE;
	if (grl_image_get_width (img) != self->w || grl_image_get_height (img) != self->h)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "%s is %d x %d pixels, the terrain %d x %d", path, grl_image_get_width (img),
		             grl_image_get_height (img), self->w, self->h);
		return FALSE;
	}
	rgba = grl_image_get_pixels (img, NULL);
	for (i = 0; i < self->w * self->h; i++)
	{
		const guint8 *c = rgba + 4 * i;
		guint         best = 1;
		gint          best_d = G_MAXINT;
		guint         k;

		if (c[3] < 128)
		{
			self->pix[i] = 0;
			continue;
		}
		/* the nearest palette colour (the first of equals) */
		for (k = 1; k < 256 && best_d > 0; k++)
		{
			gint dr = (gint) c[0] - self->palette[k][0];
			gint dg = (gint) c[1] - self->palette[k][1];
			gint db = (gint) c[2] - self->palette[k][2];
			gint d = dr * dr + dg * dg + db * db;

			if (d < best_d)
			{
				best_d = d;
				best = k;
			}
		}
		self->pix[i] = (guint8) best;
	}
	g_clear_pointer (&self->original, g_free);
	mark_dirty (self, 0, 0, self->w, self->h);
	return TRUE;
}

gboolean
lrg_destructible_terrain2d_save_image (LrgDestructibleTerrain2D  *self,
                                       const gchar               *path,
                                       GError                   **error)
{
	g_autoptr(GrlColor) clear = grl_color_new (0, 0, 0, 0);
	g_autoptr(GrlImage) img = NULL;
	guint8             *rgba;
	gint                i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	{
		g_autofree gchar *dir = g_path_get_dirname (path);

		if (!g_file_test (dir, G_FILE_TEST_IS_DIR))
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO, "Cannot write %s: no directory %s",
			             path, dir);
			return FALSE;
		}
	}
	img = grl_image_new_color (self->w, self->h, clear);
	rgba = img != NULL ? grl_image_get_pixels (img, NULL) : NULL;
	if (rgba == NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO, "Cannot make a %d x %d image",
		             self->w, self->h);
		return FALSE;
	}
	for (i = 0; i < self->w * self->h; i++)
		if (self->pix[i] != 0)
		{
			memcpy (rgba + 4 * i, self->palette[self->pix[i]], 3);
			rgba[4 * i + 3] = 255;
		}
	if (!grl_image_export (img, path))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_IO, "Cannot write %s", path);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
t2_get_id (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN2D (d)->id;
}

static LrgDestructionDimension
t2_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_2D;
}

static void
t2_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (d);

	min[0] = self->ox;
	min[1] = self->oy;
	min[2] = -1.0;
	max[0] = self->ox + self->w * (gdouble) self->ps;
	max[1] = self->oy + self->h * (gdouble) self->ps;
	max[2] = 1.0;
}

static LrgDestructionMaterial *
t2_get_material (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN2D (d)->material;
}

static LrgDestructibleState
t2_get_state (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN2D (d)->state;
}

/* A hit carves a disc whose area holds what the energy breaks of the
 * ground (one world unit deep): pi r² = E_eff / toughness, at most the
 * event's radius; loose pieces near it get its push. */
static gboolean
t2_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (d);
	gdouble                   p[3] = { event->position[0], event->position[1], 0.0 };
	gdouble                   energy = lrg_damage_event_energy_at (event, p);
	gdouble                   effective = lrg_destruction_material_effective_damage (self->material, event->type, energy);
	gdouble                   radius;
	guint                     removed;
	guint                     i;

	if (effective <= 0.0)
		return TRUE;
	/* metres, then world units */
	radius = sqrt (effective / MAX (lrg_destruction_material_get_toughness (self->material), 1.0) / G_PI);
	radius = MIN (radius * self->crater_scale * self->units_per_meter, MAX (event->radius, (gdouble) self->ps));
	removed = lrg_destructible_terrain2d_carve_circle (self, (gfloat) p[0], (gfloat) p[1], (gfloat) radius);
	/* the push on falling pieces */
	for (i = 0; i < self->islands->len; i++)
	{
		Island *is = g_ptr_array_index (self->islands, i);
		gfloat  x;
		gfloat  y;
		gfloat  vx;
		gfloat  vy;
		gdouble at[3];
		gdouble imp[3];
		gfloat  m;

		lrg_rigid_body_get_position (is->body, &x, &y);
		at[0] = x;
		at[1] = y;
		at[2] = 0.0;
		lrg_damage_event_impulse_at (event, at, imp);
		m = MAX (lrg_rigid_body_get_mass (is->body), 1e-3f);
		lrg_rigid_body_get_velocity (is->body, &vx, &vy);
		lrg_rigid_body_set_velocity (is->body, vx + (gfloat) (imp[0] / m * self->units_per_meter),
		                             vy + (gfloat) (imp[1] / m * self->units_per_meter));
	}
	if (removed == 0)
		return TRUE;
	self->craters++;
	result->hit = TRUE;
	memcpy (result->hit_point, p, sizeof (p));
	result->hit_normal[1] = -1.0;
	result->energy_absorbed += effective;
	result->pieces_damaged += removed;
	result->volume_removed += removed * (self->ps / self->units_per_meter) * (self->ps / self->units_per_meter);
	self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
	return TRUE;
}

static void
t2_step (LrgDestructible *d,
         gdouble          dt)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (d);
	guint                     i = 0;

	lrg_destructible_terrain2d_update (self);
	/* falling pieces age and go */
	while (i < self->islands->len)
	{
		Island *is = g_ptr_array_index (self->islands, i);

		is->age += dt;
		if (self->island_lifetime > 0.0 && is->age > self->island_lifetime)
		{
			island_free (self, is);
			g_ptr_array_remove_index (self->islands, i);
			continue;
		}
		i++;
	}
}

static void
t2_restore (LrgDestructible *d)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (d);
	gint                      i;

	clear_islands (self);
	if (self->original != NULL)
	{
		memcpy (self->pix, self->original, (gsize) self->w * self->h);
		g_clear_pointer (&self->original, g_free);
	}
	for (i = 0; i < self->ncx * self->ncy; i++)
	{
		self->chunks[i].dirty = TRUE;
		self->chunks[i].tex_dirty = TRUE;
	}
	self->islands_dirty = TRUE;
	self->craters = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
t2_attach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

static void
t2_detach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

/* t2_occupancy:
 * The matter of a pixel terrain is its solid pixels (index != 0) that
 * are still part of the terrain; islands that came loose are bodies and
 * are not counted (their pixels were cleared when they left). Exact: the
 * share of the box's XY rectangle covered by solid pixels, each pixel
 * counted by the part of it inside the rectangle (Z is ignored). One
 * material for the whole terrain. */
static gdouble
t2_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (d);
	gdouble                   ps = (gdouble) self->ps;
	gdouble                   area = (max[0] - min[0]) * (max[1] - min[1]);
	gdouble                   covered = 0.0;
	gint                      x0;
	gint                      x1;
	gint                      y0;
	gint                      y1;
	gint                      x;
	gint                      y;

	*material = NULL;
	if (self->w <= 0 || self->h <= 0 || !(ps > 0.0) || !(area > 0.0))
		return 0.0;
	x0 = (gint) CLAMP (floor ((min[0] - (gdouble) self->ox) / ps), 0.0, (gdouble) (self->w - 1));
	x1 = (gint) CLAMP (floor ((max[0] - (gdouble) self->ox) / ps), 0.0, (gdouble) (self->w - 1));
	y0 = (gint) CLAMP (floor ((min[1] - (gdouble) self->oy) / ps), 0.0, (gdouble) (self->h - 1));
	y1 = (gint) CLAMP (floor ((max[1] - (gdouble) self->oy) / ps), 0.0, (gdouble) (self->h - 1));
	for (y = y0; y <= y1; y++)
	{
		gdouble py = (gdouble) self->oy + (gdouble) y * ps;
		gdouble sy = MIN (max[1], py + ps) - MAX (min[1], py);

		if (!(sy > 0.0))
			continue;
		for (x = x0; x <= x1; x++)
		{
			gdouble pxl;
			gdouble sx;

			if (self->pix[y * self->w + x] == 0)
				continue;
			pxl = (gdouble) self->ox + (gdouble) x * ps;
			sx = MIN (max[0], pxl + ps) - MAX (min[0], pxl);
			if (sx > 0.0)
				covered += sx * sy;
		}
	}
	if (covered > 0.0)
		*material = self->material;
	return covered / area;
}

static void
lrg_destructible_terrain2d_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = t2_get_id;
	iface->get_dimension = t2_get_dimension;
	iface->get_bounds = t2_get_bounds;
	iface->get_material = t2_get_material;
	iface->get_state = t2_get_state;
	iface->apply_damage = t2_apply_damage;
	iface->step = t2_step;
	iface->restore = t2_restore;
	iface->attach = t2_attach;
	iface->detach = t2_detach;
	iface->occupancy = t2_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the pixels, run-length encoded
 * ========================================================================== */

/* a falling piece as read, before it is recreated */
typedef struct
{
	gint     w;
	gint     h;
	gfloat   cx;
	gfloat   cy;
	gdouble  age;
	guint8  *pixels;
	gfloat   hull[2 * MAX_HULL];
	guint    n;
	gfloat   motion[LRG_BODY2D_FLOATS];
} SavedIsland;

static void
saved_island_free (gpointer data)
{
	SavedIsland *si = data;

	g_free (si->pixels);
	g_free (si);
}

static const gchar *
t2_state_id (LrgSimStateful *s)
{
	return LRG_DESTRUCTIBLE_TERRAIN2D (s)->id;
}

static void
t2_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (s);
	gsize                     total = (gsize) self->w * self->h;
	gsize                     i = 0;
	guint32                   runs = 0;
	gsize                     k;

	for (k = 0; k < total; runs++)
	{
		guint8 v = self->pix[k];

		while (k < total && self->pix[k] == v)
			k++;
	}
	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->w);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->h);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->craters);
	lrg_state_buffer_write_uint32 (buf, runs);
	while (i < total)
	{
		guint8  v = self->pix[i];
		guint32 len = 0;

		while (i < total && self->pix[i] == v)
		{
			i++;
			len++;
		}
		lrg_state_buffer_write_uint32 (buf, len);
		lrg_state_buffer_write_uint8 (buf, v);
	}
	/* then the falling pieces: their pixels, hull and motion */
	lrg_state_buffer_write_uint32 (buf, self->islands_dirty ? 1u : 0u);
	lrg_state_buffer_write_uint32 (buf, self->islands->len);
	for (i = 0; i < self->islands->len; i++)
	{
		Island       *is = g_ptr_array_index (self->islands, i);
		guint         nf = 0;
		const gfloat *hull = lrg_rigid_body_get_polygon_points (is->body, &nf);
		gsize         q;

		lrg_state_buffer_write_double (buf, is->age);
		lrg_state_buffer_write_uint32 (buf, (guint32) is->w);
		lrg_state_buffer_write_uint32 (buf, (guint32) is->h);
		lrg_state_buffer_write_float (buf, is->cx);
		lrg_state_buffer_write_float (buf, is->cy);
		for (q = 0; q < (gsize) is->w * is->h; q++)
			lrg_state_buffer_write_uint8 (buf, is->pixels[q]);
		lrg_state_buffer_write_uint32 (buf, nf);
		for (q = 0; q < nf; q++)
			lrg_state_buffer_write_float (buf, hull[q]);
		lrg_body2d_write (buf, is->body);
	}
}

static gboolean
t2_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgDestructibleTerrain2D *self = LRG_DESTRUCTIBLE_TERRAIN2D (s);
	gsize                     total = (gsize) self->w * self->h;
	g_autofree guint8        *pix = NULL;
	guint32                   magic;
	guint32                   w;
	guint32                   h;
	guint32                   state;
	guint32                   craters;
	guint32                   runs;
	gsize                     at = 0;
	guint32                   r;
	gint                      i;
	guint32                   dirty;
	guint32                   n_islands;
	g_autoptr(GPtrArray)      islands = NULL;

	magic = lrg_state_buffer_read_uint32 (buf);
	w = lrg_state_buffer_read_uint32 (buf);
	h = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	craters = lrg_state_buffer_read_uint32 (buf);
	runs = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || w != (guint32) self->w || h != (guint32) self->h ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || runs > total)
		goto corrupt;
	pix = g_new (guint8, total);
	for (r = 0; r < runs; r++)
	{
		guint32 len = lrg_state_buffer_read_uint32 (buf);
		guint8  v = lrg_state_buffer_read_uint8 (buf);

		if (!lrg_state_buffer_check (buf, NULL) || len == 0 || len > total - at)
			goto corrupt;
		memset (pix + at, v, len);
		at += len;
	}
	if (at != total)
		goto corrupt;
	dirty = lrg_state_buffer_read_uint32 (buf);
	n_islands = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || dirty > 1 || n_islands > 100000)
		goto corrupt;
	islands = g_ptr_array_new_with_free_func (saved_island_free);
	for (r = 0; r < n_islands; r++)
	{
		SavedIsland *si = g_new0 (SavedIsland, 1);
		guint32      iw;
		guint32      ih;
		guint32      nf;
		gsize        k;

		g_ptr_array_add (islands, si);
		si->age = lrg_state_buffer_read_double (buf);
		iw = lrg_state_buffer_read_uint32 (buf);
		ih = lrg_state_buffer_read_uint32 (buf);
		si->cx = lrg_state_buffer_read_float (buf);
		si->cy = lrg_state_buffer_read_float (buf);
		if (!lrg_state_buffer_check (buf, NULL) || iw == 0 || ih == 0 || iw > (guint32) self->w ||
		    ih > (guint32) self->h || !isfinite (si->age) || !isfinite (si->cx) || !isfinite (si->cy))
			goto corrupt;
		si->w = (gint) iw;
		si->h = (gint) ih;
		si->pixels = g_new (guint8, (gsize) iw * ih);
		for (k = 0; k < (gsize) iw * ih; k++)
			si->pixels[k] = lrg_state_buffer_read_uint8 (buf);
		nf = lrg_state_buffer_read_uint32 (buf);
		if (!lrg_state_buffer_check (buf, NULL) || nf < 6 || nf > 2 * MAX_HULL || nf % 2 != 0)
			goto corrupt;
		si->n = nf;
		for (k = 0; k < nf; k++)
		{
			si->hull[k] = lrg_state_buffer_read_float (buf);
			if (!isfinite (si->hull[k]))
				goto corrupt;
		}
		if (!lrg_body2d_read (buf, si->motion))
			goto corrupt;
	}

	clear_islands (self);
	ensure_original (self);
	memcpy (self->pix, pix, total);
	for (i = 0; i < self->ncx * self->ncy; i++)
	{
		self->chunks[i].dirty = TRUE;
		self->chunks[i].tex_dirty = TRUE;
	}
	/* the pieces, recreated as they were (dropped without a world: they
	 * cannot fall) */
	for (r = 0; self->physics != NULL && r < islands->len; r++)
	{
		SavedIsland *si = g_ptr_array_index (islands, r);
		Island      *is = g_new0 (Island, 1);

		is->w = si->w;
		is->h = si->h;
		is->cx = si->cx;
		is->cy = si->cy;
		is->age = si->age;
		is->pixels = g_steal_pointer (&si->pixels);
		is->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
		if (!lrg_rigid_body_set_polygon_shape (is->body, si->hull, si->n))
			lrg_rigid_body_set_box_shape (is->body, self->ps, self->ps);
		lrg_body2d_apply (is->body, si->motion);
		lrg_physics_world_add_body (self->physics, is->body);
		g_ptr_array_add (self->islands, is);
	}
	/* the outlines now (a physics step may come before our next one);
	 * the island check waits for its step, as it would have */
	for (i = 0; i < self->ncx * self->ncy; i++)
		build_chunk (self, i % self->ncx, i / self->ncx);
	self->islands_dirty = dirty != 0;
	self->state = (LrgDestructibleState) state;
	self->craters = craters;
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "2D terrain state is invalid or truncated");
	return FALSE;
}

static void
lrg_destructible_terrain2d_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = t2_state_id;
	iface->save_state = t2_save_state;
	iface->load_state = t2_load_state;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* paint:
 * RGBA of a material index box (air transparent). */
static guint8 *
paint (LrgDestructibleTerrain2D *self,
       const guint8             *src,
       gint                      stride,
       gint                      w,
       gint                      h)
{
	guint8 *rgba = g_new (guint8, 4 * (gsize) w * h);
	gint    x;
	gint    y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			guint8 v = src[y * stride + x];

			if (v == 0)
				memset (rgba + 4 * ((gsize) y * w + x), 0, 4);
			else
				memcpy (rgba + 4 * ((gsize) y * w + x), self->palette[v], 4);
		}
	return rgba;
}

static Texture2D
make_texture (const guint8 *rgba,
              gint          w,
              gint          h)
{
	Image img;

	img.data = (void *) rgba;
	img.width = w;
	img.height = h;
	img.mipmaps = 1;
	img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	return LoadTextureFromImage (img);
}

void
lrg_destructible_terrain2d_draw (LrgDestructibleTerrain2D *self)
{
	gint  cx;
	gint  cy;
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	if (!IsWindowReady ())
		return;
	for (cy = 0; cy < self->ncy; cy++)
		for (cx = 0; cx < self->ncx; cx++)
		{
			Chunk *c = &self->chunks[cy * self->ncx + cx];
			gint   x0 = cx * self->cs;
			gint   y0 = cy * self->cs;
			gint   w = MIN (self->cs, self->w - x0);
			gint   h = MIN (self->cs, self->h - y0);

			if (c->tex_dirty || !c->has_tex)
			{
				g_autofree guint8 *rgba = paint (self, self->pix + (gsize) y0 * self->w + x0, self->w, w, h);

				if (c->has_tex)
					UpdateTexture (c->tex, rgba);
				else
				{
					c->tex = make_texture (rgba, w, h);
					c->has_tex = TRUE;
				}
				c->tex_dirty = FALSE;
			}
			DrawTexturePro (c->tex, (Rectangle) { 0.0f, 0.0f, (float) w, (float) h },
			                (Rectangle) { self->ox + x0 * self->ps, self->oy + y0 * self->ps, w * self->ps, h * self->ps },
			                (Vector2) { 0.0f, 0.0f }, 0.0f, WHITE);
		}
	for (i = 0; i < self->islands->len; i++)
	{
		Island *is = g_ptr_array_index (self->islands, i);
		gfloat  x;
		gfloat  y;

		if (!is->has_tex)
		{
			g_autofree guint8 *rgba = paint (self, is->pixels, is->w, is->w, is->h);

			is->tex = make_texture (rgba, is->w, is->h);
			is->has_tex = TRUE;
		}
		lrg_rigid_body_get_position (is->body, &x, &y);
		DrawTexturePro (is->tex, (Rectangle) { 0.0f, 0.0f, (float) is->w, (float) is->h },
		                (Rectangle) { x, y, is->w * self->ps, is->h * self->ps },
		                (Vector2) { is->cx * self->ps, is->cy * self->ps },
		                lrg_rigid_body_get_rotation (is->body) * (gfloat) (180.0 / G_PI), WHITE);
	}
}

void
lrg_destructible_terrain2d_release_gpu (LrgDestructibleTerrain2D *self)
{
	gint  i;
	guint k;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN2D (self));
	for (i = 0; self->chunks != NULL && i < self->ncx * self->ncy; i++)
	{
		if (self->chunks[i].has_tex && IsWindowReady ())
			UnloadTexture (self->chunks[i].tex);
		self->chunks[i].has_tex = FALSE;
		self->chunks[i].tex_dirty = TRUE;
	}
	for (k = 0; self->islands != NULL && k < self->islands->len; k++)
	{
		Island *is = g_ptr_array_index (self->islands, k);

		if (is->has_tex && IsWindowReady ())
			UnloadTexture (is->tex);
		is->has_tex = FALSE;
	}
}
