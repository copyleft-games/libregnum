/* lrg-sdf-mesher.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSdfMesher: dual marching cubes over slabs of a grid.
 *
 * Numbering inside a cell: corner c has x = bit 0, y = bit 1, z = bit 2.
 * Edge axis * 4 + ob + 2 * oc runs along axis from the corner that has ob
 * along b = axis + 1 and oc along c = axis + 2 (modulo 3).
 */

#include "config.h"

#include <float.h>
#include <string.h>

#include "lrg-sdf-mesher.h"
#include "lrg-modelling-private.h"
#include "lrg-sdf-shape.h"
#include "lrg-sdf-shape-private.h"

#define DEFAULT_RESOLUTION (64)
#define DEFAULT_MEMORY     (G_GUINT64_CONSTANT (256) << 20)
#define MIN_MEMORY         (65536)
#define DEFAULT_CREASE     (30.0f)

/* most cell layers in one slab, and samples along a side of one tile */
#define MAX_SLAB (16)
#define TILE     (32)

/* blocks of at most this many samples a side are evaluated, not tested */
#define SMALL_BLOCK (4)

#define NEWTON_STEPS (4)

/* cosine of two normals in a cell under which an edge runs through it */
#define EDGE_COSINE (0.9)

/* Cosine between the gradient at a point and across its cell over which
 * there is no need to look for an edge */
#define SMOOTH_COSINE (0.9995)

/* how far from the surface, in cells, faces may meet to be an edge */
#define EDGE_ERROR (0.1)

struct _LrgSdfMesher
{
	GObject             parent_instance;

	gfloat              min[3];
	gfloat              max[3];
	guint               resolution;
	gfloat              cell_size;
	guint               threads;
	gfloat              lipschitz;
	gboolean            capped;
	gboolean            sharp;
	gfloat              crease;
	guint64             max_memory;

	LrgSdfMaterialFunc  material_func;
	gpointer            material_data;
	GDestroyNotify      material_destroy;
};

G_DEFINE_FINAL_TYPE (LrgSdfMesher, lrg_sdf_mesher, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_RESOLUTION,
	PROP_CELL_SIZE,
	PROP_THREADS,
	PROP_LIPSCHITZ,
	PROP_CAPPED,
	PROP_SHARP,
	PROP_CREASE_ANGLE,
	PROP_MAX_MEMORY,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_sdf_mesher_finalize (GObject *object)
{
	LrgSdfMesher *self = LRG_SDF_MESHER (object);

	if (self->material_destroy != NULL)
		self->material_destroy (self->material_data);

	G_OBJECT_CLASS (lrg_sdf_mesher_parent_class)->finalize (object);
}

static void
lrg_sdf_mesher_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgSdfMesher *self = LRG_SDF_MESHER (object);

	switch (prop_id)
	{
	case PROP_RESOLUTION:
		g_value_set_uint (value, self->resolution);
		break;
	case PROP_CELL_SIZE:
		g_value_set_float (value, self->cell_size);
		break;
	case PROP_THREADS:
		g_value_set_uint (value, self->threads);
		break;
	case PROP_LIPSCHITZ:
		g_value_set_float (value, self->lipschitz);
		break;
	case PROP_CAPPED:
		g_value_set_boolean (value, self->capped);
		break;
	case PROP_SHARP:
		g_value_set_boolean (value, self->sharp);
		break;
	case PROP_CREASE_ANGLE:
		g_value_set_float (value, self->crease);
		break;
	case PROP_MAX_MEMORY:
		g_value_set_uint64 (value, self->max_memory);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_sdf_mesher_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgSdfMesher *self = LRG_SDF_MESHER (object);

	switch (prop_id)
	{
	case PROP_RESOLUTION:
		lrg_sdf_mesher_set_resolution (self, g_value_get_uint (value));
		break;
	case PROP_CELL_SIZE:
		lrg_sdf_mesher_set_cell_size (self, g_value_get_float (value));
		break;
	case PROP_THREADS:
		lrg_sdf_mesher_set_threads (self, g_value_get_uint (value));
		break;
	case PROP_LIPSCHITZ:
		lrg_sdf_mesher_set_lipschitz (self, g_value_get_float (value));
		break;
	case PROP_CAPPED:
		lrg_sdf_mesher_set_capped (self, g_value_get_boolean (value));
		break;
	case PROP_SHARP:
		lrg_sdf_mesher_set_sharp (self, g_value_get_boolean (value));
		break;
	case PROP_CREASE_ANGLE:
		lrg_sdf_mesher_set_crease_angle (self, g_value_get_float (value));
		break;
	case PROP_MAX_MEMORY:
		lrg_sdf_mesher_set_max_memory (self, g_value_get_uint64 (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_sdf_mesher_class_init (LrgSdfMesherClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_sdf_mesher_finalize;
	object_class->get_property = lrg_sdf_mesher_get_property;
	object_class->set_property = lrg_sdf_mesher_set_property;

	/**
	 * LrgSdfMesher:resolution:
	 *
	 * Cells along the longest side of the bounds.  Used while
	 * #LrgSdfMesher:cell-size is 0.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RESOLUTION] =
		g_param_spec_uint ("resolution", "Resolution", "Cells along the longest side of the bounds",
		                   1, LRG_SDF_MESHER_MAX_RESOLUTION, DEFAULT_RESOLUTION, flags);
	/**
	 * LrgSdfMesher:cell-size:
	 *
	 * Edge length of a cell in units of the field, 0 to follow
	 * #LrgSdfMesher:resolution.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CELL_SIZE] =
		g_param_spec_float ("cell-size", "Cell size", "Edge length of a cell, 0 to follow the resolution",
		                    0.0f, G_MAXFLOAT, 0.0f, flags);
	/**
	 * LrgSdfMesher:threads:
	 *
	 * Threads that call the field and the material function, 0 for one per
	 * processor.  With more than one, both must be safe to call from several
	 * threads at once.  The result does not depend on it.
	 *
	 * Since: 0.34
	 */
	properties[PROP_THREADS] =
		g_param_spec_uint ("threads", "Threads", "Threads that evaluate the field, 0 for one per processor",
		                   0, G_MAXUINT, 1, flags);
	/**
	 * LrgSdfMesher:lipschitz:
	 *
	 * How many times too large the field may report a distance, 1 for a true
	 * distance.  Lets the mesher skip empty space; a value that is too small
	 * makes holes.  0 evaluates every grid point.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LIPSCHITZ] =
		g_param_spec_float ("lipschitz", "Lipschitz",
		                    "How many times too large a distance may be, 0 when unknown",
		                    0.0f, G_MAXFLOAT, 0.0f, flags);
	/**
	 * LrgSdfMesher:capped:
	 *
	 * Whether the mesh is closed where the shape leaves the bounds.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CAPPED] =
		g_param_spec_boolean ("capped", "Capped", "Close the mesh at the bounds", TRUE, flags);
	/**
	 * LrgSdfMesher:sharp:
	 *
	 * Whether hard edges and corners are reproduced instead of rounded over
	 * about one cell.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SHARP] =
		g_param_spec_boolean ("sharp", "Sharp", "Reproduce hard edges and corners", FALSE, flags);
	/**
	 * LrgSdfMesher:crease-angle:
	 *
	 * Angle in degrees from which an edge is shaded hard, with
	 * #LrgSdfMesher:sharp.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CREASE_ANGLE] =
		g_param_spec_float ("crease-angle", "Crease angle", "Angle from which an edge is shaded hard, degrees",
		                    0.0f, 180.0f, DEFAULT_CREASE, flags);
	/**
	 * LrgSdfMesher:max-memory:
	 *
	 * Most bytes for the grid.  The mesh itself is not counted.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_MEMORY] =
		g_param_spec_uint64 ("max-memory", "Max memory", "Most bytes for the grid",
		                     MIN_MEMORY, G_MAXUINT64, DEFAULT_MEMORY, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_sdf_mesher_init (LrgSdfMesher *self)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		self->min[k] = -1.0f;
		self->max[k] = 1.0f;
	}
	self->resolution = DEFAULT_RESOLUTION;
	self->threads = 1;
	self->capped = TRUE;
	self->crease = DEFAULT_CREASE;
	self->max_memory = DEFAULT_MEMORY;
}

LrgSdfMesher *
lrg_sdf_mesher_new (void)
{
	return (LrgSdfMesher *) g_object_new (LRG_TYPE_SDF_MESHER, NULL);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

gboolean
lrg_sdf_mesher_set_bounds (LrgSdfMesher *self,
                           const gfloat *min,
                           const gfloat *max)
{
	gint k;

	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), FALSE);
	g_return_val_if_fail (min != NULL && max != NULL, FALSE);

	for (k = 0; k < 3; k++)
		if (!isfinite (min[k]) || !isfinite (max[k]) || !(max[k] > min[k]))
			return FALSE;
	memcpy (self->min, min, sizeof self->min);
	memcpy (self->max, max, sizeof self->max);
	return TRUE;
}

void
lrg_sdf_mesher_get_bounds (LrgSdfMesher *self,
                           gfloat       *out_min,
                           gfloat       *out_max)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));
	g_return_if_fail (out_min != NULL && out_max != NULL);

	memcpy (out_min, self->min, sizeof self->min);
	memcpy (out_max, self->max, sizeof self->max);
}

void
lrg_sdf_mesher_set_resolution (LrgSdfMesher *self,
                               guint         resolution)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->resolution = CLAMP (resolution, 1, LRG_SDF_MESHER_MAX_RESOLUTION);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RESOLUTION]);
}

guint
lrg_sdf_mesher_get_resolution (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0);

	return self->resolution;
}

void
lrg_sdf_mesher_set_cell_size (LrgSdfMesher *self,
                              gfloat        cell_size)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));
	g_return_if_fail (isfinite (cell_size));

	self->cell_size = MAX (cell_size, 0.0f);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CELL_SIZE]);
}

gfloat
lrg_sdf_mesher_get_cell_size (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0.0f);

	return self->cell_size;
}

void
lrg_sdf_mesher_set_threads (LrgSdfMesher *self,
                            guint         threads)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->threads = threads;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_THREADS]);
}

guint
lrg_sdf_mesher_get_threads (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0);

	return self->threads;
}

void
lrg_sdf_mesher_set_lipschitz (LrgSdfMesher *self,
                              gfloat        lipschitz)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->lipschitz = lipschitz > 0.0f ? lipschitz : 0.0f;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LIPSCHITZ]);
}

gfloat
lrg_sdf_mesher_get_lipschitz (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0.0f);

	return self->lipschitz;
}

void
lrg_sdf_mesher_set_capped (LrgSdfMesher *self,
                           gboolean      capped)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->capped = !!capped;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CAPPED]);
}

gboolean
lrg_sdf_mesher_get_capped (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), FALSE);

	return self->capped;
}

void
lrg_sdf_mesher_set_sharp (LrgSdfMesher *self,
                          gboolean      sharp)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->sharp = !!sharp;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SHARP]);
}

gboolean
lrg_sdf_mesher_get_sharp (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), FALSE);

	return self->sharp;
}

void
lrg_sdf_mesher_set_crease_angle (LrgSdfMesher *self,
                                 gfloat        degrees)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));
	g_return_if_fail (isfinite (degrees));

	self->crease = CLAMP (degrees, 0.0f, 180.0f);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CREASE_ANGLE]);
}

gfloat
lrg_sdf_mesher_get_crease_angle (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0.0f);

	return self->crease;
}

void
lrg_sdf_mesher_set_max_memory (LrgSdfMesher *self,
                               guint64       bytes)
{
	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	self->max_memory = MAX (bytes, MIN_MEMORY);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MAX_MEMORY]);
}

guint64
lrg_sdf_mesher_get_max_memory (LrgSdfMesher *self)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), 0);

	return self->max_memory;
}

void
lrg_sdf_mesher_set_material_func (LrgSdfMesher       *self,
                                  LrgSdfMaterialFunc  func,
                                  gpointer            user_data,
                                  GDestroyNotify      destroy)
{
	GDestroyNotify old_destroy;
	gpointer       old_data;

	g_return_if_fail (LRG_IS_SDF_MESHER (self));

	old_destroy = self->material_destroy;
	old_data = self->material_data;
	self->material_func = func;
	self->material_data = user_data;
	self->material_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy (old_data);
}

/* ==========================================================================
 * Cell table
 *
 * The crossed edges of a cell fall into rings, one per sheet of surface.
 * They are linked over the faces: two crossings on a face belong together,
 * and with four each inside corner keeps its own two.  The rule only looks
 * at the face, so both cells at a face agree on it.
 * ========================================================================== */

typedef struct
{
	guint8 n_sheets;
	gint8  sheet[12];    /* of each edge, -1 when not crossed */
} CellCase;

static CellCase cell_cases[256];

static guint
edge_corner (guint edge,
             guint end)
{
	guint axis = edge / 4;
	guint b = (axis + 1) % 3;
	guint c = (axis + 2) % 3;

	return ((edge & 1) << b) | (((edge >> 1) & 1) << c) | (end << axis);
}

/* The edge between two corners that differ in one bit. */
static guint
corners_edge (guint p,
              guint q)
{
	guint diff = p ^ q;
	guint axis = diff == 1 ? 0 : diff == 2 ? 1 : 2;
	guint b = (axis + 1) % 3;
	guint c = (axis + 2) % 3;

	return axis * 4 + ((p >> b) & 1) + 2 * ((p >> c) & 1);
}

static void
link_edges (guint *group,
            guint  a,
            guint  b)
{
	guint from = group[a];
	guint to = group[b];
	guint i;

	for (i = 0; i < 12; i++)
		if (group[i] == from)
			group[i] = to;
}

static void
build_case (guint mask)
{
	CellCase *out = &cell_cases[mask];
	guint     group[12];
	gint      number[12];
	guint     i;
	guint     face;

	for (i = 0; i < 12; i++)
	{
		group[i] = i;
		number[i] = -1;
	}
	for (face = 0; face < 6; face++)
	{
		guint axis = face / 2;
		guint base = (face & 1) << axis;
		guint b = 1u << ((axis + 1) % 3);
		guint c = 1u << ((axis + 2) % 3);
		guint corner[4];
		guint edge[4];         /* edge i leaves corner i */
		guint crossed[4];
		guint n = 0;

		corner[0] = base;
		corner[1] = base | b;
		corner[2] = base | b | c;
		corner[3] = base | c;
		for (i = 0; i < 4; i++)
		{
			edge[i] = corners_edge (corner[i], corner[(i + 1) % 4]);
			if (((mask >> corner[i]) & 1) != ((mask >> corner[(i + 1) % 4]) & 1))
				crossed[n++] = edge[i];
		}
		if (n == 2)
			link_edges (group, crossed[0], crossed[1]);
		else if (n == 4)
		{
			for (i = 0; i < 4; i++)
				if ((mask >> corner[i]) & 1)
					link_edges (group, edge[i], edge[(i + 3) % 4]);
		}
	}
	out->n_sheets = 0;
	for (i = 0; i < 12; i++)
	{
		out->sheet[i] = -1;
		if (((mask >> edge_corner (i, 0)) & 1) == ((mask >> edge_corner (i, 1)) & 1))
			continue;
		if (number[group[i]] < 0)
			number[group[i]] = out->n_sheets++;
		out->sheet[i] = (gint8) number[group[i]];
	}
}

static void
ensure_cases (void)
{
	static gsize ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint mask;

		for (mask = 0; mask < 256; mask++)
			build_case (mask);
		g_once_init_leave (&ready, 1);
	}
}

/* ==========================================================================
 * Build state
 * ========================================================================== */

/* A vertex to place: a sheet of a cell. */
typedef struct
{
	guint32 cell[3];
	guint8  mask;
	guint8  sheet;
} Site;

typedef struct
{
	/* input */
	LrgSdf3Func         func;
	gpointer            func_data;
	LrgSdfMaterialFunc  material;
	gpointer            material_data;
	gboolean            capped;
	gboolean            sharp;
	gdouble             lipschitz;
	guint               n_threads;
	gdouble             center[3];
	gdouble             half[3];

	/* grid */
	gdouble             origin[3];
	gdouble             cell;
	gdouble             eps;            /* half step of a gradient */
	guint               n[3];           /* cells */
	gsize               row;            /* samples in x */
	gsize               slice;          /* samples in x and y */

	/* slab: samples of the slices slab_z .. slab_z + slab_n */
	gfloat             *samples;
	guint               slab_z;
	guint               slab_n;
	guint               sample_from;    /* first slice to evaluate */
	guint               tiles_x;
	guint               tiles_y;

	/* the cell layer below ([0]) and the current one ([1]) */
	guint8             *masks[2];
	guint32            *bases[2];

	/* output */
	GArray             *sites;          /* of this slab */
	guint32             site_base;      /* vertex of sites[0] */
	GArray             *positions;      /* gfloat[3] */
	GArray             *normals;        /* gfloat[3] */
	GArray             *colors;         /* gfloat[4] */
	GArray             *slots;          /* guint32 */
	GArray             *features;       /* guint8: on an edge of the shape */
	GArray             *quads;          /* guint32[4] */
} Build;

static gdouble
field (const Build   *b,
       const gdouble *p)
{
	gfloat  q[3];
	gdouble d;

	q[0] = (gfloat) p[0];
	q[1] = (gfloat) p[1];
	q[2] = (gfloat) p[2];
	d = b->func (q, b->func_data);
	if (!isfinite (d))
		d = d < 0.0 ? -FLT_MAX : FLT_MAX;
	if (b->capped)
	{
		/* the shape cut by the bounds */
		gdouble outside = 0.0;
		gdouble inside = -G_MAXDOUBLE;
		gint    k;

		for (k = 0; k < 3; k++)
		{
			gdouble e = fabs (p[k] - b->center[k]) - b->half[k];

			outside += e > 0.0 ? e * e : 0.0;
			inside = MAX (inside, e);
		}
		d = MAX (d, outside > 0.0 ? sqrt (outside) : inside);
	}
	return d;
}

static void
gradient (const Build   *b,
          const gdouble *p,
          gdouble       *out)
{
	/* corners of a tetrahedron: four evaluations are enough */
	static const gdouble corners[4][3] = {
		{ 1.0, -1.0, -1.0 }, { -1.0, -1.0, 1.0 }, { -1.0, 1.0, -1.0 }, { 1.0, 1.0, 1.0 }
	};
	gint i;
	gint k;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < 4; i++)
	{
		gdouble q[3];
		gdouble d;

		for (k = 0; k < 3; k++)
			q[k] = p[k] + corners[i][k] * b->eps;
		d = field (b, q);
		for (k = 0; k < 3; k++)
			out[k] += corners[i][k] * d;
	}
	for (k = 0; k < 3; k++)
		out[k] /= 4.0 * b->eps;
}

static void
grid_point (const Build *b,
            gdouble      x,
            gdouble      y,
            gdouble      z,
            gdouble     *out)
{
	out[0] = b->origin[0] + x * b->cell;
	out[1] = b->origin[1] + y * b->cell;
	out[2] = b->origin[2] + z * b->cell;
}

/* ==========================================================================
 * Sampling
 * ========================================================================== */

/* Evaluates the samples lo .. hi - 1 (z counted in the slab). */
static void
sample_block (Build       *b,
              const guint *lo,
              const guint *hi)
{
	guint   size[3];
	guint   x;
	guint   y;
	guint   z;
	gint    axis;
	gint    k;
	gdouble p[3];

	for (k = 0; k < 3; k++)
		size[k] = hi[k] - lo[k];
	axis = size[0] >= size[1] && size[0] >= size[2] ? 0 : size[1] >= size[2] ? 1 : 2;
	if (b->lipschitz > 0.0 && size[axis] > SMALL_BLOCK)
	{
		gdouble reach = 0.0;
		gdouble d;
		guint   middle[3];

		grid_point (b, lo[0] + (size[0] - 1) * 0.5, lo[1] + (size[1] - 1) * 0.5,
		            b->slab_z + lo[2] + (size[2] - 1) * 0.5, p);
		/* the diagonal of a cell more, so that no cell with one of these
		 * samples is crossed: they are not exact */
		for (k = 0; k < 3; k++)
			reach += (gdouble) (size[k] - 1) * (size[k] - 1);
		reach = (sqrt (reach) * 0.5 + 1.733) * b->cell;
		d = field (b, p);
		if (fabs (d) > reach * b->lipschitz)
		{
			for (z = lo[2]; z < hi[2]; z++)
				for (y = lo[1]; y < hi[1]; y++)
					for (x = lo[0]; x < hi[0]; x++)
						b->samples[z * b->slice + y * b->row + x] = (gfloat) d;
			return;
		}
		memcpy (middle, hi, sizeof middle);
		middle[axis] = lo[axis] + size[axis] / 2;
		sample_block (b, lo, middle);
		memcpy (middle, lo, sizeof middle);
		middle[axis] = lo[axis] + size[axis] / 2;
		sample_block (b, middle, hi);
		return;
	}
	for (z = lo[2]; z < hi[2]; z++)
		for (y = lo[1]; y < hi[1]; y++)
			for (x = lo[0]; x < hi[0]; x++)
			{
				grid_point (b, x, y, b->slab_z + z, p);
				b->samples[z * b->slice + y * b->row + x] = (gfloat) field (b, p);
			}
}

static void
sample_tiles (gsize    first,
              gsize    last,
              gpointer user_data)
{
	Build *b = (Build *) user_data;
	gsize  i;

	for (i = first; i < last; i++)
	{
		guint lo[3];
		guint hi[3];

		lo[0] = (guint) (i % b->tiles_x) * TILE;
		lo[1] = (guint) (i / b->tiles_x) * TILE;
		lo[2] = b->sample_from;
		hi[0] = MIN (lo[0] + TILE, b->n[0] + 1);
		hi[1] = MIN (lo[1] + TILE, b->n[1] + 1);
		hi[2] = b->slab_n + 1;
		sample_block (b, lo, hi);
	}
}

/* ==========================================================================
 * Placing vertices
 * ========================================================================== */

/* Eigenvectors (columns of v) and values of a symmetric matrix. */
static void
eigen3 (gdouble a[3][3],
        gdouble v[3][3])
{
	gint sweep;
	gint i;
	gint k;

	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			v[i][k] = i == k ? 1.0 : 0.0;
	for (sweep = 0; sweep < 12; sweep++)
	{
		gint p;
		gint q;

		if (fabs (a[0][1]) + fabs (a[0][2]) + fabs (a[1][2]) < 1e-14)
			break;
		for (p = 0; p < 2; p++)
			for (q = p + 1; q < 3; q++)
			{
				gdouble theta;
				gdouble t;
				gdouble c;
				gdouble s;

				if (fabs (a[p][q]) < 1e-300)
					continue;
				theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
				t = (theta >= 0.0 ? 1.0 : -1.0) / (fabs (theta) + sqrt (theta * theta + 1.0));
				c = 1.0 / sqrt (t * t + 1.0);
				s = t * c;
				for (k = 0; k < 3; k++)
				{
					gdouble x = a[k][p];
					gdouble y = a[k][q];

					a[k][p] = c * x - s * y;
					a[k][q] = s * x + c * y;
				}
				for (k = 0; k < 3; k++)
				{
					gdouble x = a[p][k];
					gdouble y = a[q][k];

					a[p][k] = c * x - s * y;
					a[q][k] = s * x + c * y;
				}
				for (k = 0; k < 3; k++)
				{
					gdouble x = v[k][p];
					gdouble y = v[k][q];

					v[k][p] = c * x - s * y;
					v[k][q] = s * x + c * y;
				}
			}
	}
}

/* Moves @p to where the planes through the crossings meet best.  Directions
 * the planes say little about (along an edge) stay at the mean. */
static void
solve_planes (gdouble  points[12][3],
              gdouble  normals[12][3],
              guint    n,
              gdouble *p)
{
	gdouble a[3][3] = { { 0.0 } };
	gdouble v[3][3];
	gdouble r[3] = { 0.0, 0.0, 0.0 };
	gdouble move[3] = { 0.0, 0.0, 0.0 };
	gdouble largest;
	guint   i;
	gint    j;
	gint    k;

	for (i = 0; i < n; i++)
	{
		gdouble d = 0.0;

		for (k = 0; k < 3; k++)
			d += normals[i][k] * (points[i][k] - p[k]);
		for (j = 0; j < 3; j++)
		{
			r[j] += normals[i][j] * d;
			for (k = 0; k < 3; k++)
				a[j][k] += normals[i][j] * normals[i][k];
		}
	}
	eigen3 (a, v);
	largest = MAX (a[0][0], MAX (a[1][1], a[2][2]));
	for (j = 0; j < 3; j++)
	{
		gdouble along = 0.0;

		if (!(a[j][j] > 0.05 * largest))
			continue;
		for (k = 0; k < 3; k++)
			along += v[k][j] * r[k];
		for (k = 0; k < 3; k++)
			move[k] += v[k][j] * along / a[j][j];
	}
	for (k = 0; k < 3; k++)
		p[k] += move[k];
}

static void
sample_material (const Build  *b,
                 const gfloat *position,
                 const gfloat *normal,
                 gfloat       *color,
                 guint32      *slot)
{
	guint32 found;

	color[0] = color[1] = color[2] = color[3] = 1.0f;
	found = b->material (position, normal, color, b->material_data);
	*slot = MIN (found, 65535u);
}

/* The gradient at @p of what the corners of a cell say. */
static void
cell_gradient (const Build   *b,
               const gfloat  *base,
               const gdouble *lo,
               const gdouble *p,
               gdouble       *out)
{
	gdouble t[3];
	guint   c;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		t[k] = (p[k] - lo[k]) / b->cell;
		out[k] = 0.0;
	}
	for (c = 0; c < 8; c++)
	{
		gdouble v = base[((c >> 2) & 1) * b->slice + ((c >> 1) & 1) * b->row + (c & 1)];
		gdouble w[3];

		for (k = 0; k < 3; k++)
			w[k] = (c >> k) & 1 ? t[k] : 1.0 - t[k];
		out[0] += (c & 1 ? v : -v) * w[1] * w[2];
		out[1] += ((c >> 1) & 1 ? v : -v) * w[0] * w[2];
		out[2] += ((c >> 2) & 1 ? v : -v) * w[0] * w[1];
	}
	for (k = 0; k < 3; k++)
		out[k] /= b->cell;
}

/* A crossed edge of a cell. */
typedef struct
{
	guint   axis;
	gdouble t;       /* place along the edge */
	gdouble v0;      /* the field at its ends */
	gdouble v1;
} Crossing;

/* Finds the crossings exactly, since the field may bend along an edge, and
 * the normals there.  Returns the least agreement of two of them. */
static gdouble
refine_crossings (const Build    *b,
                  const Crossing *crossings,
                  guint           n,
                  const gdouble  *lo,
                  gdouble         points[12][3],
                  gdouble         normals[12][3])
{
	gdouble least = 1.0;
	guint   i;
	guint   j;

	for (i = 0; i < n; i++)
	{
		guint   axis = crossings[i].axis;
		gdouble v0 = crossings[i].v0;
		gdouble v1 = crossings[i].v1;
		gdouble t = crossings[i].t;
		gdouble t0 = 0.0;
		gdouble t1 = 1.0;
		gdouble at = points[i][axis];
		gint    step;

		for (step = 0; step < 6; step++)
		{
			gdouble d;

			points[i][axis] = at;
			d = field (b, points[i]);
			if (fabs (d) < 1e-4 * b->cell)
				break;
			if ((d < 0.0) == (v0 < 0.0))
			{
				t0 = t;
				v0 = d;
			}
			else
			{
				t1 = t;
				v1 = d;
			}
			t = t0 + (t1 - t0) * CLAMP (v0 / (v0 - v1), 0.05, 0.95);
			at = lo[axis] + b->cell * t;
		}
		gradient (b, points[i], normals[i]);
		if (!_lrg_mv_normalize (normals[i]))
			normals[i][0] = normals[i][1] = normals[i][2] = 0.0;
		for (j = 0; j < i; j++)
			least = MIN (least, _lrg_mv_dot (normals[j], normals[i]));
	}
	return least;
}

/* The mean of the crossings, moved to where their planes meet. */
static void
meet_planes (gdouble  points[12][3],
             gdouble  normals[12][3],
             guint    n,
             gdouble *p)
{
	guint i;
	gint  k;

	for (k = 0; k < 3; k++)
	{
		p[k] = 0.0;
		for (i = 0; i < n; i++)
			p[k] += points[i][k];
		p[k] /= n;
	}
	solve_planes (points, normals, n, p);
}

/* Moves @p onto the surface.  It stays in its cell so that nothing folds. */
static void
move_to_surface (const Build   *b,
                 const gdouble *lo,
                 gdouble       *p)
{
	gdouble d;
	gint    step;
	gint    k;

	for (k = 0; k < 3; k++)
		p[k] = CLAMP (p[k], lo[k], lo[k] + b->cell);
	d = field (b, p);
	for (step = 0; step < NEWTON_STEPS && fabs (d) > 1e-5 * b->cell; step++)
	{
		gdouble g[3];
		gdouble q[3];
		gdouble dq;
		gdouble gg;
		gdouble scale;

		gradient (b, p, g);
		gg = _lrg_mv_dot (g, g);
		if (!(gg > 1e-12) || !isfinite (gg))
			break;
		scale = CLAMP (d / sqrt (gg), -0.5 * b->cell, 0.5 * b->cell) / sqrt (gg);
		for (k = 0; k < 3; k++)
			q[k] = CLAMP (p[k] - g[k] * scale, lo[k], lo[k] + b->cell);
		dq = field (b, q);
		if (!(fabs (dq) < fabs (d)))
			break;
		memcpy (p, q, sizeof q);
		d = dq;
	}
}

/* Without sharp edges a vertex goes from the mean of the crossings straight
 * to the surface.  At an edge of the shape that is one side or the other, as
 * it happens, and the edge would come out torn.  There this puts @p on the
 * edge and @normal, with which the edge looks round, between the sides, and
 * returns %TRUE. */
static gboolean
settle_on_edge (const Build    *b,
                const Crossing *crossings,
                guint           n,
                gboolean        one_sheet,
                const gfloat   *base,
                const gdouble  *lo,
                gdouble         points[12][3],
                gdouble        *p,
                gdouble        *normal)
{
	gdouble normals[12][3];
	gdouble wide[3];
	gdouble edge[3];
	gdouble sum[3] = { 0.0, 0.0, 0.0 };
	gdouble slope;
	guint   i;
	gint    k;

	/* the corners of the cell see both sides */
	cell_gradient (b, base, lo, p, wide);
	slope = sqrt (_lrg_mv_dot (wide, wide));
	if (one_sheet && _lrg_mv_normalize (wide) && _lrg_mv_dot (wide, normal) > SMOOTH_COSINE)
		return FALSE;
	if (refine_crossings (b, crossings, n, lo, points, normals) >= EDGE_COSINE)
		return FALSE;
	meet_planes (points, normals, n, edge);
	/* the planes at a tight curve meet outside it */
	if (!(fabs (field (b, edge)) <= EDGE_ERROR * b->cell * slope))
		return FALSE;
	/* every side counts once, however many crossings it has */
	for (i = 0; i < n; i++)
	{
		guint alike = 0;
		guint j;

		for (j = 0; j < n; j++)
			alike += _lrg_mv_dot (normals[i], normals[j]) > EDGE_COSINE;
		for (k = 0; k < 3 && alike > 0; k++)
			sum[k] += normals[i][k] / alike;
	}
	if (!_lrg_mv_normalize (sum))
		return FALSE;
	move_to_surface (b, lo, edge);
	memcpy (p, edge, sizeof edge);
	memcpy (normal, sum, sizeof sum);
	return TRUE;
}

static void
place_site (Build      *b,
            const Site *site,
            guint32     vertex)
{
	const CellCase *cell = &cell_cases[site->mask];
	const gfloat   *base = b->samples + (site->cell[2] - b->slab_z) * b->slice +
	                       site->cell[1] * b->row + site->cell[0];
	Crossing        crossings[12];
	gdouble         points[12][3];
	gdouble         normals[12][3];
	gdouble         lo[3];
	gdouble         p[3] = { 0.0, 0.0, 0.0 };
	gdouble         g[3];
	guint           n = 0;
	guint           e;
	gint            k;
	gfloat         *position = &g_array_index (b->positions, gfloat, (gsize) vertex * 3);
	gfloat         *normal = &g_array_index (b->normals, gfloat, (gsize) vertex * 3);

	grid_point (b, site->cell[0], site->cell[1], site->cell[2], lo);
	for (e = 0; e < 12; e++)
	{
		guint   c0;
		guint   c1;
		gdouble v0;
		gdouble v1;
		gdouble t;

		if (cell->sheet[e] != (gint8) site->sheet)
			continue;
		c0 = edge_corner (e, 0);
		c1 = edge_corner (e, 1);
		v0 = base[((c0 >> 2) & 1) * b->slice + ((c0 >> 1) & 1) * b->row + (c0 & 1)];
		v1 = base[((c1 >> 2) & 1) * b->slice + ((c1 >> 1) & 1) * b->row + (c1 & 1)];
		t = v0 / (v0 - v1);
		if (!isfinite (t))
			t = 0.5;
		for (k = 0; k < 3; k++)
			points[n][k] = lo[k] + b->cell * ((c0 >> k & 1) + ((guint) k == e / 4 ? t : 0.0));
		crossings[n].axis = e / 4;
		crossings[n].t = t;
		crossings[n].v0 = v0;
		crossings[n].v1 = v1;
		for (k = 0; k < 3; k++)
			p[k] += points[n][k];
		n++;
	}
	for (k = 0; k < 3; k++)
		p[k] /= n;
	if (b->sharp)
	{
		g_array_index (b->features, guint8, vertex) =
			refine_crossings (b, crossings, n, lo, points, normals) < EDGE_COSINE;
		meet_planes (points, normals, n, p);
	}

	move_to_surface (b, lo, p);
	gradient (b, p, g);
	if (!_lrg_mv_normalize (g))
	{
		/* a flat spot of the field: the direction across the cell */
		g[0] = g[1] = g[2] = 0.0;
		for (e = 0; e < 8; e++)
			for (k = 0; k < 3; k++)
				g[k] += ((e >> k) & 1 ? 1.0 : -1.0) * ((site->mask >> e) & 1 ? -1.0 : 1.0);
		if (!_lrg_mv_normalize (g))
			g[1] = 1.0;
	}
	if (!b->sharp)
		g_array_index (b->features, guint8, vertex) =
			settle_on_edge (b, crossings, n, cell->n_sheets == 1, base, lo, points, p, g);
	for (k = 0; k < 3; k++)
	{
		position[k] = (gfloat) p[k];
		normal[k] = (gfloat) g[k];
	}
	if (b->material != NULL && !b->sharp)
		sample_material (b, position, normal, &g_array_index (b->colors, gfloat, (gsize) vertex * 4),
		                 &g_array_index (b->slots, guint32, vertex));
}

static void
place_sites (gsize    first,
             gsize    last,
             gpointer user_data)
{
	Build *b = (Build *) user_data;
	gsize  i;

	for (i = first; i < last; i++)
		place_site (b, &g_array_index (b->sites, Site, i), b->site_base + (guint32) i);
}

/* ==========================================================================
 * Cells
 * ========================================================================== */

/* The vertex of a crossed edge in a cell of layer @layer. */
static guint32
cell_vertex (const Build *b,
             guint        layer,
             guint        x,
             guint        y,
             guint        edge)
{
	gsize i = (gsize) y * b->n[0] + x;

	return b->bases[layer][i] + (guint32) cell_cases[b->masks[layer][i]].sheet[edge];
}

/* Finds the vertices and quads of one layer of cells.  FALSE when the mesh
 * gets too large. */
static gboolean
scan_layer (Build *b,
            guint  z)
{
	const gfloat *below = b->samples + (z - b->slab_z) * b->slice;
	const gfloat *above = below + b->slice;
	guint         x;
	guint         y;

	for (y = 0; y < b->n[1]; y++)
	{
		const gfloat *r00 = below + y * b->row;
		const gfloat *r10 = r00 + b->row;
		const gfloat *r01 = above + y * b->row;
		const gfloat *r11 = r01 + b->row;
		gsize         i = (gsize) y * b->n[0];
		guint         left;

		left = (guint) (r00[0] < 0.0f) | (guint) (r10[0] < 0.0f) << 2 |
		       (guint) (r01[0] < 0.0f) << 4 | (guint) (r11[0] < 0.0f) << 6;
		for (x = 0; x < b->n[0]; x++, i++)
		{
			guint right = (guint) (r00[x + 1] < 0.0f) | (guint) (r10[x + 1] < 0.0f) << 2 |
			              (guint) (r01[x + 1] < 0.0f) << 4 | (guint) (r11[x + 1] < 0.0f) << 6;
			guint mask = left | right << 1;
			guint sheet;
			guint axis;

			left = right;
			b->masks[1][i] = (guint8) mask;
			if (mask == 0 || mask == 255)
				continue;
			b->bases[1][i] = b->site_base + b->sites->len;
			for (sheet = 0; sheet < cell_cases[mask].n_sheets; sheet++)
			{
				Site site;

				site.cell[0] = x;
				site.cell[1] = y;
				site.cell[2] = z;
				site.mask = (guint8) mask;
				site.sheet = (guint8) sheet;
				g_array_append_val (b->sites, site);
			}

			/* the three edges at the lowest corner */
			for (axis = 0; axis < 3; axis++)
			{
				guint   at[3];
				guint32 quad[4];
				guint   ob = (axis + 1) % 3;
				guint   oc = (axis + 2) % 3;
				guint   j;

				if ((mask & 1) == ((mask >> (1u << axis)) & 1))
					continue;
				at[0] = x;
				at[1] = y;
				at[2] = z;
				if (at[ob] == 0 || at[oc] == 0)
					continue;
				/* round the edge, counter-clockwise from its end */
				for (j = 0; j < 4; j++)
				{
					guint back_b = j == 1 || j == 2;
					guint back_c = j == 2 || j == 3;
					guint cell[3];

					memcpy (cell, at, sizeof cell);
					cell[ob] -= back_b;
					cell[oc] -= back_c;
					quad[mask & 1 ? j : 3 - j] =
						cell_vertex (b, cell[2] == z ? 1 : 0, cell[0], cell[1],
						             axis * 4 + back_b + 2 * back_c);
				}
				g_array_append_vals (b->quads, quad, 4);
			}
		}
	}
	return (guint64) b->site_base + b->sites->len < G_MAXINT32 / 4 && b->quads->len < G_MAXUINT / 4;
}

/* Runs over the grid.  FALSE when the mesh gets too large. */
static gboolean
scan_grid (Build *b,
           guint  slab)
{
	guint z = 0;

	while (z < b->n[2])
	{
		guint layer;

		b->slab_z = z;
		b->slab_n = MIN (slab, b->n[2] - z);
		b->sample_from = z > 0 ? 1 : 0;
		_lrg_modelling_parallel ((gsize) b->tiles_x * b->tiles_y, 1, b->n_threads, sample_tiles, b);

		g_array_set_size (b->sites, 0);
		for (layer = 0; layer < b->slab_n; layer++)
		{
			guint8  *masks = b->masks[0];
			guint32 *bases = b->bases[0];

			b->masks[0] = b->masks[1];
			b->masks[1] = masks;
			b->bases[0] = b->bases[1];
			b->bases[1] = bases;
			if (!scan_layer (b, z + layer))
				return FALSE;
		}
		if (b->sites->len > 0)
		{
			gsize total = (gsize) b->site_base + b->sites->len;

			g_array_set_size (b->positions, (guint) (total * 3));
			g_array_set_size (b->normals, (guint) (total * 3));
			if (b->material != NULL && !b->sharp)
			{
				g_array_set_size (b->colors, (guint) (total * 4));
				g_array_set_size (b->slots, (guint) total);
			}
			g_array_set_size (b->features, (guint) total);
			_lrg_modelling_parallel (b->sites->len, 256, b->n_threads, place_sites, b);
			b->site_base = (guint32) total;
		}
		memcpy (b->samples, b->samples + b->slab_n * b->slice, b->slice * sizeof (gfloat));
		z += b->slab_n;
	}
	return TRUE;
}

/* ==========================================================================
 * The mesh
 * ========================================================================== */

static gdouble
quad_agreement (const Build   *b,
                const guint32 *t)
{
	const gfloat *positions = (const gfloat *) (gpointer) b->positions->data;
	const gfloat *normals = (const gfloat *) (gpointer) b->normals->data;
	gdouble       n[3];
	gdouble       least = 1.0;
	gint          i;

	_lrg_mv_triangle (positions + (gsize) t[0] * 3, positions + (gsize) t[1] * 3,
	                  positions + (gsize) t[2] * 3, n);
	if (!_lrg_mv_normalize (n))
		return -1.0;
	for (i = 0; i < 3; i++)
	{
		const gfloat *v = normals + (gsize) t[i] * 3;

		least = MIN (least, n[0] * v[0] + n[1] * v[1] + n[2] * v[2]);
	}
	return least;
}

static GArray *
split_quads (const Build *b)
{
	const guint32 *quads = (const guint32 *) (gpointer) b->quads->data;
	const gfloat  *positions = (const gfloat *) (gpointer) b->positions->data;
	GArray        *out = g_array_sized_new (FALSE, FALSE, sizeof (guint32), b->quads->len / 2 * 3);
	guint          i;

	for (i = 0; i < b->quads->len; i += 4)
	{
		const guint32 *q = quads + i;
		guint32        one[6];
		guint32        two[6];
		const guint32 *use;
		gdouble        d1 = 0.0;
		gdouble        d2 = 0.0;
		gdouble        a1;
		gdouble        a2;
		gboolean       on1;
		gboolean       on2;
		gint           k;

		one[0] = q[0]; one[1] = q[1]; one[2] = q[2];
		one[3] = q[0]; one[4] = q[2]; one[5] = q[3];
		two[0] = q[1]; two[1] = q[2]; two[2] = q[3];
		two[3] = q[1]; two[4] = q[3]; two[5] = q[0];
		for (k = 0; k < 3; k++)
		{
			gdouble e1 = (gdouble) positions[(gsize) q[0] * 3 + (gsize) k] - positions[(gsize) q[2] * 3 + (gsize) k];
			gdouble e2 = (gdouble) positions[(gsize) q[1] * 3 + (gsize) k] - positions[(gsize) q[3] * 3 + (gsize) k];

			d1 += e1 * e1;
			d2 += e2 * e2;
		}
		a1 = MIN (quad_agreement (b, one), quad_agreement (b, one + 3));
		a2 = MIN (quad_agreement (b, two), quad_agreement (b, two + 3));
		/* along an edge of the shape, never across; otherwise the
		 * shorter diagonal, unless the other follows the surface clearly
		 * better */
		on1 = g_array_index (b->features, guint8, q[0]) && g_array_index (b->features, guint8, q[2]);
		on2 = g_array_index (b->features, guint8, q[1]) && g_array_index (b->features, guint8, q[3]);
		use = d1 <= d2 ? one : two;
		if (on1 != on2 && (on1 ? a1 : a2) > 0.0)
			use = on1 ? one : two;
		else if (a1 > a2 + 0.05)
			use = one;
		else if (a2 > a1 + 0.05)
			use = two;
		g_array_append_vals (out, use, 6);
	}
	return out;
}

/* One submesh per material slot in use. */
static void
assign_slots (LrgMeshData   *mesh,
              const guint32 *slots,
              guint          n_slots)
{
	guint                n = lrg_mesh_data_get_n_triangles (mesh);
	const guint32       *indices = lrg_mesh_data_get_indices (mesh, NULL);
	g_autofree guint32  *of = NULL;
	g_autofree guint32  *submesh = NULL;
	guint32              highest = 0;
	guint                i;

	for (i = 0; i < n_slots; i++)
		highest = MAX (highest, slots[i]);
	if (highest == 0)
		return;
	of = g_new (guint32, n);
	submesh = g_new0 (guint32, (gsize) highest + 1);
	for (i = 0; i < n; i++)
	{
		guint32 a = slots[indices[(gsize) i * 3]];
		guint32 b = slots[indices[(gsize) i * 3 + 1]];
		guint32 c = slots[indices[(gsize) i * 3 + 2]];

		of[i] = b == c ? b : a;
		submesh[of[i]] = 1;
	}
	{
		g_autofree guint32    *copy = (guint32 *) g_memdup2 (indices, (gsize) n * 3 * sizeof (guint32));
		guint32                next = 0;
		gboolean               first = TRUE;

		/* all triangles go to the first submesh, then to their own */
		lrg_mesh_data_set_indices (mesh, NULL, 0);
		for (i = 0; i <= highest; i++)
		{
			if (submesh[i] == 0)
				continue;
			lrg_mesh_data_begin_submesh (mesh, NULL, i);
			submesh[i] = next++;
			if (first)
				lrg_mesh_data_add_indices (mesh, copy, (gsize) n * 3);
			first = FALSE;
		}
	}
	for (i = 0; i < n; i++)
		of[i] = submesh[of[i]];
	if (!lrg_mesh_data_assign_submeshes (mesh, of, n))
		g_warn_if_reached ();
}

/* With hard edges the material is looked up when the vertices are split, so
 * that it changes exactly at the edge. */
typedef struct
{
	const Build  *b;
	const gfloat *points;
	const gfloat *normals;
	gfloat       *colors;
	guint32      *slots;
} Painting;

static void
paint_vertices (gsize    first,
                gsize    last,
                gpointer user_data)
{
	Painting *p = (Painting *) user_data;
	gsize     i;

	for (i = first; i < last; i++)
		sample_material (p->b, p->points + i * 3, p->normals + i * 3, p->colors + i * 4, p->slots + i);
}

static void
paint_mesh (const Build *b,
            LrgMeshData *mesh)
{
	g_autofree gfloat  *points = _lrg_modelling_sample_points (mesh);
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	g_autofree guint32 *slots = g_new (guint32, n);
	Painting            p;

	p.b = b;
	p.points = points;
	p.colors = lrg_mesh_data_edit_colors (mesh);
	p.normals = lrg_mesh_data_get_normals (mesh, NULL);
	p.slots = slots;
	_lrg_modelling_parallel (n, 256, b->n_threads, paint_vertices, &p);
	assign_slots (mesh, slots, n);
}

static LrgMeshData *
finish_mesh (Build   *b,
             gfloat   crease,
             GError **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GArray)      triangles = split_quads (b);

	mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) b->positions->data, b->positions->len,
	                                         (const guint32 *) (gpointer) triangles->data, triangles->len, error);
	if (mesh == NULL)
		return NULL;
	lrg_mesh_data_set_normals (mesh, (const gfloat *) (gpointer) b->normals->data, b->normals->len);
	lrg_mesh_data_set_smooth (mesh, TRUE);
	if (b->material != NULL && !b->sharp)
	{
		lrg_mesh_data_set_colors (mesh, (const gfloat *) (gpointer) b->colors->data, b->colors->len);
		assign_slots (mesh, (const guint32 *) (gpointer) b->slots->data, b->slots->len);
	}
	if (b->sharp)
	{
		/* hard edges come from the triangles, the rest keeps the normals
		 * of the field */
		const gfloat *exact = (const gfloat *) (gpointer) b->normals->data;
		gfloat       *normals;
		guint         i;

		lrg_mesh_data_compute_normals (mesh, crease);
		normals = lrg_mesh_data_edit_normals (mesh);
		for (i = 0; i < b->features->len; i++)
		{
			gfloat       *n = normals + (gsize) i * 3;
			const gfloat *e = exact + (gsize) i * 3;

			if (!g_array_index (b->features, guint8, i) && n[0] * e[0] + n[1] * e[1] + n[2] * e[2] > 0.9f)
				memcpy (n, e, 3 * sizeof (gfloat));
		}
		if (b->material != NULL)
			paint_mesh (b, mesh);
	}
	/* cells at an open border have vertices no quad uses */
	lrg_mesh_data_remove_unused_vertices (mesh);
	return (LrgMeshData *) g_steal_pointer (&mesh);
}

static LrgMeshData *
build (LrgSdfMesher       *self,
       const gfloat       *min,
       const gfloat       *max,
       gdouble             lipschitz,
       guint               threads,
       LrgSdf3Func         func,
       gpointer            func_data,
       LrgSdfMaterialFunc  material,
       gpointer            material_data,
       GError            **error)
{
	Build        b;
	LrgMeshData *mesh = NULL;
	gdouble      longest = 0.0;
	guint64      slice_bytes;
	guint64      layer_bytes;
	guint64      room;
	guint        slab;
	gboolean     fits;
	gint         k;

	ensure_cases ();
	memset (&b, 0, sizeof b);
	b.func = func;
	b.func_data = func_data;
	b.material = material;
	b.material_data = material_data;
	b.capped = self->capped;
	b.sharp = self->sharp;
	/* the bounds that cut the shape are a true distance */
	b.lipschitz = lipschitz > 0.0 && self->capped ? MAX (lipschitz, 1.0) : lipschitz;
	b.n_threads = _lrg_modelling_n_threads (threads);
	for (k = 0; k < 3; k++)
	{
		b.center[k] = 0.5 * ((gdouble) min[k] + max[k]);
		b.half[k] = 0.5 * ((gdouble) max[k] - min[k]);
		longest = MAX (longest, 2.0 * b.half[k]);
	}
	b.cell = self->cell_size > 0.0f ? self->cell_size : longest / self->resolution;
	for (k = 0; k < 3; k++)
	{
		/* half a cell of air all round when the bounds cut the shape */
		gdouble cells = ceil (2.0 * b.half[k] / b.cell - 1e-4) + (self->capped ? 1.0 : 0.0);

		if (!(cells <= LRG_SDF_MESHER_MAX_RESOLUTION + 1))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
			             "a grid of %.0f cells is too fine (at most %d along an axis)",
			             cells, LRG_SDF_MESHER_MAX_RESOLUTION);
			return NULL;
		}
		b.n[k] = (guint) MAX (cells, 1.0);
		b.origin[k] = b.center[k] - 0.5 * b.n[k] * b.cell;
	}
	b.eps = 0.05 * b.cell;
	/* no smaller than what single precision resolves out there */
	for (k = 0; k < 3; k++)
		b.eps = MAX (b.eps, 1e-5 * (fabs (b.center[k]) + b.half[k]));
	b.row = (gsize) b.n[0] + 1;
	b.slice = b.row * (b.n[1] + 1);
	b.tiles_x = (b.n[0] + TILE) / TILE;
	b.tiles_y = (b.n[1] + TILE) / TILE;

	slice_bytes = (guint64) b.slice * sizeof (gfloat);
	layer_bytes = (guint64) b.n[0] * b.n[1] * 2 * (sizeof (guint8) + sizeof (guint32));
	if (self->max_memory < layer_bytes + 2 * slice_bytes)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "a grid of %u x %u cells needs %" G_GUINT64_FORMAT " bytes, more than the limit of %"
		             G_GUINT64_FORMAT, b.n[0], b.n[1], layer_bytes + 2 * slice_bytes, self->max_memory);
		return NULL;
	}
	room = (self->max_memory - layer_bytes) / slice_bytes - 1;
	slab = (guint) MIN (MIN (room, MAX_SLAB), b.n[2]);

	b.samples = (gfloat *) g_try_malloc_n ((gsize) slab + 1, (gsize) slice_bytes);
	for (k = 0; k < 2; k++)
	{
		b.masks[k] = (guint8 *) g_try_malloc_n (b.n[0], b.n[1]);
		b.bases[k] = (guint32 *) g_try_malloc_n (b.n[0], b.n[1] * sizeof (guint32));
	}
	if (b.samples == NULL || b.masks[0] == NULL || b.masks[1] == NULL || b.bases[0] == NULL || b.bases[1] == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "not enough memory for the grid");
		goto out;
	}
	b.sites = g_array_new (FALSE, FALSE, sizeof (Site));
	b.positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	b.normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	b.colors = g_array_new (FALSE, FALSE, sizeof (gfloat));
	b.slots = g_array_new (FALSE, FALSE, sizeof (guint32));
	b.features = g_array_new (FALSE, FALSE, sizeof (guint8));
	b.quads = g_array_new (FALSE, FALSE, sizeof (guint32));

	fits = scan_grid (&b, slab);
	if (!fits)
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "the mesh gets too large: use larger cells");
	else if (b.quads->len == 0)
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "the field has no surface inside the bounds");
	else
		mesh = finish_mesh (&b, self->crease, error);

	g_array_unref (b.sites);
	g_array_unref (b.positions);
	g_array_unref (b.normals);
	g_array_unref (b.colors);
	g_array_unref (b.slots);
	g_array_unref (b.features);
	g_array_unref (b.quads);
out:
	g_free (b.samples);
	for (k = 0; k < 2; k++)
	{
		g_free (b.masks[k]);
		g_free (b.bases[k]);
	}
	return mesh;
}

LrgMeshData *
lrg_sdf_mesher_build (LrgSdfMesher  *self,
                      LrgSdf3Func    func,
                      gpointer       user_data,
                      GError       **error)
{
	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), NULL);
	g_return_val_if_fail (func != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return build (self, self->min, self->max, self->lipschitz, self->threads, func, user_data,
	              self->material_func, self->material_data, error);
}

static gfloat
shape_field (const gfloat p[3],
             gpointer     user_data)
{
	return _lrg_sdf_shape_eval ((const LrgSdfShape *) user_data, p);
}

static guint
shape_material (const gfloat *point,
                const gfloat *normal,
                gfloat       *color,
                gpointer      user_data)
{
	return _lrg_sdf_shape_eval_material ((const LrgSdfShape *) user_data, point, color);
}

LrgMeshData *
lrg_sdf_mesher_build_shape (LrgSdfMesher  *self,
                            LrgSdfShape   *shape,
                            GError       **error)
{
	g_autoptr(LrgSdfShape) frozen = NULL;
	LrgSdfMaterialFunc     material;
	gpointer               material_data;
	gfloat                 min[3];
	gfloat                 max[3];
	gfloat                 wide_min[3];
	gfloat                 wide_max[3];
	gfloat                 longest = 0.0f;
	guint                  threads;
	gint                   k;

	g_return_val_if_fail (LRG_IS_SDF_MESHER (self), NULL);
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (shape), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	frozen = _lrg_sdf_shape_freeze (shape);
	if (lrg_sdf_shape_get_bounds (shape, min, max))
	{
		gfloat pad = 0.0f;

		/* the box of a deformed graph can be many times too large, which
		 * would waste the resolution */
		_lrg_sdf_shape_tighten_bounds (frozen, min, max);
		/* the surface must not touch the bounds, or capping flattens it */
		for (k = 0; k < 3; k++)
			pad = MAX (pad, (max[k] - min[k]) * 0.01f);
		if (!(pad > 0.0f))
		{
			g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
			                     "the shape is empty");
			return NULL;
		}
		for (k = 0; k < 3; k++)
		{
			min[k] -= pad;
			max[k] += pad;
		}
	}
	else
	{
		memcpy (min, self->min, sizeof min);
		memcpy (max, self->max, sizeof max);
	}
	/* the grid reaches a little over the bounds */
	for (k = 0; k < 3; k++)
		longest = MAX (longest, max[k] - min[k]);
	longest = self->cell_size > 0.0f ? self->cell_size : longest / (gfloat) self->resolution;
	for (k = 0; k < 3; k++)
	{
		wide_min[k] = min[k] - longest;
		wide_max[k] = max[k] + longest;
	}
	threads = _lrg_sdf_shape_is_thread_safe (shape) ? self->threads : 1;
	material = self->material_func;
	material_data = self->material_data;
	if (material == NULL && _lrg_sdf_shape_has_material (shape))
	{
		material = shape_material;
		material_data = frozen;
	}
	return build (self, min, max, _lrg_sdf_shape_get_lipschitz (shape, wide_min, wide_max), threads,
	              shape_field, frozen, material, material_data, error);
}
