/* lrg-mesh-painter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Painting on a mesh.
 *
 * The uvs are rasterised once: each covered texel knows its place on the
 * mesh.  Those places are sorted into a grid, so a dab visits only the
 * texels near it.  A stroke collects the strongest paint per texel in a
 * mask and shows it over a copy of the layer from before the stroke;
 * overlapping dabs therefore do not add up.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-painter.h"
#include "lrg-texel-map-private.h"
#include "../core/lrg-math3d.h"

#define GRID_MAX       (64)
#define DEFAULT_PADDING (8)
#define FADE_DEGREES   (15.0f)
/* what undo may take: 32 strokes at 2048 x 2048, 8 at 4096 x 4096 */
#define UNDO_BYTES     (G_GUINT64_CONSTANT (512) << 20)

struct _LrgMeshPainter
{
	GObject           parent_instance;

	LrgMeshSurface   *surface;
	LrgImageDocument *document;
	LrgTexelMap      *map;
	gint              width;
	gint              height;
	gfloat            extent;        /* largest side of the bounds */
	gsize             n_covered;

	guint             padding;
	LrgTexelCopy     *gutter;        /* by row; NULL = to be made */
	gsize             n_gutter;

	/* samples by grid cell */
	gint              grid[3];
	gfloat            grid_min[3];
	gfloat            cell;
	gsize            *cell_start;
	guint32          *cell_samples;

	gfloat            radius;
	gfloat            hardness;
	gfloat            color[4];
	gfloat            spacing;
	gfloat            max_angle;
	gboolean          erase;
	GrlImage         *stamp;         /* RGBA8 */

	/* the running stroke */
	gboolean          painting;
	gboolean          recorded;      /* the stroke has its undo step */
	LrgImageLayer    *stroke_layer;  /* the one it began on */
	gfloat            stroke_opacity;
	guint8           *base;          /* the layer before the stroke */
	gfloat           *mask;          /* strongest paint, per texel */
	guint8           *paint;         /* its colour, 3 per texel */
	gboolean          has_last;
	gfloat            last[3];

	/* changed texels: of this update, and since the last question */
	gint              update[4];     /* x0 y0 x1 y1, exclusive ends */
	gint              dirty[4];
};

G_DEFINE_FINAL_TYPE (LrgMeshPainter, lrg_mesh_painter, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_PADDING,
	PROP_BRUSH_RADIUS,
	PROP_BRUSH_HARDNESS,
	PROP_BRUSH_SPACING,
	PROP_MAX_ANGLE,
	PROP_ERASE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
clear_stroke (LrgMeshPainter *self)
{
	g_clear_pointer (&self->base, g_free);
	g_clear_pointer (&self->mask, g_free);
	g_clear_pointer (&self->paint, g_free);
	g_clear_object (&self->stroke_layer);
	self->painting = FALSE;
	self->has_last = FALSE;
}

static void
lrg_mesh_painter_finalize (GObject *object)
{
	LrgMeshPainter *self = LRG_MESH_PAINTER (object);

	clear_stroke (self);
	g_clear_object (&self->surface);
	g_clear_object (&self->document);
	g_clear_object (&self->stamp);
	_lrg_texel_map_free (self->map);
	g_free (self->gutter);
	g_free (self->cell_start);
	g_free (self->cell_samples);

	G_OBJECT_CLASS (lrg_mesh_painter_parent_class)->finalize (object);
}

static void
lrg_mesh_painter_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	LrgMeshPainter *self = LRG_MESH_PAINTER (object);

	switch (prop_id)
	{
	case PROP_PADDING:
		g_value_set_uint (value, self->padding);
		break;
	case PROP_BRUSH_RADIUS:
		g_value_set_float (value, self->radius);
		break;
	case PROP_BRUSH_HARDNESS:
		g_value_set_float (value, self->hardness);
		break;
	case PROP_BRUSH_SPACING:
		g_value_set_float (value, self->spacing);
		break;
	case PROP_MAX_ANGLE:
		g_value_set_float (value, self->max_angle);
		break;
	case PROP_ERASE:
		g_value_set_boolean (value, self->erase);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mesh_painter_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	LrgMeshPainter *self = LRG_MESH_PAINTER (object);

	switch (prop_id)
	{
	case PROP_PADDING:
		lrg_mesh_painter_set_padding (self, g_value_get_uint (value));
		break;
	case PROP_BRUSH_RADIUS:
		lrg_mesh_painter_set_brush_radius (self, g_value_get_float (value));
		break;
	case PROP_BRUSH_HARDNESS:
		lrg_mesh_painter_set_brush_hardness (self, g_value_get_float (value));
		break;
	case PROP_BRUSH_SPACING:
		lrg_mesh_painter_set_brush_spacing (self, g_value_get_float (value));
		break;
	case PROP_MAX_ANGLE:
		lrg_mesh_painter_set_max_angle (self, g_value_get_float (value));
		break;
	case PROP_ERASE:
		lrg_mesh_painter_set_erase (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mesh_painter_class_init (LrgMeshPainterClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_mesh_painter_finalize;
	object_class->get_property = lrg_mesh_painter_get_property;
	object_class->set_property = lrg_mesh_painter_set_property;

	/**
	 * LrgMeshPainter:padding:
	 *
	 * Texels filled around each chart.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PADDING] =
		g_param_spec_uint ("padding", "Padding", "Texels filled around each chart",
		                   0, 1024, DEFAULT_PADDING, flags);

	/**
	 * LrgMeshPainter:brush-radius:
	 *
	 * Radius of the brush in the units of the mesh.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH_RADIUS] =
		g_param_spec_float ("brush-radius", "Brush radius", "Radius in mesh units",
		                    0.0f, G_MAXFLOAT, 0.1f, flags);

	/**
	 * LrgMeshPainter:brush-hardness:
	 *
	 * Part of the radius with full paint.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH_HARDNESS] =
		g_param_spec_float ("brush-hardness", "Brush hardness", "Part of the radius with full paint",
		                    0.0f, 1.0f, 0.5f, flags);

	/**
	 * LrgMeshPainter:brush-spacing:
	 *
	 * Distance between dabs, in radii.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH_SPACING] =
		g_param_spec_float ("brush-spacing", "Brush spacing", "Distance between dabs in radii",
		                    0.01f, 100.0f, 0.25f, flags);

	/**
	 * LrgMeshPainter:max-angle:
	 *
	 * Surface turned further away than this many degrees is not painted.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_ANGLE] =
		g_param_spec_float ("max-angle", "Max angle", "Largest angle to the brush in degrees",
		                    0.0f, 180.0f, 90.0f, flags);

	/**
	 * LrgMeshPainter:erase:
	 *
	 * Whether strokes remove paint.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ERASE] =
		g_param_spec_boolean ("erase", "Erase", "Whether strokes remove paint", FALSE, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_mesh_painter_init (LrgMeshPainter *self)
{
	guint i;

	self->padding = DEFAULT_PADDING;
	self->radius = 0.1f;
	self->hardness = 0.5f;
	self->spacing = 0.25f;
	self->max_angle = 90.0f;
	for (i = 0; i < 4; i++)
		self->color[i] = 1.0f;
}

/* Where a sample is on the mesh. */
static void
sample_position (const gfloat         *positions,
                 const guint32        *indices,
                 const LrgTexelSample *sample,
                 gfloat               *out)
{
	const guint32 *corner = indices + (gsize) sample->triangle * 3;
	const gfloat  *a = positions + (gsize) corner[0] * 3;
	const gfloat  *b = positions + (gsize) corner[1] * 3;
	const gfloat  *c = positions + (gsize) corner[2] * 3;
	gfloat         w = 1.0f - sample->u - sample->v;
	guint          i;

	for (i = 0; i < 3; i++)
		out[i] = a[i] * w + b[i] * sample->u + c[i] * sample->v;
}

/* The unit normal there; the triangle's where the mesh has a zero one. */
static void
sample_normal (const gfloat         *positions,
               const gfloat         *normals,
               const guint32        *indices,
               const LrgTexelSample *sample,
               gfloat               *out)
{
	gfloat length;

	sample_position (normals, indices, sample, out);
	length = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (!(length > 1e-12f))
	{
		const guint32 *corner = indices + (gsize) sample->triangle * 3;
		const gfloat  *a = positions + (gsize) corner[0] * 3;
		const gfloat  *b = positions + (gsize) corner[1] * 3;
		const gfloat  *c = positions + (gsize) corner[2] * 3;
		gfloat         e[3];
		gfloat         f[3];
		guint          i;

		for (i = 0; i < 3; i++)
		{
			e[i] = b[i] - a[i];
			f[i] = c[i] - a[i];
		}
		out[0] = e[1] * f[2] - e[2] * f[1];
		out[1] = e[2] * f[0] - e[0] * f[2];
		out[2] = e[0] * f[1] - e[1] * f[0];
		length = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	}
	if (length > 1e-12f)
	{
		out[0] /= length;
		out[1] /= length;
		out[2] /= length;
	}
}

static gint
grid_index (LrgMeshPainter *self,
            gfloat          value,
            guint           axis)
{
	gfloat at = floorf ((value - self->grid_min[axis]) / self->cell);

	if (!(at > 0.0f))
		return 0;
	return MIN ((gint) MIN (at, 1e6f), self->grid[axis] - 1);
}

/* Sorts the samples into cells by where they are on the mesh. */
static void
build_grid (LrgMeshPainter *self)
{
	const LrgMeshData  *mesh = lrg_mesh_surface_get_mesh (self->surface);
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32      *indices = lrg_mesh_data_get_indices (mesh, NULL);
	g_autofree guint32 *cells = g_new (guint32, MAX (self->map->n_samples, 1));
	gfloat              lo[3];
	gfloat              hi[3];
	gsize               n_cells;
	gsize               i;
	guint               axis;

	lrg_mesh_data_get_bounds (mesh, lo, hi);
	self->extent = MAX (hi[0] - lo[0], MAX (hi[1] - lo[1], hi[2] - lo[2]));
	self->cell = MAX (self->extent / GRID_MAX, 1e-12f);
	for (axis = 0; axis < 3; axis++)
	{
		self->grid_min[axis] = lo[axis];
		self->grid[axis] = CLAMP ((gint) ceilf ((hi[axis] - lo[axis]) / self->cell), 1, GRID_MAX);
	}
	n_cells = (gsize) self->grid[0] * self->grid[1] * self->grid[2];
	self->cell_start = g_new0 (gsize, n_cells + 1);
	self->cell_samples = g_new (guint32, MAX (self->map->n_samples, 1));
	for (i = 0; i < self->map->n_samples; i++)
	{
		gfloat p[3];

		sample_position (positions, indices, &self->map->samples[i], p);
		cells[i] = (guint32) (((gsize) grid_index (self, p[2], 2) * self->grid[1] +
		                       grid_index (self, p[1], 1)) * self->grid[0] + grid_index (self, p[0], 0));
		self->cell_start[cells[i] + 1]++;
	}
	for (i = 0; i < n_cells; i++)
		self->cell_start[i + 1] += self->cell_start[i];
	/* filling moves each start to the next cell's; shift them back after */
	for (i = 0; i < self->map->n_samples; i++)
		self->cell_samples[self->cell_start[cells[i]]++] = (guint32) i;
	for (i = n_cells; i > 0; i--)
		self->cell_start[i] = self->cell_start[i - 1];
	self->cell_start[0] = 0;
}

LrgMeshPainter *
lrg_mesh_painter_new (const LrgMeshData  *mesh,
                      guint               width,
                      guint               height,
                      GError            **error)
{
	g_autoptr(LrgMeshPainter) self = NULL;
	g_autoptr(LrgMeshData)    copy = NULL;
	gsize                     i;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (width >= 1 && width <= LRG_MESH_PAINTER_MAX_SIZE, NULL);
	g_return_val_if_fail (height >= 1 && height <= LRG_MESH_PAINTER_MAX_SIZE, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_mesh_data_validate (mesh, error))
		return NULL;
	copy = lrg_mesh_data_copy (mesh);
	if (!lrg_mesh_data_has_attribute (copy, LRG_MESH_ATTRIBUTE_NORMAL))
		lrg_mesh_data_compute_normals (copy, 180.0f);

	self = g_object_new (LRG_TYPE_MESH_PAINTER, NULL);
	self->width = (gint) width;
	self->height = (gint) height;
	self->map = _lrg_texel_map_new (copy, LRG_MESH_ATTRIBUTE_UV, width, height, TRUE, FALSE, error);
	if (self->map == NULL)
		return NULL;
	self->surface = lrg_mesh_surface_new (copy, NULL, error);
	if (self->surface == NULL)
		return NULL;
	for (i = 0; i < (gsize) width * height; i++)
		if (self->map->first[i] != LRG_TEXEL_NONE)
			self->n_covered++;
	build_grid (self);
	if (self->extent > 0.0f)
		self->radius = self->extent * 0.1f;
	self->document = lrg_image_document_new ((gint) width, (gint) height);
	lrg_image_document_set_undo_limit (self->document,
	                                   (guint) CLAMP (UNDO_BYTES / ((guint64) width * height * 4), 2,
	                                                  lrg_image_document_get_undo_limit (self->document)));
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * Access
 * ========================================================================== */

LrgImageDocument *
lrg_mesh_painter_get_document (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), NULL);

	return self->document;
}

LrgMeshSurface *
lrg_mesh_painter_get_surface (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), NULL);

	return self->surface;
}

GrlImage *
lrg_mesh_painter_get_image (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), NULL);

	/* layer properties change without a mark on the document */
	lrg_image_document_mark_dirty (self->document);
	return lrg_image_document_flatten (self->document);
}

gdouble
lrg_mesh_painter_get_coverage (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0.0);

	return (gdouble) self->n_covered / ((gdouble) self->width * self->height);
}

gboolean
lrg_mesh_painter_take_dirty_rect (LrgMeshPainter *self,
                                  gint           *x,
                                  gint           *y,
                                  gint           *width,
                                  gint           *height)
{
	gboolean any;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);

	any = self->dirty[2] > self->dirty[0];
	if (x != NULL)
		*x = self->dirty[0];
	if (y != NULL)
		*y = self->dirty[1];
	if (width != NULL)
		*width = self->dirty[2] - self->dirty[0];
	if (height != NULL)
		*height = self->dirty[3] - self->dirty[1];
	memset (self->dirty, 0, sizeof self->dirty);
	return any;
}

/* ==========================================================================
 * Brush
 * ========================================================================== */

void
lrg_mesh_painter_set_padding (LrgMeshPainter *self,
                              guint           padding)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	padding = MIN (padding, 1024);
	if (self->padding == padding)
		return;
	self->padding = padding;
	g_clear_pointer (&self->gutter, g_free);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PADDING]);
}

guint
lrg_mesh_painter_get_padding (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0);

	return self->padding;
}

void
lrg_mesh_painter_set_brush_radius (LrgMeshPainter *self,
                                   gfloat          radius)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));
	g_return_if_fail (radius > 0.0f);

	if (self->radius == radius)
		return;
	self->radius = radius;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BRUSH_RADIUS]);
}

gfloat
lrg_mesh_painter_get_brush_radius (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0.0f);

	return self->radius;
}

void
lrg_mesh_painter_set_brush_hardness (LrgMeshPainter *self,
                                     gfloat          hardness)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	hardness = CLAMP (hardness, 0.0f, 1.0f);
	if (self->hardness == hardness)
		return;
	self->hardness = hardness;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BRUSH_HARDNESS]);
}

gfloat
lrg_mesh_painter_get_brush_hardness (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0.0f);

	return self->hardness;
}

void
lrg_mesh_painter_set_brush_color (LrgMeshPainter *self,
                                  gfloat          r,
                                  gfloat          g,
                                  gfloat          b,
                                  gfloat          opacity)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	self->color[0] = CLAMP (r, 0.0f, 1.0f);
	self->color[1] = CLAMP (g, 0.0f, 1.0f);
	self->color[2] = CLAMP (b, 0.0f, 1.0f);
	self->color[3] = CLAMP (opacity, 0.0f, 1.0f);
}

void
lrg_mesh_painter_set_brush_image (LrgMeshPainter *self,
                                  GrlImage       *image)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));
	g_return_if_fail (image == NULL || GRL_IS_IMAGE (image));

	g_clear_object (&self->stamp);
	if (image != NULL)
	{
		self->stamp = grl_image_copy (image);
		grl_image_get_pixels (self->stamp, NULL);   /* to RGBA8 */
	}
}

void
lrg_mesh_painter_set_brush_spacing (LrgMeshPainter *self,
                                    gfloat          spacing)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	spacing = CLAMP (spacing, 0.01f, 100.0f);
	if (self->spacing == spacing)
		return;
	self->spacing = spacing;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BRUSH_SPACING]);
}

gfloat
lrg_mesh_painter_get_brush_spacing (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0.0f);

	return self->spacing;
}

void
lrg_mesh_painter_set_max_angle (LrgMeshPainter *self,
                                gfloat          degrees)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	degrees = CLAMP (degrees, 0.0f, 180.0f);
	if (self->max_angle == degrees)
		return;
	self->max_angle = degrees;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MAX_ANGLE]);
}

gfloat
lrg_mesh_painter_get_max_angle (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), 0.0f);

	return self->max_angle;
}

void
lrg_mesh_painter_set_erase (LrgMeshPainter *self,
                            gboolean        erase)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	erase = !!erase;
	if (self->erase == erase)
		return;
	self->erase = erase;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ERASE]);
}

gboolean
lrg_mesh_painter_get_erase (LrgMeshPainter *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);

	return self->erase;
}

/* ==========================================================================
 * Applying paint
 * ========================================================================== */

/* The active layer's pixels, NULL when it cannot be painted: locked, or not
 * exactly over the document, as texels are places in the document. */
static guint8 *
layer_pixels (LrgMeshPainter *self)
{
	LrgImageLayer *layer = lrg_image_document_get_active_layer (self->document);
	GrlImage      *image;
	gint           x = 0;
	gint           y = 0;

	if (layer == NULL || lrg_image_layer_get_locked (layer))
		return NULL;
	lrg_image_layer_get_offset (layer, &x, &y);
	if (x != 0 || y != 0)
		return NULL;
	image = lrg_image_layer_get_image (layer);
	if (grl_image_get_width (image) != self->width || grl_image_get_height (image) != self->height)
		return NULL;
	return grl_image_get_pixels (image, NULL);
}

static void
ensure_gutter (LrgMeshPainter *self)
{
	g_autofree guint8 *covered = NULL;
	gsize              n = (gsize) self->width * self->height;
	gsize              i;

	if (self->gutter != NULL)
		return;
	covered = g_new (guint8, n);
	for (i = 0; i < n; i++)
		covered[i] = self->map->first[i] != LRG_TEXEL_NONE;
	self->gutter = _lrg_texel_gutter (covered, (guint) self->width, (guint) self->height,
	                                  self->padding, &self->n_gutter);
	if (self->gutter == NULL)
		self->gutter = g_new0 (LrgTexelCopy, 1);
}

static void
grow_rect (gint *rect,
           gint  x0,
           gint  y0,
           gint  x1,
           gint  y1)
{
	if (rect[2] <= rect[0])
	{
		rect[0] = x0;
		rect[1] = y0;
		rect[2] = x1;
		rect[3] = y1;
		return;
	}
	rect[0] = MIN (rect[0], x0);
	rect[1] = MIN (rect[1], y0);
	rect[2] = MAX (rect[2], x1);
	rect[3] = MAX (rect[3], y1);
}

/* Records paint for a texel when it is the strongest so far. */
static void
put_paint (LrgMeshPainter *self,
           guint32         texel,
           gfloat          alpha,
           const gfloat   *color)
{
	gint x = (gint) (texel % (guint) self->width);
	gint y = (gint) (texel / (guint) self->width);

	if (!(alpha > self->mask[texel]))
		return;
	self->mask[texel] = MIN (alpha, 1.0f);
	self->paint[(gsize) texel * 3] = (guint8) (CLAMP (color[0], 0.0f, 1.0f) * 255.0f + 0.5f);
	self->paint[(gsize) texel * 3 + 1] = (guint8) (CLAMP (color[1], 0.0f, 1.0f) * 255.0f + 0.5f);
	self->paint[(gsize) texel * 3 + 2] = (guint8) (CLAMP (color[2], 0.0f, 1.0f) * 255.0f + 0.5f);
	grow_rect (self->update, x, y, x + 1, y + 1);
}

/*
 * show_paint:
 * Puts the mask over the layer as it was, inside the updated rectangle,
 * and fills the texels around the charts there.
 */
static void
show_paint (LrgMeshPainter *self)
{
	guint8 *pixels;
	gint   *r = self->update;
	gint    pad = (gint) self->padding;
	gint    x;
	gint    y;
	gsize   lo;
	gsize   hi;
	gsize   i;

	if (r[2] <= r[0])
		return;
	/* the copy from before belongs to one layer: paint no other with it */
	pixels = lrg_image_document_get_active_layer (self->document) == self->stroke_layer
	         ? layer_pixels (self) : NULL;
	if (pixels == NULL)
	{
		memset (self->update, 0, sizeof self->update);
		return;
	}
	if (!self->recorded)
	{
		/* now, not when the stroke began: one that misses is no step */
		lrg_image_document_push_undo (self->document);
		self->recorded = TRUE;
	}
	for (y = r[1]; y < r[3]; y++)
	{
		for (x = r[0]; x < r[2]; x++)
		{
			gsize         at = (gsize) y * self->width + x;
			gfloat        alpha = self->mask[at] * self->stroke_opacity;
			const guint8 *under = self->base + at * 4;
			guint8       *out = pixels + at * 4;
			gfloat        below;
			gfloat        sum;
			guint         c;

			if (alpha <= 0.0f)
				continue;
			below = under[3] / 255.0f;
			if (self->erase)
			{
				out[3] = (guint8) (below * (1.0f - alpha) * 255.0f + 0.5f);
				continue;
			}
			sum = alpha + below * (1.0f - alpha);
			for (c = 0; c < 3; c++)
				out[c] = (guint8) ((self->paint[at * 3 + c] * alpha + under[c] * below * (1.0f - alpha)) /
				                   sum + 0.5f);
			out[3] = (guint8) (sum * 255.0f + 0.5f);
		}
	}

	/* the gutter copies are sorted by row: find the rows of the rectangle */
	ensure_gutter (self);
	grow_rect (r, MAX (r[0] - pad, 0), MAX (r[1] - pad, 0),
	           MIN (r[2] + pad, self->width), MIN (r[3] + pad, self->height));
	lo = 0;
	hi = self->n_gutter;
	while (lo < hi)
	{
		gsize mid = lo + (hi - lo) / 2;

		if (self->gutter[mid].texel < (guint32) ((gsize) r[1] * self->width))
			lo = mid + 1;
		else
			hi = mid;
	}
	for (i = lo; i < self->n_gutter; i++)
	{
		const LrgTexelCopy *copy = &self->gutter[i];

		if ((gsize) copy->texel >= (gsize) r[3] * self->width)
			break;
		memcpy (pixels + (gsize) copy->texel * 4, pixels + (gsize) copy->source * 4, 4);
	}

	grow_rect (self->dirty, r[0], r[1], r[2], r[3]);
	memset (self->update, 0, sizeof self->update);
	lrg_image_document_mark_dirty (self->document);
}

/* An RGBA8 image between its texel centres, 0 .. 1; clamped at the edge. */
static void
sample_image (const guint8 *pixels,
              gint          width,
              gint          height,
              gfloat        u,
              gfloat        v,
              gfloat       *out)
{
	gfloat x = CLAMP (u, 0.0f, 1.0f) * width - 0.5f;
	gfloat y = CLAMP (v, 0.0f, 1.0f) * height - 0.5f;
	gint   x0 = (gint) floorf (x);
	gint   y0 = (gint) floorf (y);
	gfloat fx = x - x0;
	gfloat fy = y - y0;
	gfloat sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	guint  i;
	guint  c;

	/* weighted with alpha, so clear texels do not bleed their colour */
	for (i = 0; i < 4; i++)
	{
		gint          px = CLAMP (x0 + (gint) (i & 1), 0, width - 1);
		gint          py = CLAMP (y0 + (gint) (i >> 1), 0, height - 1);
		gfloat        w = ((i & 1) ? fx : 1.0f - fx) * ((i >> 1) ? fy : 1.0f - fy);
		const guint8 *p = pixels + ((gsize) py * width + px) * 4;
		gfloat        a = w * p[3] / 255.0f;

		for (c = 0; c < 3; c++)
			sum[c] += a * p[c] / 255.0f;
		sum[3] += a;
	}
	for (c = 0; c < 3; c++)
		out[c] = sum[3] > 0.0f ? sum[c] / sum[3] : 0.0f;
	out[3] = sum[3];
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

gboolean
lrg_mesh_painter_begin_stroke (LrgMeshPainter *self)
{
	const guint8 *pixels;
	gsize         n;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);

	lrg_mesh_painter_end_stroke (self);
	pixels = layer_pixels (self);
	if (pixels == NULL)
		return FALSE;
	self->stroke_layer = g_object_ref (lrg_image_document_get_active_layer (self->document));
	n = (gsize) self->width * self->height;
	self->base = g_memdup2 (pixels, n * 4);
	self->mask = g_new0 (gfloat, n);
	self->paint = g_new0 (guint8, n * 3);
	self->stroke_opacity = self->color[3];
	self->painting = TRUE;
	self->recorded = FALSE;
	self->has_last = FALSE;
	return TRUE;
}

void
lrg_mesh_painter_end_stroke (LrgMeshPainter *self)
{
	g_return_if_fail (LRG_IS_MESH_PAINTER (self));

	if (!self->painting)
		return;
	show_paint (self);
	clear_stroke (self);
}

/* The axes of a stamp on the surface: right and up. */
static void
stamp_axes (const gfloat *normal,
            gfloat       *right,
            gfloat       *up)
{
	gfloat hint[3] = { 0.0f, 1.0f, 0.0f };
	gfloat length;

	if (fabsf (normal[1]) > 0.99f)
	{
		hint[1] = 0.0f;
		hint[2] = normal[1] > 0.0f ? -1.0f : 1.0f;
	}
	right[0] = hint[1] * normal[2] - hint[2] * normal[1];
	right[1] = hint[2] * normal[0] - hint[0] * normal[2];
	right[2] = hint[0] * normal[1] - hint[1] * normal[0];
	length = sqrtf (right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
	length = MAX (length, 1e-12f);
	right[0] /= length;
	right[1] /= length;
	right[2] /= length;
	up[0] = normal[1] * right[2] - normal[2] * right[1];
	up[1] = normal[2] * right[0] - normal[0] * right[2];
	up[2] = normal[0] * right[1] - normal[1] * right[0];
}

/* One dab.  Returns whether any texel was in reach. */
static gboolean
dab (LrgMeshPainter *self,
     const gfloat   *center,
     const gfloat   *normal,
     gfloat          pressure)
{
	const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (self->surface);
	const gfloat      *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat      *normals = lrg_mesh_data_get_normals (mesh, NULL);
	const guint32     *indices = lrg_mesh_data_get_indices (mesh, NULL);
	const guint8      *stamp = NULL;
	gfloat             reach = self->stamp != NULL ? self->radius * (gfloat) G_SQRT2 : self->radius;
	gfloat             least = cosf (self->max_angle * (gfloat) G_PI / 180.0f) - 1e-4f;
	gfloat             right[3];
	gfloat             up[3];
	gint               lo[3];
	gint               hi[3];
	gint               x;
	gint               y;
	gint               z;
	guint              axis;
	gboolean           any = FALSE;

	if (self->stamp != NULL)
	{
		stamp = grl_image_get_pixels (self->stamp, NULL);
		stamp_axes (normal, right, up);
	}
	for (axis = 0; axis < 3; axis++)
	{
		lo[axis] = grid_index (self, center[axis] - reach, axis);
		hi[axis] = grid_index (self, center[axis] + reach, axis);
	}
	for (z = lo[2]; z <= hi[2]; z++)
	for (y = lo[1]; y <= hi[1]; y++)
	for (x = lo[0]; x <= hi[0]; x++)
	{
		gsize cell = ((gsize) z * self->grid[1] + y) * self->grid[0] + x;
		gsize i;

		for (i = self->cell_start[cell]; i < self->cell_start[cell + 1]; i++)
		{
			const LrgTexelSample *sample = &self->map->samples[self->cell_samples[i]];
			gfloat                p[3];
			gfloat                n[3];
			gfloat                d[3];
			gfloat                distance;
			gfloat                alpha;

			sample_position (positions, indices, sample, p);
			d[0] = p[0] - center[0];
			d[1] = p[1] - center[1];
			d[2] = p[2] - center[2];
			distance = (gfloat) sqrt ((gdouble) d[0] * d[0] + (gdouble) d[1] * d[1] + (gdouble) d[2] * d[2]);
			if (distance > reach)
				continue;
			sample_normal (positions, normals, indices, sample, n);
			if (n[0] * normal[0] + n[1] * normal[1] + n[2] * normal[2] < least)
				continue;

			if (stamp != NULL)
			{
				gfloat s = (d[0] * right[0] + d[1] * right[1] + d[2] * right[2]) / self->radius;
				gfloat t = (d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / self->radius;
				gfloat texel[4];

				if (fabsf (s) > 1.0f || fabsf (t) > 1.0f)
					continue;
				sample_image (stamp, grl_image_get_width (self->stamp), grl_image_get_height (self->stamp),
				              0.5f + 0.5f * s, 0.5f - 0.5f * t, texel);
				texel[0] *= self->color[0];
				texel[1] *= self->color[1];
				texel[2] *= self->color[2];
				put_paint (self, sample->texel, texel[3] * pressure, texel);
			}
			else
			{
				gfloat t = distance / self->radius;

				alpha = 1.0f;
				if (t > self->hardness)
				{
					t = (t - self->hardness) / MAX (1.0f - self->hardness, 1e-6f);
					alpha = 1.0f - t * t * (3.0f - 2.0f * t);
				}
				put_paint (self, sample->texel, alpha * pressure, self->color);
			}
			any = TRUE;
		}
	}
	return any;
}

gboolean
lrg_mesh_painter_stroke_to (LrgMeshPainter *self,
                            const gfloat   *point,
                            gfloat          pressure)
{
	LrgMeshPoint at;
	gboolean     any = FALSE;
	guint        n_dabs = 1;
	guint        i;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);

	if (!self->painting || !lrg_mesh_surface_closest_point (self->surface, point, G_MAXFLOAT, &at))
		return FALSE;
	pressure = CLAMP (pressure, 0.0f, 1.0f);
	if (self->has_last)
	{
		/* the squares of a very large mesh do not fit in a float: that
		 * would be infinitely many dabs */
		gdouble dx = (gdouble) at.position[0] - self->last[0];
		gdouble dy = (gdouble) at.position[1] - self->last[1];
		gdouble dz = (gdouble) at.position[2] - self->last[2];
		gdouble steps = sqrt (dx * dx + dy * dy + dz * dz) / ((gdouble) self->radius * self->spacing);

		n_dabs = (guint) CLAMP (ceil (steps), 1.0, 100000.0);
	}
	for (i = 1; i <= n_dabs; i++)
	{
		LrgMeshPoint between = at;

		if (i < n_dabs)
		{
			gfloat t = (gfloat) i / n_dabs;
			gfloat p[3];
			guint  c;

			for (c = 0; c < 3; c++)
				p[c] = self->last[c] + (at.position[c] - self->last[c]) * t;
			if (!lrg_mesh_surface_closest_point (self->surface, p, G_MAXFLOAT, &between))
				continue;
		}
		any |= dab (self, between.position, between.normal, pressure);
	}
	memcpy (self->last, at.position, sizeof self->last);
	self->has_last = TRUE;
	show_paint (self);
	return any;
}

gboolean
lrg_mesh_painter_stroke_ray (LrgMeshPainter *self,
                             const gfloat   *origin,
                             const gfloat   *direction,
                             gfloat          pressure)
{
	LrgMeshPoint hit;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	if (!self->painting)
		return FALSE;
	if (!lrg_mesh_surface_ray_cast (self->surface, origin, direction, G_MAXFLOAT, &hit))
	{
		self->has_last = FALSE;
		return FALSE;
	}
	return lrg_mesh_painter_stroke_to (self, hit.position, pressure);
}

/* ==========================================================================
 * Whole surfaces and images
 * ========================================================================== */

gboolean
lrg_mesh_painter_fill (LrgMeshPainter *self,
                       gint            submesh)
{
	const LrgMeshData *mesh;
	gsize              i;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);

	if (!lrg_mesh_painter_begin_stroke (self))
		return FALSE;
	mesh = lrg_mesh_surface_get_mesh (self->surface);
	for (i = 0; i < self->map->n_samples; i++)
	{
		const LrgTexelSample *sample = &self->map->samples[i];

		if (submesh < 0 || lrg_mesh_data_get_triangle_submesh (mesh, sample->triangle) == (guint) submesh)
			put_paint (self, sample->texel, 1.0f, self->color);
	}
	lrg_mesh_painter_end_stroke (self);
	return TRUE;
}

gboolean
lrg_mesh_painter_paint_vertex_colors (LrgMeshPainter *self)
{
	const LrgMeshData *mesh;
	gboolean           erase;
	gsize              i;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);

	mesh = lrg_mesh_surface_get_mesh (self->surface);
	if (!lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR) ||
	    !lrg_mesh_painter_begin_stroke (self))
		return FALSE;
	erase = self->erase;
	self->erase = FALSE;
	self->stroke_opacity = 1.0f;
	for (i = 0; i < self->map->n_samples; i++)
	{
		const LrgTexelSample *sample = &self->map->samples[i];
		gfloat                color[4];

		lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, sample->triangle, sample->u, sample->v,
		                           color);
		lrg_mesh_data_color_to_srgb (color, color);
		put_paint (self, sample->texel, color[3], color);
	}
	lrg_mesh_painter_end_stroke (self);
	self->erase = erase;
	return TRUE;
}

typedef struct
{
	LrgMeshPainter *self;
	const guint8   *pixels;
	gint            width;
	gint            height;
	const gfloat   *matrix;
	gfloat          inverse[16];
	gboolean        through;
	gfloat         *result;     /* RGBA per sample */
} ProjectJob;

/* out = m * (x, y, z, w) */
static void
transform4 (const gfloat *m,
            gfloat        x,
            gfloat        y,
            gfloat        z,
            gfloat        w,
            gfloat       *out)
{
	guint i;

	for (i = 0; i < 4; i++)
		out[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i] * w;
}

static void
project_range (gsize    first,
               gsize    last,
               gpointer user_data)
{
	ProjectJob        *job = (ProjectJob *) user_data;
	LrgMeshPainter    *self = job->self;
	const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (self->surface);
	const gfloat      *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat      *normals = lrg_mesh_data_get_normals (mesh, NULL);
	const guint32     *indices = lrg_mesh_data_get_indices (mesh, NULL);
	LrgBakeBvh        *bvh = lrg_mesh_surface_get_bvh (self->surface);
	gfloat             lift = self->extent * 1e-4f;
	gsize              i;

	for (i = first; i < last; i++)
	{
		const LrgTexelSample *sample = &self->map->samples[i];
		gfloat               *out = job->result + i * 4;
		gfloat                p[3];
		gfloat                n[3];
		gfloat                clip[4];
		gfloat                eye[4];
		gfloat                to_eye[3];
		gfloat                length;
		gfloat                facing;
		gfloat                angle;
		gfloat                fade;

		sample_position (positions, indices, sample, p);
		transform4 (job->matrix, p[0], p[1], p[2], 1.0f, clip);
		if (!(clip[3] > 1e-12f) || fabsf (clip[0]) > clip[3] || fabsf (clip[1]) > clip[3] ||
		    fabsf (clip[2]) > clip[3])
			continue;
		clip[0] /= clip[3];
		clip[1] /= clip[3];

		/* the same pixel on the near plane: towards the eye */
		transform4 (job->inverse, clip[0], clip[1], -1.0f, 1.0f, eye);
		if (fabsf (eye[3]) < 1e-20f)
			continue;
		to_eye[0] = eye[0] / eye[3] - p[0];
		to_eye[1] = eye[1] / eye[3] - p[1];
		to_eye[2] = eye[2] / eye[3] - p[2];
		length = sqrtf (to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] + to_eye[2] * to_eye[2]);
		if (length > 1e-12f)
		{
			sample_normal (positions, normals, indices, sample, n);
			facing = (n[0] * to_eye[0] + n[1] * to_eye[1] + n[2] * to_eye[2]) / length;
			angle = acosf (CLAMP (facing, -1.0f, 1.0f)) * 180.0f / (gfloat) G_PI;
			fade = self->max_angle >= 180.0f ? 1.0f
			       : CLAMP ((self->max_angle - angle) / FADE_DEGREES, 0.0f, 1.0f);
			if (fade <= 0.0f)
				continue;
			if (!job->through && length > lift)
			{
				gfloat origin[3];
				gfloat side = facing >= 0.0f ? lift : -lift;

				/* start off the surface, on the side the eye is */
				origin[0] = p[0] + n[0] * side;
				origin[1] = p[1] + n[1] * side;
				origin[2] = p[2] + n[2] * side;
				if (lrg_bake_bvh_occluded (bvh, origin, to_eye, lift / length, 1.0f))
					continue;
			}
		}
		else
			fade = 1.0f;
		sample_image (job->pixels, job->width, job->height, 0.5f + 0.5f * clip[0], 0.5f - 0.5f * clip[1],
		              out);
		out[3] *= fade;
	}
}

gboolean
lrg_mesh_painter_project_image (LrgMeshPainter *self,
                                GrlImage       *image,
                                const gfloat   *view_projection,
                                gfloat          opacity,
                                gboolean        through)
{
	g_autoptr(GrlImage) copy = NULL;
	g_autofree gfloat  *result = NULL;
	ProjectJob          job;
	gboolean            erase;
	gsize               i;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);
	g_return_val_if_fail (GRL_IS_IMAGE (image), FALSE);
	g_return_val_if_fail (view_projection != NULL, FALSE);

	copy = grl_image_copy (image);
	job.pixels = grl_image_get_pixels (copy, NULL);
	if (job.pixels == NULL || !lrg_math3d_invert (view_projection, job.inverse) ||
	    !lrg_mesh_painter_begin_stroke (self))
		return FALSE;
	job.self = self;
	job.width = grl_image_get_width (copy);
	job.height = grl_image_get_height (copy);
	job.matrix = view_projection;
	job.through = through;
	job.result = result = g_new0 (gfloat, self->map->n_samples * 4 + 1);
	_lrg_parallel_for (self->map->n_samples, 4096, 0, project_range, &job);

	erase = self->erase;
	self->erase = FALSE;
	self->stroke_opacity = CLAMP (opacity, 0.0f, 1.0f);
	for (i = 0; i < self->map->n_samples; i++)
		put_paint (self, self->map->samples[i].texel, result[i * 4 + 3], result + i * 4);
	lrg_mesh_painter_end_stroke (self);
	self->erase = erase;
	return TRUE;
}

gboolean
lrg_mesh_painter_project_decal (LrgMeshPainter *self,
                                GrlImage       *image,
                                const gfloat   *center,
                                const gfloat   *normal,
                                const gfloat   *up,
                                gfloat          width,
                                gfloat          height,
                                gfloat          depth,
                                gfloat          opacity)
{
	gfloat view[16];
	gfloat projection[16];
	gfloat matrix[16];
	gfloat eye[3];
	gfloat side[3];
	gfloat length;
	guint  i;

	g_return_val_if_fail (LRG_IS_MESH_PAINTER (self), FALSE);
	g_return_val_if_fail (GRL_IS_IMAGE (image), FALSE);
	g_return_val_if_fail (center != NULL && normal != NULL && up != NULL, FALSE);

	length = sqrtf (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	side[0] = up[1] * normal[2] - up[2] * normal[1];
	side[1] = up[2] * normal[0] - up[0] * normal[2];
	side[2] = up[0] * normal[1] - up[1] * normal[0];
	if (!(length > 0.0f) || !(width > 0.0f) || !(height > 0.0f) || !(depth > 0.0f) ||
	    !(side[0] * side[0] + side[1] * side[1] + side[2] * side[2] > 1e-12f * length * length))
		return FALSE;
	for (i = 0; i < 3; i++)
		eye[i] = center[i] + normal[i] / length * depth;
	lrg_math3d_look_at (eye, center, up, view);
	lrg_math3d_ortho (-0.5f * width, 0.5f * width, -0.5f * height, 0.5f * height, 0.0f, 2.0f * depth,
	                  projection);
	lrg_math3d_multiply (projection, view, matrix);
	return lrg_mesh_painter_project_image (self, image, matrix, opacity, TRUE);
}
