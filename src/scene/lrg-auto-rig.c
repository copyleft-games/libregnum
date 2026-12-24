/* lrg-auto-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Automatic rigging.
 *
 * Both halves work on a voxel model of the body: cells the surface passes
 * through, and cells inside it by a vote of rays along the three axes, so
 * holes and overlapping parts do no harm.  Fitting measures the model
 * (extremes, widths, the middle of a limb); binding measures the distance
 * from each bone through it (Dijkstra over 26 neighbours), as in "Geodesic
 * Voxel Binding for Production Character Meshes" (Dionne, de Lasa 2013).
 */

#include "config.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include "lrg-auto-rig.h"
#include "lrg-texel-map-private.h"
#include "../animation/lrg-bone-pose-private.h"
#include "../core/lrg-math3d.h"

#define DEFAULT_RESOLUTION (96)
#define DEFAULT_SMOOTHING  (4)
#define MAX_RAY_HITS       (4096)
/* below this, products of lengths leave what rays and floats tell from 0 */
#define MIN_SIZE           (1e-5f)
#define FAR_AWAY           (1e30f)
/* a weight for every bone and position is kept while they are computed */
#define MAX_WEIGHTS        (G_GUINT64_CONSTANT (0x20000000))

#define AXIS_X (1)
#define AXIS_Y (2)
#define AXIS_Z (4)

/* A box that leaves a side open. */
#define OPEN (1e30f)

struct _LrgAutoRig
{
	GObject         parent_instance;

	LrgRigTemplate  rig_template;
	GHashTable     *markers;        /* name -> gfloat[3], mesh space */
	gboolean        symmetric;
	gfloat          forward[2];     /* x, z; unit length */
	guint           resolution;
	guint           smoothing;

	/* where the tips of the last skeleton end, seen from their bone:
	 * bone name -> gfloat[3] */
	LrgSkeleton    *fitted;
	GHashTable     *tails;
};

G_DEFINE_FINAL_TYPE (LrgAutoRig, lrg_auto_rig, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_TEMPLATE,
	PROP_SYMMETRIC,
	PROP_RESOLUTION,
	PROP_SMOOTHING,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_rig_template_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_RIG_TEMPLATE_BIPED, "LRG_RIG_TEMPLATE_BIPED", "biped" },
			{ LRG_RIG_TEMPLATE_QUADRUPED, "LRG_RIG_TEMPLATE_QUADRUPED", "quadruped" },
			{ LRG_RIG_TEMPLATE_BIRD, "LRG_RIG_TEMPLATE_BIRD", "bird" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static ("LrgRigTemplate", values);

		g_once_init_leave (&type_id, id);
	}
	return type_id;
}

/* ==========================================================================
 * Templates
 *
 * Bones in the order they are written, parents first.  A name with '@'
 * stands for both sides.  Tips have an end of their own.
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	const gchar *parent;
	gboolean     tip;
} TemplateBone;

static const TemplateBone biped_bones[] = {
	{ "hips", NULL, FALSE },
	{ "spine", "hips", FALSE },
	{ "chest", "spine", FALSE },
	{ "neck", "chest", FALSE },
	{ "head", "neck", TRUE },
	{ "shoulder@", "chest", FALSE },
	{ "upper_arm@", "shoulder@", FALSE },
	{ "lower_arm@", "upper_arm@", FALSE },
	{ "hand@", "lower_arm@", TRUE },
	{ "upper_leg@", "hips", FALSE },
	{ "lower_leg@", "upper_leg@", FALSE },
	{ "foot@", "lower_leg@", FALSE },
	{ "toes@", "foot@", TRUE },
	{ NULL, NULL, FALSE }
};

static const TemplateBone quadruped_bones[] = {
	{ "hips", NULL, FALSE },
	{ "spine", "hips", FALSE },
	{ "chest", "spine", FALSE },
	{ "neck", "chest", FALSE },
	{ "head", "neck", TRUE },
	{ "tail_1", "hips", FALSE },
	{ "tail_2", "tail_1", FALSE },
	{ "tail_3", "tail_2", TRUE },
	{ "front_upper_leg@", "chest", FALSE },
	{ "front_lower_leg@", "front_upper_leg@", FALSE },
	{ "front_foot@", "front_lower_leg@", TRUE },
	{ "back_upper_leg@", "hips", FALSE },
	{ "back_lower_leg@", "back_upper_leg@", FALSE },
	{ "back_foot@", "back_lower_leg@", TRUE },
	{ NULL, NULL, FALSE }
};

static const TemplateBone bird_bones[] = {
	{ "hips", NULL, FALSE },
	{ "chest", "hips", FALSE },
	{ "neck", "chest", FALSE },
	{ "head", "neck", TRUE },
	{ "tail", "hips", TRUE },
	{ "wing_upper@", "chest", FALSE },
	{ "wing_lower@", "wing_upper@", FALSE },
	{ "wing_tip@", "wing_lower@", TRUE },
	{ "upper_leg@", "hips", FALSE },
	{ "lower_leg@", "upper_leg@", FALSE },
	{ "foot@", "lower_leg@", TRUE },
	{ NULL, NULL, FALSE }
};

static const TemplateBone *
template_bones (LrgRigTemplate rig_template)
{
	switch (rig_template)
	{
	case LRG_RIG_TEMPLATE_QUADRUPED:
		return quadruped_bones;
	case LRG_RIG_TEMPLATE_BIRD:
		return bird_bones;
	case LRG_RIG_TEMPLATE_BIPED:
	default:
		return biped_bones;
	}
}

/* "hand@" and side 1 -> "hand.L"; side -1 is the right. */
static gchar *
side_name (const gchar *name,
           gint         side)
{
	gsize length = strlen (name);

	if (length == 0 || name[length - 1] != '@')
		return g_strdup (name);
	return g_strdup_printf ("%.*s%s", (int) (length - 1), name, side > 0 ? ".L" : ".R");
}

/* "hand.L" -> "hand_end.L" */
static gchar *
end_name (const gchar *name)
{
	gsize length = strlen (name);

	if (length > 2 && name[length - 2] == '.')
		return g_strdup_printf ("%.*s_end%s", (int) (length - 2), name, name + length - 2);
	return g_strdup_printf ("%s_end", name);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_auto_rig_finalize (GObject *object)
{
	LrgAutoRig *self = LRG_AUTO_RIG (object);

	g_hash_table_unref (self->markers);
	g_hash_table_unref (self->tails);
	g_clear_object (&self->fitted);

	G_OBJECT_CLASS (lrg_auto_rig_parent_class)->finalize (object);
}

static void
lrg_auto_rig_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgAutoRig *self = LRG_AUTO_RIG (object);

	switch (prop_id)
	{
	case PROP_TEMPLATE:
		g_value_set_enum (value, self->rig_template);
		break;
	case PROP_SYMMETRIC:
		g_value_set_boolean (value, self->symmetric);
		break;
	case PROP_RESOLUTION:
		g_value_set_uint (value, self->resolution);
		break;
	case PROP_SMOOTHING:
		g_value_set_uint (value, self->smoothing);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_auto_rig_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgAutoRig *self = LRG_AUTO_RIG (object);

	switch (prop_id)
	{
	case PROP_TEMPLATE:
		self->rig_template = g_value_get_enum (value);
		break;
	case PROP_SYMMETRIC:
		lrg_auto_rig_set_symmetric (self, g_value_get_boolean (value));
		break;
	case PROP_RESOLUTION:
		lrg_auto_rig_set_resolution (self, g_value_get_uint (value));
		break;
	case PROP_SMOOTHING:
		lrg_auto_rig_set_smoothing (self, g_value_get_uint (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_auto_rig_class_init (LrgAutoRigClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_auto_rig_finalize;
	object_class->get_property = lrg_auto_rig_get_property;
	object_class->set_property = lrg_auto_rig_set_property;

	/**
	 * LrgAutoRig:template:
	 *
	 * The skeleton to fit.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TEMPLATE] =
		g_param_spec_enum ("template", "Template", "The skeleton to fit", LRG_TYPE_RIG_TEMPLATE,
		                   LRG_RIG_TEMPLATE_BIPED,
		                   G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAutoRig:symmetric:
	 *
	 * Whether a marker on one side also counts for the other.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SYMMETRIC] =
		g_param_spec_boolean ("symmetric", "Symmetric", "Whether the sides share markers", TRUE, flags);

	/**
	 * LrgAutoRig:resolution:
	 *
	 * Cells along the mesh's largest side.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RESOLUTION] =
		g_param_spec_uint ("resolution", "Resolution", "Cells along the largest side",
		                   16, 256, DEFAULT_RESOLUTION, flags);

	/**
	 * LrgAutoRig:smoothing:
	 *
	 * How often weights are averaged with their neighbours'.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOOTHING] =
		g_param_spec_uint ("smoothing", "Smoothing", "Smoothing passes over the weights",
		                   0, 100, DEFAULT_SMOOTHING, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_auto_rig_init (LrgAutoRig *self)
{
	self->markers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	self->tails = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	self->symmetric = TRUE;
	self->forward[1] = 1.0f;
	self->resolution = DEFAULT_RESOLUTION;
	self->smoothing = DEFAULT_SMOOTHING;
}

LrgAutoRig *
lrg_auto_rig_new (LrgRigTemplate rig_template)
{
	g_return_val_if_fail ((guint) rig_template <= LRG_RIG_TEMPLATE_BIRD, NULL);

	return g_object_new (LRG_TYPE_AUTO_RIG, "template", rig_template, NULL);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

LrgRigTemplate
lrg_auto_rig_get_template (LrgAutoRig *self)
{
	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), LRG_RIG_TEMPLATE_BIPED);

	return self->rig_template;
}

gchar **
lrg_auto_rig_list_markers (LrgAutoRig *self)
{
	const TemplateBone *bone;
	GPtrArray          *names;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), NULL);

	names = g_ptr_array_new ();
	for (bone = template_bones (self->rig_template); bone->name != NULL; bone++)
	{
		gboolean sided = g_str_has_suffix (bone->name, "@");
		gint     side;

		for (side = 1; side >= (sided ? -1 : 1); side -= 2)
		{
			gchar *name = side_name (bone->name, side);

			g_ptr_array_add (names, name);
			if (bone->tip)
				g_ptr_array_add (names, end_name (name));
		}
	}
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

gboolean
lrg_auto_rig_set_marker (LrgAutoRig  *self,
                         const gchar *name,
                         gfloat       x,
                         gfloat       y,
                         gfloat       z)
{
	g_auto(GStrv) names = NULL;
	gfloat       *position;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (isfinite (x) && isfinite (y) && isfinite (z), FALSE);

	names = lrg_auto_rig_list_markers (self);
	if (!g_strv_contains ((const gchar *const *) names, name))
		return FALSE;
	position = g_new (gfloat, 3);
	position[0] = x;
	position[1] = y;
	position[2] = z;
	g_hash_table_insert (self->markers, g_strdup (name), position);
	return TRUE;
}

gboolean
lrg_auto_rig_get_marker (LrgAutoRig  *self,
                         const gchar *name,
                         gfloat      *out_position)
{
	const gfloat *position;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), FALSE);
	g_return_val_if_fail (name != NULL && out_position != NULL, FALSE);

	position = g_hash_table_lookup (self->markers, name);
	if (position == NULL)
		memset (out_position, 0, 3 * sizeof (gfloat));
	else
		memcpy (out_position, position, 3 * sizeof (gfloat));
	return position != NULL;
}

void
lrg_auto_rig_clear_markers (LrgAutoRig *self)
{
	g_return_if_fail (LRG_IS_AUTO_RIG (self));

	g_hash_table_remove_all (self->markers);
}

void
lrg_auto_rig_set_symmetric (LrgAutoRig *self,
                            gboolean    symmetric)
{
	g_return_if_fail (LRG_IS_AUTO_RIG (self));

	symmetric = !!symmetric;
	if (self->symmetric == symmetric)
		return;
	self->symmetric = symmetric;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SYMMETRIC]);
}

gboolean
lrg_auto_rig_get_symmetric (LrgAutoRig *self)
{
	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), FALSE);

	return self->symmetric;
}

void
lrg_auto_rig_set_forward (LrgAutoRig *self,
                          gfloat      x,
                          gfloat      z)
{
	gfloat length = sqrtf (x * x + z * z);

	g_return_if_fail (LRG_IS_AUTO_RIG (self));
	g_return_if_fail (length > 0.0f && isfinite (length));

	self->forward[0] = x / length;
	self->forward[1] = z / length;
}

void
lrg_auto_rig_set_resolution (LrgAutoRig *self,
                             guint       resolution)
{
	g_return_if_fail (LRG_IS_AUTO_RIG (self));

	resolution = CLAMP (resolution, 16, 256);
	if (self->resolution == resolution)
		return;
	self->resolution = resolution;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RESOLUTION]);
}

guint
lrg_auto_rig_get_resolution (LrgAutoRig *self)
{
	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), 0);

	return self->resolution;
}

void
lrg_auto_rig_set_smoothing (LrgAutoRig *self,
                            guint       passes)
{
	g_return_if_fail (LRG_IS_AUTO_RIG (self));

	passes = MIN (passes, 100);
	if (self->smoothing == passes)
		return;
	self->smoothing = passes;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SMOOTHING]);
}

guint
lrg_auto_rig_get_smoothing (LrgAutoRig *self)
{
	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), 0);

	return self->smoothing;
}

/* ==========================================================================
 * Voxels
 * ========================================================================== */

typedef struct
{
	gint    n[3];
	gfloat  min[3];
	gfloat  cell;
	guint8 *solid;       /* 0 outside, 1 inside or surface */
	gsize   n_cells;
} Voxels;

static void
voxels_free (Voxels *vox)
{
	if (vox == NULL)
		return;
	g_free (vox->solid);
	g_free (vox);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Voxels, voxels_free)

static gsize
voxel_at (const Voxels *vox,
          gint          x,
          gint          y,
          gint          z)
{
	return ((gsize) z * vox->n[1] + y) * vox->n[0] + x;
}

static gint
voxel_coord (const Voxels *vox,
             gfloat        value,
             guint         axis)
{
	gfloat at = floorf ((value - vox->min[axis]) / vox->cell);

	return (gint) CLAMP (at, -1.0f, (gfloat) vox->n[axis]);
}

static gfloat
voxel_center (const Voxels *vox,
              gint          i,
              guint         axis)
{
	return vox->min[axis] + (i + 0.5f) * vox->cell;
}

static gboolean
is_solid (const Voxels *vox,
          const gfloat *p)
{
	gint c[3];
	guint i;

	for (i = 0; i < 3; i++)
	{
		c[i] = voxel_coord (vox, p[i], i);
		if (c[i] < 0 || c[i] >= vox->n[i])
			return FALSE;
	}
	return vox->solid[voxel_at (vox, c[0], c[1], c[2])] != 0;
}

/*
 * vote_axis:
 * Rays along @axis through every column.  Entering a part counts up,
 * leaving it counts down, so a head inside a helmet stays inside.
 */
static void
vote_axis (const Voxels *vox,
           LrgBakeBvh   *bvh,
           guint         axis,
           guint8       *votes)
{
	guint u = (axis + 1) % 3;
	guint v = (axis + 2) % 3;
	gint  i;
	gint  j;

	for (j = 0; j < vox->n[v]; j++)
	{
		for (i = 0; i < vox->n[u]; i++)
		{
			gfloat origin[3];
			gfloat direction[3] = { 0.0f, 0.0f, 0.0f };
			gfloat from = 0.0f;
			gfloat entered = 0.0f;
			gint   depth = 0;
			guint  k;

			/* off the centre, so as not to run along the edges of a grid */
			origin[axis] = vox->min[axis];
			origin[u] = voxel_center (vox, i, u) + 0.137f * vox->cell;
			origin[v] = voxel_center (vox, j, v) + 0.071f * vox->cell;
			direction[axis] = 1.0f;
			for (k = 0; k < MAX_RAY_HITS; k++)
			{
				LrgBakeHit hit;

				if (!lrg_bake_bvh_intersect (bvh, origin, direction, from, G_MAXFLOAT, &hit))
					break;
				from = hit.t;
				if (!hit.backface)
				{
					if (depth++ == 0)
						entered = hit.t;
				}
				else if (depth > 0 && --depth == 0)
				{
					gint c[3];
					gint a = (gint) ceilf (entered / vox->cell - 0.5f);
					gint b = (gint) floorf (hit.t / vox->cell - 0.5f);

					c[u] = i;
					c[v] = j;
					for (c[axis] = MAX (a, 0); c[axis] <= MIN (b, vox->n[axis] - 1); c[axis]++)
						votes[voxel_at (vox, c[0], c[1], c[2])]++;
				}
			}
		}
	}
}

/* The body of a sound mesh with triangles. */
static Voxels *
voxels_new (const LrgMeshData  *mesh,
            guint               resolution,
            GError            **error)
{
	g_autoptr(LrgMeshData) copy = NULL;
	g_autoptr(LrgBakeBvh)  bvh = NULL;
	g_autofree guint8     *votes = NULL;
	Voxels                *vox;
	const gfloat          *positions;
	const guint32         *indices;
	guint                  n_triangles;
	gfloat                 lo[3];
	gfloat                 hi[3];
	gfloat                 largest;
	gfloat                 furthest = 0.0f;
	gsize                  i;
	guint                  t;
	guint                  axis;

	copy = lrg_mesh_data_copy (mesh);
	lrg_mesh_data_orient_outward (copy);
	bvh = lrg_mesh_data_to_bvh (copy, error);
	if (bvh == NULL)
		return NULL;
	lrg_mesh_data_get_bounds (copy, lo, hi);
	largest = MAX (hi[0] - lo[0], MAX (hi[1] - lo[1], hi[2] - lo[2]));
	if (!(largest > 0.0f))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no size");
		return NULL;
	}
	/* steps of a cell must be steps for a float, or walks never end */
	for (axis = 0; axis < 3; axis++)
		furthest = MAX (furthest, MAX (fabsf (lo[axis]), fabsf (hi[axis])));
	if (!isfinite (largest) || largest < MIN_SIZE ||
	    largest / resolution < 4.0f * FLT_EPSILON * furthest)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "The mesh is too large, too small, or too far from the origin for its size");
		return NULL;
	}

	vox = g_new0 (Voxels, 1);
	vox->cell = largest / resolution;
	for (axis = 0; axis < 3; axis++)
	{
		vox->n[axis] = (gint) ceilf ((hi[axis] - lo[axis]) / vox->cell) + 3;
		vox->min[axis] = 0.5f * (lo[axis] + hi[axis]) - 0.5f * vox->n[axis] * vox->cell;
	}
	vox->n_cells = (gsize) vox->n[0] * vox->n[1] * vox->n[2];
	vox->solid = g_new0 (guint8, vox->n_cells);
	votes = g_new0 (guint8, vox->n_cells);
	for (axis = 0; axis < 3; axis++)
		vote_axis (vox, bvh, axis, votes);
	for (i = 0; i < vox->n_cells; i++)
		vox->solid[i] = votes[i] >= 2;

	/* the surface itself, by points closer together than half a cell */
	positions = lrg_mesh_data_get_positions (copy, NULL);
	indices = lrg_mesh_data_get_indices (copy, NULL);
	n_triangles = lrg_mesh_data_get_n_triangles (copy);
	for (t = 0; t < n_triangles; t++)
	{
		const gfloat *a = positions + (gsize) indices[(gsize) t * 3] * 3;
		const gfloat *b = positions + (gsize) indices[(gsize) t * 3 + 1] * 3;
		const gfloat *c = positions + (gsize) indices[(gsize) t * 3 + 2] * 3;
		gfloat        longest = 0.0f;
		gint          steps;
		gint          j;
		gint          k;

		for (axis = 0; axis < 3; axis++)
		{
			longest = MAX (longest, fabsf (b[axis] - a[axis]));
			longest = MAX (longest, fabsf (c[axis] - a[axis]));
			longest = MAX (longest, fabsf (c[axis] - b[axis]));
		}
		steps = (gint) ceilf (longest / (0.5f * vox->cell));
		steps = MAX (steps, 1);
		for (j = 0; j <= steps; j++)
			for (k = 0; k <= steps - j; k++)
			{
				gfloat u = (gfloat) j / steps;
				gfloat v = (gfloat) k / steps;
				gint   at[3];

				for (axis = 0; axis < 3; axis++)
				{
					at[axis] = voxel_coord (vox, a[axis] + (b[axis] - a[axis]) * u + (c[axis] - a[axis]) * v,
					                        axis);
					at[axis] = CLAMP (at[axis], 0, vox->n[axis] - 1);
				}
				vox->solid[voxel_at (vox, at[0], at[1], at[2])] = 1;
			}
	}
	return vox;
}

/*
 * keep_largest_part:
 * Clears every solid cell that does not hang together with the largest
 * part, so that a floating hat is not taken for the head.
 */
static void
keep_largest_part (Voxels *vox)
{
	g_autofree guint32 *part = g_new0 (guint32, vox->n_cells);
	g_autofree guint32 *stack = g_new (guint32, vox->n_cells);
	guint32             n_parts = 0;
	guint32             largest = 0;
	gsize               largest_size = 0;
	gsize               i;

	for (i = 0; i < vox->n_cells; i++)
	{
		gsize n = 0;
		gsize size = 0;

		if (!vox->solid[i] || part[i] != 0)
			continue;
		part[i] = ++n_parts;
		stack[n++] = (guint32) i;
		while (n > 0)
		{
			guint32 cell = stack[--n];
			gint    x = (gint) (cell % (guint32) vox->n[0]);
			gint    y = (gint) (cell / (guint32) vox->n[0] % (guint32) vox->n[1]);
			gint    z = (gint) (cell / (guint32) vox->n[0] / (guint32) vox->n[1]);
			gint    k;

			size++;
			for (k = 0; k < 27; k++)
			{
				gint  nx = x + k % 3 - 1;
				gint  ny = y + k / 3 % 3 - 1;
				gint  nz = z + k / 9 - 1;
				gsize next;

				if (nx < 0 || ny < 0 || nz < 0 || nx >= vox->n[0] || ny >= vox->n[1] || nz >= vox->n[2])
					continue;
				next = voxel_at (vox, nx, ny, nz);
				if (!vox->solid[next] || part[next] != 0)
					continue;
				part[next] = n_parts;
				stack[n++] = (guint32) next;
			}
		}
		if (size > largest_size)
		{
			largest_size = size;
			largest = n_parts;
		}
	}
	for (i = 0; i < vox->n_cells; i++)
		vox->solid[i] = vox->solid[i] && part[i] == largest;
}

/* ==========================================================================
 * Measuring the body
 *
 * In "rig space": turned about Y so that the figure looks along +Z; +X is
 * then its left.
 * ========================================================================== */

typedef struct
{
	gfloat position[3];
	gfloat tail[3];
	gint   parent;
	gchar *name;
	gboolean tip;
} Joint;

typedef struct
{
	LrgAutoRig *self;
	Voxels     *vox;
	gfloat      lo[3];
	gfloat      hi[3];
	gfloat      size[3];
	gfloat      cx;            /* the plane between left and right */
	GHashTable *places;        /* name -> gfloat[3] */
} Fit;

static void
to_rig (LrgAutoRig   *self,
        const gfloat *in,
        gfloat       *out)
{
	gfloat x = in[0];
	gfloat z = in[2];

	out[0] = x * self->forward[1] - z * self->forward[0];
	out[1] = in[1];
	out[2] = x * self->forward[0] + z * self->forward[1];
}

static void
from_rig (LrgAutoRig   *self,
          const gfloat *in,
          gfloat       *out)
{
	gfloat x = in[0];
	gfloat z = in[2];

	out[0] = x * self->forward[1] + z * self->forward[0];
	out[1] = in[1];
	out[2] = -x * self->forward[0] + z * self->forward[1];
}

static void
set3 (gfloat *out,
      gfloat  x,
      gfloat  y,
      gfloat  z)
{
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static void
lerp3 (const gfloat *a,
       const gfloat *b,
       gfloat        t,
       gfloat       *out)
{
	guint i;

	for (i = 0; i < 3; i++)
		out[i] = a[i] + (b[i] - a[i]) * t;
}

static gfloat
distance3 (const gfloat *a,
           const gfloat *b)
{
	gfloat x = a[0] - b[0];
	gfloat y = a[1] - b[1];
	gfloat z = a[2] - b[2];

	return sqrtf (x * x + y * y + z * z);
}

/* Mean and extent of the solid cells in a box; how many there are. */
static guint
gather (const Fit    *fit,
        const gfloat *box_lo,
        const gfloat *box_hi,
        gfloat       *mean,
        gfloat       *lo,
        gfloat       *hi)
{
	const Voxels *vox = fit->vox;
	gdouble       sum[3] = { 0.0, 0.0, 0.0 };
	guint         n = 0;
	gint          x;
	gint          y;
	gint          z;
	guint         i;

	for (i = 0; i < 3; i++)
	{
		lo[i] = G_MAXFLOAT;
		hi[i] = -G_MAXFLOAT;
		mean[i] = 0.0f;
	}
	for (z = 0; z < vox->n[2]; z++)
	{
		gfloat p[3];

		p[2] = voxel_center (vox, z, 2);
		if (p[2] < box_lo[2] || p[2] > box_hi[2])
			continue;
		for (y = 0; y < vox->n[1]; y++)
		{
			p[1] = voxel_center (vox, y, 1);
			if (p[1] < box_lo[1] || p[1] > box_hi[1])
				continue;
			for (x = 0; x < vox->n[0]; x++)
			{
				p[0] = voxel_center (vox, x, 0);
				if (p[0] < box_lo[0] || p[0] > box_hi[0] || !vox->solid[voxel_at (vox, x, y, z)])
					continue;
				for (i = 0; i < 3; i++)
				{
					sum[i] += p[i];
					lo[i] = MIN (lo[i], p[i] - 0.5f * vox->cell);
					hi[i] = MAX (hi[i], p[i] + 0.5f * vox->cell);
				}
				n++;
			}
		}
	}
	for (i = 0; i < 3 && n > 0; i++)
	{
		mean[i] = (gfloat) (sum[i] / n);
		lo[i] = MAX (lo[i], fit->lo[i]);
		hi[i] = MIN (hi[i], fit->hi[i]);
	}
	return n;
}

/* The middle of the outermost solid cells of a box along one axis. */
static gboolean
find_extreme (const Fit    *fit,
              const gfloat *box_lo,
              const gfloat *box_hi,
              guint         axis,
              gint          sign,
              gfloat       *out)
{
	gfloat lo[3];
	gfloat hi[3];
	gfloat end_lo[3];
	gfloat end_hi[3];
	gfloat mean[3];
	gfloat edge;

	if (gather (fit, box_lo, box_hi, mean, lo, hi) == 0)
		return FALSE;
	memcpy (end_lo, box_lo, sizeof end_lo);
	memcpy (end_hi, box_hi, sizeof end_hi);
	edge = sign > 0 ? hi[axis] : lo[axis];
	if (sign > 0)
		end_lo[axis] = MAX (end_lo[axis], edge - 2.5f * fit->vox->cell);
	else
		end_hi[axis] = MIN (end_hi[axis], edge + 2.5f * fit->vox->cell);
	if (gather (fit, end_lo, end_hi, out, lo, hi) == 0)
		return FALSE;
	out[axis] = edge;
	return TRUE;
}

/* The solid stretch through @p along @axis. */
static gboolean
find_run (const Fit    *fit,
          const gfloat *p,
          guint         axis,
          gfloat       *lo,
          gfloat       *hi)
{
	const Voxels *vox = fit->vox;
	gfloat        q[3];

	if (!is_solid (vox, p))
		return FALSE;
	memcpy (q, p, sizeof q);
	while (is_solid (vox, q))
		q[axis] -= vox->cell;
	*lo = q[axis] + 0.5f * vox->cell;
	q[axis] = p[axis];
	while (is_solid (vox, q))
		q[axis] += vox->cell;
	*hi = q[axis] - 0.5f * vox->cell;
	return TRUE;
}

/* Moves @p into the body when it is outside. */
static void
snap_inside (const Fit *fit,
             gfloat    *p)
{
	const Voxels *vox = fit->vox;
	gfloat        best = G_MAXFLOAT;
	gfloat        out[3];
	gint          x;
	gint          y;
	gint          z;

	if (is_solid (vox, p))
		return;
	memcpy (out, p, sizeof out);
	for (z = 0; z < vox->n[2]; z++)
		for (y = 0; y < vox->n[1]; y++)
			for (x = 0; x < vox->n[0]; x++)
			{
				gfloat c[3];
				gfloat d;

				if (!vox->solid[voxel_at (vox, x, y, z)])
					continue;
				set3 (c, voxel_center (vox, x, 0), voxel_center (vox, y, 1), voxel_center (vox, z, 2));
				d = distance3 (c, p);
				if (d < best)
				{
					best = d;
					memcpy (out, c, sizeof out);
				}
			}
	memcpy (p, out, sizeof out);
}

/* Moves @p to the middle of the body along @axes, at most @limit. */
static void
center (const Fit *fit,
        gfloat    *p,
        guint      axes,
        gfloat     limit)
{
	gfloat start[3];
	guint  pass;
	guint  axis;

	snap_inside (fit, p);
	memcpy (start, p, sizeof start);
	for (pass = 0; pass < 3; pass++)
		for (axis = 0; axis < 3; axis++)
		{
			gfloat lo;
			gfloat hi;

			if ((axes & (1u << axis)) == 0 || !find_run (fit, p, axis, &lo, &hi))
				continue;
			p[axis] = CLAMP (0.5f * (lo + hi), start[axis] - limit, start[axis] + limit);
		}
	snap_inside (fit, p);
}

/* A marker in rig space, or its mirror image on the other side. */
static gboolean
find_marker (const Fit   *fit,
             const gchar *name,
             gfloat      *out)
{
	const gfloat     *position = g_hash_table_lookup (fit->self->markers, name);
	g_autofree gchar *other = NULL;
	gsize             length = strlen (name);

	if (position != NULL)
	{
		to_rig (fit->self, position, out);
		return TRUE;
	}
	if (!fit->self->symmetric || length < 3 || name[length - 2] != '.')
		return FALSE;
	other = g_strdup (name);
	other[length - 1] = name[length - 1] == 'L' ? 'R' : 'L';
	position = g_hash_table_lookup (fit->self->markers, other);
	if (position == NULL)
		return FALSE;
	to_rig (fit->self, position, out);
	out[0] = 2.0f * fit->cx - out[0];
	return TRUE;
}

/*
 * place:
 * Settles a joint: its marker, or the guess @p moved to the middle of the
 * body.  @p becomes the result, for the joints that depend on it.
 */
static void
place (Fit         *fit,
       const gchar *name,
       gint         side,
       gfloat      *p,
       guint        axes,
       gfloat       limit)
{
	gchar *key = side_name (name, side);

	if (!find_marker (fit, key, p) && limit >= 0.0f)
		center (fit, p, axes, limit);
	g_hash_table_insert (fit->places, key, g_memdup2 (p, 3 * sizeof (gfloat)));
}

/* Settles the far end of a tip; @p is a measured point, left as it is. */
static void
place_end (Fit         *fit,
           const gchar *name,
           gint         side,
           gfloat      *p)
{
	g_autofree gchar *bone = side_name (name, side);
	gchar            *key = end_name (bone);

	find_marker (fit, key, p);
	g_hash_table_insert (fit->places, key, g_memdup2 (p, 3 * sizeof (gfloat)));
}

/* Whether @name has a marker, and where. */
static gboolean
side_marker (const Fit   *fit,
             const gchar *name,
             gint         side,
             gfloat      *out)
{
	g_autofree gchar *key = side_name (name, side);

	return find_marker (fit, key, out);
}

/* The axes across a limb: all but the one it mostly runs along. */
static guint
across (const gfloat *a,
        const gfloat *b)
{
	gfloat x = fabsf (b[0] - a[0]);
	gfloat y = fabsf (b[1] - a[1]);
	gfloat z = fabsf (b[2] - a[2]);

	if (y >= x && y >= z)
		return AXIS_X | AXIS_Z;
	if (x >= z)
		return AXIS_Y | AXIS_Z;
	return AXIS_X | AXIS_Y;
}

/* ==========================================================================
 * Biped
 * ========================================================================== */

/*
 * find_neck:
 * Goes down from the top: the body gets wider (the head), then narrower,
 * then much wider (the shoulders).  The narrowest place between is the
 * neck.  A figure without one gets the usual proportion.
 */
static gfloat
find_neck (const Fit *fit)
{
	gfloat height = fit->size[1];
	gfloat widest = 0.0f;
	gfloat narrowest = G_MAXFLOAT;
	gfloat neck = fit->lo[1] + 0.86f * height;
	gfloat y;

	for (y = fit->hi[1] - 1.5f * fit->vox->cell; y > fit->lo[1] + 0.45f * height; y -= fit->vox->cell)
	{
		gfloat box_lo[3];
		gfloat box_hi[3];
		gfloat mean[3];
		gfloat lo[3];
		gfloat hi[3];
		gfloat width;

		set3 (box_lo, -OPEN, y - 0.5f * fit->vox->cell, -OPEN);
		set3 (box_hi, OPEN, y + 0.5f * fit->vox->cell, OPEN);
		if (gather (fit, box_lo, box_hi, mean, lo, hi) == 0)
			continue;
		width = hi[0] - lo[0];
		if (narrowest < G_MAXFLOAT && width > 1.5f * narrowest)
			return neck;
		if (width < 0.8f * widest && width < narrowest)
		{
			narrowest = width;
			neck = y;
		}
		widest = MAX (widest, width);
	}
	return fit->lo[1] + 0.86f * height;
}

/* Where the body starts above the gap between the legs. */
static gfloat
find_crotch (const Fit *fit,
             gfloat     z)
{
	gfloat p[3];

	set3 (p, fit->cx, fit->lo[1] + 0.5f * fit->vox->cell, z);
	while (p[1] < fit->hi[1] && !is_solid (fit->vox, p))
		p[1] += fit->vox->cell;
	if (p[1] < fit->lo[1] + 0.15f * fit->size[1] || p[1] > fit->lo[1] + 0.6f * fit->size[1])
		return fit->lo[1] + 0.47f * fit->size[1];
	return p[1];
}

static void
fit_biped (Fit *fit)
{
	gfloat h = fit->size[1];
	gfloat bottom = fit->lo[1];
	gfloat box_lo[3];
	gfloat box_hi[3];
	gfloat mean[3];
	gfloat lo[3];
	gfloat hi[3];
	gfloat hips[3];
	gfloat neck[3];
	gfloat p[3];
	gfloat neck_y;
	gfloat crotch;
	gfloat middle_z;
	gfloat torso;
	gint   side;

	/* the trunk, without what sticks out */
	set3 (box_lo, fit->cx - 0.1f * h, bottom + 0.5f * h, -OPEN);
	set3 (box_hi, fit->cx + 0.1f * h, bottom + 0.75f * h, OPEN);
	middle_z = gather (fit, box_lo, box_hi, mean, lo, hi) > 0 ? mean[2]
	           : 0.5f * (fit->lo[2] + fit->hi[2]);
	neck_y = find_neck (fit);
	crotch = find_crotch (fit, middle_z);

	set3 (hips, fit->cx, crotch + 0.06f * h, middle_z);
	place (fit, "hips", 0, hips, AXIS_Z, 0.1f * h);
	set3 (neck, fit->cx, neck_y - 0.02f * h, middle_z);
	place (fit, "neck", 0, neck, AXIS_X | AXIS_Z, 0.1f * h);
	lerp3 (hips, neck, 0.3f, p);
	place (fit, "spine", 0, p, AXIS_Z, 0.1f * h);
	lerp3 (hips, neck, 0.62f, p);
	place (fit, "chest", 0, p, AXIS_Z, 0.1f * h);
	set3 (p, neck[0], neck_y + 0.02f * h, neck[2]);
	place (fit, "head", 0, p, AXIS_X | AXIS_Z, 0.1f * h);
	set3 (box_lo, -OPEN, fit->hi[1] - 0.05f * h, -OPEN);
	set3 (box_hi, OPEN, OPEN, OPEN);
	if (gather (fit, box_lo, box_hi, mean, lo, hi) > 0)
		set3 (p, mean[0], fit->hi[1], mean[2]);
	else
		set3 (p, fit->cx, fit->hi[1], middle_z);
	place_end (fit, "head", 0, p);

	/* half the trunk's width where arms rarely touch it */
	set3 (p, fit->cx, hips[1] + 0.3f * (neck[1] - hips[1]), middle_z);
	snap_inside (fit, p);
	torso = find_run (fit, p, 0, &lo[0], &hi[0]) ? 0.5f * (hi[0] - lo[0]) : 0.1f * h;

	for (side = 1; side >= -1; side -= 2)
	{
		gfloat shoulder[3];
		gfloat hand[3];
		gfloat tip[3];
		gfloat hip[3];
		gfloat ankle[3];
		gfloat reach;
		gfloat out;

		/* the arm: from the shoulder to the outermost point above the legs */
		if (side > 0)
		{
			set3 (box_lo, fit->cx, crotch - 0.05f * h, -OPEN);
			set3 (box_hi, OPEN, neck_y + 0.1f * h, OPEN);
		}
		else
		{
			set3 (box_lo, -OPEN, crotch - 0.05f * h, -OPEN);
			set3 (box_hi, fit->cx, neck_y + 0.1f * h, OPEN);
		}
		if (!find_extreme (fit, box_lo, box_hi, 0, side, tip))
			set3 (tip, fit->cx + side * 2.0f * torso, bottom + 0.45f * h, middle_z);
		/* a hanging arm: its outermost point is anywhere along it, its end
		 * is the lowest; a robe or a wide hip goes on down and is left out */
		if (neck_y - tip[1] > 1.5f * (fabsf (tip[0] - fit->cx) - torso))
		{
			gfloat least = bottom + 0.3f * h;
			gfloat inner = MAX (fabsf (tip[0] - fit->cx) - 0.05f * h, 1.1f * torso);

			set3 (box_lo, side > 0 ? fit->cx + inner : -OPEN, least, -OPEN);
			set3 (box_hi, side > 0 ? OPEN : fit->cx - inner, neck_y, OPEN);
			if (find_extreme (fit, box_lo, box_hi, 1, -1, p) && p[1] > least + 2.0f * fit->vox->cell)
				memcpy (tip, p, sizeof tip);
		}
		if (!side_marker (fit, "hand@", side, hand))
			memcpy (hand, tip, sizeof hand);
		reach = fabsf (hand[0] - fit->cx);
		out = CLAMP (0.95f * torso, 0.07f * h, MAX (0.55f * reach, 0.07f * h));
		set3 (shoulder, fit->cx + side * out, neck_y - 0.055f * h, middle_z);
		set3 (p, fit->cx + side * (out + 0.35f * (reach - out)), shoulder[1], middle_z);
		snap_inside (fit, p);
		/* arms held out level: the shoulder is as high as the arm */
		if (find_run (fit, p, 1, &lo[1], &hi[1]) && fabsf (tip[1] - 0.5f * (lo[1] + hi[1])) < 0.06f * h &&
		    fabsf (tip[1] - shoulder[1]) < 0.12f * h)
			shoulder[1] = 0.5f * (lo[1] + hi[1]);
		place (fit, "upper_arm@", side, shoulder, AXIS_Z, 0.05f * h);
		set3 (p, neck[0] + 0.3f * (shoulder[0] - neck[0]), shoulder[1] + 0.3f * (neck[1] - shoulder[1]),
		      0.5f * (neck[2] + shoulder[2]));
		place (fit, "shoulder@", side, p, AXIS_Z, 0.0f);
		lerp3 (shoulder, tip, 0.76f, hand);
		place (fit, "hand@", side, hand, across (shoulder, tip), 0.05f * h);
		if (distance3 (hand, tip) < 0.02f * h ||
		    distance3 (hand, tip) > 0.6f * distance3 (hand, shoulder))
			/* the marker is far from the measured tip: go on straight */
			lerp3 (shoulder, hand, 1.3f, tip);
		place_end (fit, "hand@", side, tip);
		lerp3 (shoulder, hand, 0.54f, p);
		place (fit, "lower_arm@", side, p, across (shoulder, hand), 0.05f * h);

		/* the leg: from the hip to the foot on the ground */
		set3 (box_lo, side > 0 ? fit->cx : -OPEN, -OPEN, -OPEN);
		set3 (box_hi, side > 0 ? OPEN : fit->cx, bottom + 0.05f * h, OPEN);
		if (gather (fit, box_lo, box_hi, mean, lo, hi) == 0)
		{
			set3 (mean, fit->cx + side * 0.09f * h, bottom, middle_z);
			set3 (lo, mean[0], bottom, middle_z - 0.05f * h);
			set3 (hi, mean[0], bottom, middle_z + 0.1f * h);
		}
		set3 (ankle, mean[0], bottom + 0.06f * h, lo[2] + 0.3f * (hi[2] - lo[2]));
		place (fit, "foot@", side, ankle, AXIS_X | AXIS_Z, 0.04f * h);
		set3 (p, mean[0], bottom + 0.02f * h, ankle[2] + 0.6f * (hi[2] - ankle[2]));
		place (fit, "toes@", side, p, AXIS_X, 0.02f * h);
		set3 (p, p[0], bottom + 0.015f * h, MAX (hi[2], p[2] + 0.02f * h));
		place_end (fit, "toes@", side, p);

		set3 (hip, fit->cx + (ankle[0] - fit->cx) * 0.9f, crotch - 0.06f * h, middle_z);
		center (fit, hip, AXIS_X | AXIS_Z, 0.06f * h);
		if (side * (hip[0] - fit->cx) < 0.03f * h)
			hip[0] = fit->cx + side * MAX (0.45f * torso, 0.03f * h);
		hip[1] = crotch + 0.03f * h;
		place (fit, "upper_leg@", side, hip, AXIS_Z, 0.05f * h);
		lerp3 (hip, ankle, 0.5f, p);
		place (fit, "lower_leg@", side, p, AXIS_X | AXIS_Z, 0.06f * h);
	}
}

/* ==========================================================================
 * Quadruped
 * ========================================================================== */

static void
fit_quadruped (Fit *fit)
{
	gfloat h = fit->size[1];
	gfloat length = fit->size[2];
	gfloat unit = MAX (h, length);
	gfloat bottom = fit->lo[1];
	gfloat box_lo[3];
	gfloat box_hi[3];
	gfloat mean[3];
	gfloat lo[3];
	gfloat hi[3];
	gfloat feet[2][2][3];      /* front/back, left/right: ankle */
	gfloat toes[2][2];         /* z of the front of each foot */
	gfloat feet_z[2];
	gfloat trunk[2][2];        /* front/back: bottom and top of the trunk */
	gfloat split;
	gfloat hips[3];
	gfloat chest[3];
	gfloat nose[3];
	gfloat head[3];
	gfloat tail[3];
	gfloat first[3];
	gfloat p[3];
	guint  f;
	gint   side;

	/* the feet: what touches the ground, in four quarters */
	set3 (box_lo, -OPEN, -OPEN, -OPEN);
	set3 (box_hi, OPEN, bottom + 0.05f * h, OPEN);
	split = 0.5f * (fit->lo[2] + fit->hi[2]);
	if (gather (fit, box_lo, box_hi, mean, lo, hi) > 0 && hi[2] - lo[2] > 0.25f * length)
		split = 0.5f * (lo[2] + hi[2]);
	for (f = 0; f < 2; f++)
	{
		feet_z[f] = 0.0f;
		for (side = 1; side >= -1; side -= 2)
		{
			guint s = side > 0 ? 0 : 1;

			set3 (box_lo, side > 0 ? fit->cx : -OPEN, -OPEN, f == 0 ? split : -OPEN);
			set3 (box_hi, side > 0 ? OPEN : fit->cx, bottom + 0.05f * h, f == 0 ? OPEN : split);
			if (gather (fit, box_lo, box_hi, mean, lo, hi) == 0)
			{
				set3 (mean, fit->cx + side * 0.3f * fit->size[0], bottom,
				      f == 0 ? split + 0.25f * length : split - 0.25f * length);
				set3 (hi, 0.0f, 0.0f, mean[2] + 0.03f * length);
			}
			set3 (feet[f][s], mean[0], bottom + 0.08f * h, mean[2]);
			toes[f][s] = hi[2];
			feet_z[f] += 0.5f * mean[2];
		}

		/* the trunk above them, measured a little inward */
		set3 (p, fit->cx, fit->hi[1], feet_z[f] + (f == 0 ? -0.12f : 0.12f) * (feet_z[0] - (f == 0 ? split : feet_z[1])));
		while (p[1] > bottom && !is_solid (fit->vox, p))
			p[1] -= fit->vox->cell;
		if (!find_run (fit, p, 1, &trunk[f][0], &trunk[f][1]))
		{
			trunk[f][0] = bottom + 0.5f * h;
			trunk[f][1] = bottom + 0.75f * h;
		}
	}

	set3 (hips, fit->cx, trunk[1][0] + 0.6f * (trunk[1][1] - trunk[1][0]), feet_z[1]);
	place (fit, "hips", 0, hips, AXIS_X, 0.05f * unit);
	set3 (chest, fit->cx, trunk[0][0] + 0.6f * (trunk[0][1] - trunk[0][0]), feet_z[0]);
	place (fit, "chest", 0, chest, AXIS_X, 0.05f * unit);
	lerp3 (hips, chest, 0.5f, p);
	place (fit, "spine", 0, p, AXIS_X | AXIS_Y, 0.05f * unit);

	/* the head: its front, and the top of the skull when that is in front */
	set3 (box_lo, -OPEN, bottom + 0.2f * h, feet_z[0]);
	set3 (box_hi, OPEN, OPEN, OPEN);
	if (!find_extreme (fit, box_lo, box_hi, 2, 1, nose))
		set3 (nose, fit->cx, chest[1] + 0.2f * h, fit->hi[2]);
	set3 (box_lo, -OPEN, fit->hi[1] - 0.06f * h, chest[2]);
	set3 (box_hi, OPEN, OPEN, OPEN);
	if (gather (fit, box_lo, box_hi, mean, lo, hi) > 0 && fit->hi[1] > trunk[0][1] + 0.05f * h)
		set3 (head, fit->cx, 0.5f * (MAX (nose[1], chest[1]) + fit->hi[1]), mean[2]);
	else
		lerp3 (chest, nose, 0.65f, head);
	place (fit, "head", 0, head, AXIS_X, 0.05f * unit);
	place_end (fit, "head", 0, nose);
	lerp3 (chest, head, 0.4f, p);
	place (fit, "neck", 0, p, AXIS_X | AXIS_Z, 0.08f * unit);

	/* the tail: the rearmost point above the legs */
	set3 (box_lo, -OPEN, bottom + 0.2f * h, -OPEN);
	set3 (box_hi, OPEN, OPEN, hips[2]);
	if (!find_extreme (fit, box_lo, box_hi, 2, -1, tail))
		set3 (tail, fit->cx, hips[1], fit->lo[2]);
	place_end (fit, "tail_3", 0, tail);
	lerp3 (hips, tail, CLAMP (0.14f * length / MAX (distance3 (hips, tail), 1e-6f), 0.1f, 0.5f), first);
	place (fit, "tail_1", 0, first, AXIS_X, 0.05f * unit);
	lerp3 (first, tail, 0.34f, p);
	place (fit, "tail_2", 0, p, AXIS_X | AXIS_Y, 0.08f * unit);
	lerp3 (first, tail, 0.67f, p);
	place (fit, "tail_3", 0, p, AXIS_X | AXIS_Y, 0.08f * unit);

	for (f = 0; f < 2; f++)
		for (side = 1; side >= -1; side -= 2)
		{
			gfloat *ankle = feet[f][side > 0 ? 0 : 1];
			gfloat  top[3];

			place (fit, f == 0 ? "front_foot@" : "back_foot@", side, ankle, AXIS_X | AXIS_Z, 0.04f * unit);
			set3 (p, ankle[0], bottom + 0.01f * h, MAX (toes[f][side > 0 ? 0 : 1], ankle[2] + 0.02f * h));
			place_end (fit, f == 0 ? "front_foot@" : "back_foot@", side, p);
			set3 (top, fit->cx + 0.85f * (ankle[0] - fit->cx),
			      trunk[f][0] + 0.35f * (trunk[f][1] - trunk[f][0]), ankle[2]);
			place (fit, f == 0 ? "front_upper_leg@" : "back_upper_leg@", side, top, AXIS_Z, 0.0f);
			lerp3 (top, ankle, 0.5f, p);
			place (fit, f == 0 ? "front_lower_leg@" : "back_lower_leg@", side, p, AXIS_X | AXIS_Z,
			       0.05f * unit);
		}
}

/* ==========================================================================
 * Bird
 * ========================================================================== */

static void
fit_bird (Fit *fit)
{
	gfloat   h = fit->size[1];
	gfloat   length = fit->size[2];
	gfloat   unit = MAX (h, length);
	gfloat   bottom = fit->lo[1];
	gfloat   box_lo[3];
	gfloat   box_hi[3];
	gfloat   body[3];
	gfloat   mean[3];
	gfloat   lo[3];
	gfloat   hi[3];
	gfloat   hips[3];
	gfloat   chest[3];
	gfloat   head[3];
	gfloat   beak[3];
	gfloat   tail[3];
	gfloat   p[3];
	gfloat   half;
	gfloat   belly;
	gint     side;

	/* most of a bird is its body: the middle of everything near the centre */
	set3 (box_lo, fit->cx - 0.2f * unit, -OPEN, -OPEN);
	set3 (box_hi, fit->cx + 0.2f * unit, OPEN, OPEN);
	gather (fit, box_lo, box_hi, body, lo, hi);
	body[0] = fit->cx;
	center (fit, body, AXIS_Y, 0.15f * h);
	half = find_run (fit, body, 0, &lo[0], &hi[0]) ? 0.5f * (hi[0] - lo[0]) : 0.2f * unit;
	half = MIN (half, 0.35f * unit);
	belly = find_run (fit, body, 1, &lo[1], &hi[1]) ? lo[1] : body[1] - half;

	set3 (hips, fit->cx, body[1], body[2] - 0.12f * length);
	place (fit, "hips", 0, hips, AXIS_X | AXIS_Y, 0.08f * unit);
	set3 (chest, fit->cx, body[1], body[2] + 0.14f * length);
	place (fit, "chest", 0, chest, AXIS_X | AXIS_Y, 0.08f * unit);

	set3 (box_lo, fit->cx - half, body[1], body[2]);
	set3 (box_hi, fit->cx + half, OPEN, OPEN);
	if (!find_extreme (fit, box_lo, box_hi, 2, 1, beak))
		set3 (beak, fit->cx, fit->hi[1] - 0.1f * h, fit->hi[2]);
	set3 (box_lo, fit->cx - half, fit->hi[1] - 0.06f * h, body[2]);
	set3 (box_hi, fit->cx + half, OPEN, OPEN);
	if (gather (fit, box_lo, box_hi, mean, lo, hi) > 0)
		set3 (head, fit->cx, 0.5f * (fit->hi[1] + beak[1]) - 0.03f * h, mean[2]);
	else
		lerp3 (chest, beak, 0.7f, head);
	place (fit, "head", 0, head, AXIS_X, 0.05f * unit);
	place_end (fit, "head", 0, beak);
	/* a neck stands on the front of the body, nearer to below the head */
	set3 (p, fit->cx, chest[1] + 0.5f * (head[1] - chest[1]), chest[2] + 0.75f * (head[2] - chest[2]));
	place (fit, "neck", 0, p, AXIS_X, 0.08f * unit);

	set3 (box_lo, fit->cx - half, belly, -OPEN);
	set3 (box_hi, fit->cx + half, OPEN, hips[2]);
	if (!find_extreme (fit, box_lo, box_hi, 2, -1, tail))
		set3 (tail, fit->cx, body[1], fit->lo[2]);
	lerp3 (hips, tail, 0.5f, p);
	place (fit, "tail", 0, p, AXIS_X | AXIS_Y, 0.05f * unit);
	place_end (fit, "tail", 0, tail);

	for (side = 1; side >= -1; side -= 2)
	{
		gfloat upper[3];
		gfloat tip[3];
		gfloat ankle[3];
		gfloat hip[3];
		gfloat span = side > 0 ? fit->hi[0] - fit->cx : fit->cx - fit->lo[0];

		if (span > 1.6f * half)
		{
			/* spread: out to the outermost point */
			set3 (box_lo, side > 0 ? fit->cx : -OPEN, -OPEN, -OPEN);
			set3 (box_hi, side > 0 ? OPEN : fit->cx, OPEN, OPEN);
			if (!find_extreme (fit, box_lo, box_hi, 0, side, tip))
				set3 (tip, fit->cx + side * span, body[1], body[2]);
			set3 (upper, fit->cx + side * 0.75f * half, body[1] + 0.3f * (tip[1] - body[1]),
			      0.5f * (chest[2] + body[2]));
		}
		else
		{
			/* folded: back along the side of the body */
			set3 (upper, fit->cx + side * 0.7f * half, body[1] + 0.1f * h, chest[2]);
			set3 (tip, fit->cx + side * 0.6f * half, body[1] + 0.05f * h,
			      hips[2] + 0.4f * (tail[2] - hips[2]));
		}
		place (fit, "wing_upper@", side, upper, 0, 0.0f);
		place_end (fit, "wing_tip@", side, tip);
		lerp3 (upper, tip, 0.38f, p);
		place (fit, "wing_lower@", side, p, span > 1.6f * half ? AXIS_Y : 0, 0.05f * unit);
		lerp3 (upper, tip, 0.7f, p);
		place (fit, "wing_tip@", side, p, span > 1.6f * half ? AXIS_Y : 0, 0.05f * unit);

		/* legs reach below the belly, or are hidden in it (a swimming bird) */
		set3 (box_lo, side > 0 ? fit->cx : -OPEN, -OPEN, -OPEN);
		set3 (box_hi, side > 0 ? OPEN : fit->cx, bottom + 0.05f * h, OPEN);
		if (belly > bottom + 0.1f * h && gather (fit, box_lo, box_hi, mean, lo, hi) > 0)
		{
			set3 (ankle, mean[0], bottom + 0.06f * h, mean[2]);
			set3 (p, mean[0], bottom + 0.01f * h, hi[2]);
			set3 (hip, fit->cx + CLAMP (mean[0] - fit->cx, -0.6f * half, 0.6f * half),
			      0.6f * belly + 0.4f * body[1], 0.5f * (hips[2] + mean[2]));
		}
		else
		{
			set3 (hip, fit->cx + side * 0.45f * half, 0.5f * (belly + body[1]), hips[2]);
			set3 (ankle, hip[0], belly + 0.1f * (body[1] - belly), hips[2]);
			set3 (p, hip[0], ankle[1], ankle[2] + 0.08f * length);
		}
		place (fit, "foot@", side, ankle, AXIS_X | AXIS_Z, 0.04f * unit);
		place_end (fit, "foot@", side, p);
		place (fit, "upper_leg@", side, hip, 0, 0.0f);
		lerp3 (hip, ankle, 0.5f, p);
		place (fit, "lower_leg@", side, p, AXIS_X | AXIS_Z, 0.05f * unit);
	}
}

/* ==========================================================================
 * Fitting
 * ========================================================================== */

static gboolean
check_mesh (const LrgMeshData  *mesh,
            GError            **error)
{
	if (lrg_mesh_data_get_n_triangles (mesh) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return FALSE;
	}
	return lrg_mesh_data_validate (mesh, error);
}

static const gfloat *
place_of (Fit         *fit,
          const gchar *name)
{
	const gfloat *p = g_hash_table_lookup (fit->places, name);

	g_assert (p != NULL);   /* the template table and its fit function agree */
	return p;
}

/* The bones of the template at the settled places. */
static LrgSkeleton *
build_skeleton (Fit *fit)
{
	LrgAutoRig           *self = fit->self;
	const TemplateBone   *bone;
	LrgSkeleton          *skeleton = lrg_skeleton_new ();
	g_autoptr(GHashTable) numbers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	gint                  n = 0;

	g_hash_table_remove_all (self->tails);
	for (bone = template_bones (self->rig_template); bone->name != NULL; bone++)
	{
		gboolean sided = g_str_has_suffix (bone->name, "@");
		gint     side;

		for (side = 1; side >= (sided ? -1 : 1); side -= 2)
		{
			g_autofree gchar   *name = side_name (bone->name, side);
			g_autoptr(LrgBone)  made = lrg_bone_new (name, n);
			LrgBonePose         pose;
			gfloat              world[3];
			gfloat              from[3] = { 0.0f, 0.0f, 0.0f };

			from_rig (self, place_of (fit, name), world);
			if (bone->parent != NULL)
			{
				g_autofree gchar *parent = side_name (bone->parent, side);

				from_rig (self, place_of (fit, parent), from);
				lrg_bone_set_parent_index (made, GPOINTER_TO_INT (g_hash_table_lookup (numbers, parent)) - 1);
			}
			lrg_bone_pose_set_identity (&pose);
			lrg_bone_pose_set_position (&pose, world[0] - from[0], world[1] - from[1], world[2] - from[2]);
			lrg_bone_set_bind_pose (made, &pose);
			lrg_bone_set_local_pose (made, &pose);
			if (bone->tip)
			{
				g_autofree gchar *end = end_name (name);
				gfloat           *tail = g_new (gfloat, 3);

				from_rig (self, place_of (fit, end), tail);
				lrg_bone_set_length (made, distance3 (world, tail));
				/* the caller may still move the bone */
				set3 (tail, tail[0] - world[0], tail[1] - world[1], tail[2] - world[2]);
				g_hash_table_insert (self->tails, g_strdup (name), tail);
			}
			lrg_skeleton_add_bone (skeleton, made);
			g_hash_table_insert (numbers, g_steal_pointer (&name), GINT_TO_POINTER (++n));

			/* a bone is as long as the way to its first child */
			if (bone->parent != NULL)
			{
				LrgBone *above = lrg_skeleton_get_bone (skeleton, lrg_bone_get_parent_index (made));
				gint     i;

				for (i = lrg_bone_get_parent_index (made) + 1; i < n - 1; i++)
					if (lrg_bone_get_parent_index (lrg_skeleton_get_bone (skeleton, i)) ==
					    lrg_bone_get_index (above))
						break;
				if (i == n - 1)
					lrg_bone_set_length (above, distance3 (world, from));
			}
		}
	}
	lrg_skeleton_calculate_world_poses (skeleton);
	lrg_skeleton_compute_inverse_bind_matrices (skeleton);
	return skeleton;
}

LrgSkeleton *
lrg_auto_rig_fit (LrgAutoRig         *self,
                  const LrgMeshData  *mesh,
                  GError            **error)
{
	static const gchar *const names[3] = { "biped", "quadruped", "bird" };
	g_autoptr(LrgMeshData) turned = NULL;
	g_autoptr(Voxels)      vox = NULL;
	LrgSkeleton           *skeleton;
	const gfloat          *positions;
	Fit                    fit;
	guint                  v;
	gfloat                 matrix[16];
	gfloat                 mean[3];
	gfloat                 lo[3];
	gfloat                 hi[3];
	gfloat                 box_lo[3];
	gfloat                 box_hi[3];
	guint                  i;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), NULL);
	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!check_mesh (mesh, error))
		return NULL;
	turned = lrg_mesh_data_copy (mesh);
	lrg_math3d_identity (matrix);
	matrix[0] = self->forward[1];
	matrix[2] = self->forward[0];
	matrix[8] = -self->forward[0];
	matrix[10] = self->forward[1];
	lrg_mesh_data_transform (turned, matrix);
	vox = voxels_new (turned, self->resolution, error);
	if (vox == NULL)
		return NULL;

	memset (&fit, 0, sizeof fit);
	fit.self = self;
	fit.vox = vox;
	keep_largest_part (vox);
	positions = lrg_mesh_data_get_positions (turned, NULL);
	set3 (fit.lo, G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT);
	set3 (fit.hi, -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT);
	for (v = 0; v < lrg_mesh_data_get_n_vertices (turned); v++)
	{
		const gfloat *p = positions + (gsize) v * 3;

		for (i = 0; i < 3 && is_solid (vox, p); i++)
		{
			fit.lo[i] = MIN (fit.lo[i], p[i]);
			fit.hi[i] = MAX (fit.hi[i], p[i]);
		}
	}
	for (i = 0; i < 3; i++)
		fit.size[i] = MAX (fit.hi[i] - fit.lo[i], 1e-6f);

	/* left and right meet in the middle of the box; one arm raised or a
	 * thing in one hand shifts that, so then the mass decides */
	fit.cx = 0.5f * (fit.lo[0] + fit.hi[0]);
	set3 (box_lo, -OPEN, -OPEN, -OPEN);
	set3 (box_hi, OPEN, OPEN, OPEN);
	if (gather (&fit, box_lo, box_hi, mean, lo, hi) > 0 && fabsf (mean[0] - fit.cx) > 0.03f * fit.size[0])
		fit.cx = mean[0];

	fit.places = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	switch (self->rig_template)
	{
	case LRG_RIG_TEMPLATE_QUADRUPED:
		fit_quadruped (&fit);
		break;
	case LRG_RIG_TEMPLATE_BIRD:
		fit_bird (&fit);
		break;
	case LRG_RIG_TEMPLATE_BIPED:
	default:
		fit_biped (&fit);
		break;
	}
	skeleton = build_skeleton (&fit);
	lrg_skeleton_set_name (skeleton, names[MIN ((guint) self->rig_template, 2)]);
	g_set_object (&self->fitted, skeleton);
	g_hash_table_unref (fit.places);
	return skeleton;
}

/* ==========================================================================
 * Binding
 * ========================================================================== */

typedef struct
{
	guint  bone;
	gfloat a[3];
	gfloat b[3];
} Segment;

typedef struct
{
	gfloat  distance;
	guint32 id;
} HeapItem;

typedef struct
{
	const Voxels  *vox;
	guint32       *ids;            /* per cell: number among the solid ones */
	guint32       *cells;          /* the reverse */
	guint          n_solid;
	const Segment *segments;       /* sorted by bone */
	const guint   *first;          /* per bone: its first segment; one more at the end */
	guint          n_bones;
	const gfloat  *points;         /* 3 per position */
	guint          n_points;
	gfloat        *distances;      /* n_bones per position */
} BindJob;

static gfloat
segment_distance (const Segment *segment,
                  const gfloat  *p)
{
	gfloat d[3];
	gfloat q[3];
	gfloat square = 0.0f;
	gfloat t = 0.0f;
	guint  i;

	for (i = 0; i < 3; i++)
	{
		d[i] = segment->b[i] - segment->a[i];
		square += d[i] * d[i];
		t += d[i] * (p[i] - segment->a[i]);
	}
	t = square > 0.0f ? CLAMP (t / square, 0.0f, 1.0f) : 0.0f;
	for (i = 0; i < 3; i++)
		q[i] = segment->a[i] + d[i] * t;
	return distance3 (p, q);
}

static void
heap_push (GArray  *heap,
           gfloat   distance,
           guint32  id)
{
	HeapItem  item;
	HeapItem *items;
	guint     i = heap->len;

	item.distance = distance;
	item.id = id;
	g_array_append_val (heap, item);
	items = (HeapItem *) (gpointer) heap->data;
	while (i > 0 && items[(i - 1) / 2].distance > distance)
	{
		items[i] = items[(i - 1) / 2];
		i = (i - 1) / 2;
	}
	items[i] = item;
}

static HeapItem
heap_pop (GArray *heap)
{
	HeapItem *items = (HeapItem *) (gpointer) heap->data;
	HeapItem  top = items[0];
	HeapItem  last = items[heap->len - 1];
	guint     n = heap->len - 1;
	guint     i = 0;

	g_array_set_size (heap, n);
	while (2 * i + 1 < n)
	{
		guint child = 2 * i + 1;

		if (child + 1 < n && items[child + 1].distance < items[child].distance)
			child++;
		if (items[child].distance >= last.distance)
			break;
		items[i] = items[child];
		i = child;
	}
	if (n > 0)
		items[i] = last;
	return top;
}

static void
cell_center (const Voxels *vox,
             guint32       cell,
             gfloat       *out)
{
	gint x = (gint) (cell % (guint32) vox->n[0]);
	gint y = (gint) (cell / (guint32) vox->n[0] % (guint32) vox->n[1]);
	gint z = (gint) (cell / (guint32) vox->n[0] / (guint32) vox->n[1]);

	set3 (out, voxel_center (vox, x, 0), voxel_center (vox, y, 1), voxel_center (vox, z, 2));
}

/* The distance of every position from one bone, through the body. */
static void
measure_bone (const BindJob *job,
              guint          bone)
{
	const Voxels      *vox = job->vox;
	g_autofree gfloat *distance = g_new (gfloat, MAX (job->n_solid, 1));
	g_autoptr(GArray)  heap = g_array_new (FALSE, FALSE, sizeof (HeapItem));
	gfloat             nearest = G_MAXFLOAT;
	guint              pass;
	guint              i;
	guint              s;

	/* start from the cells the bone passes through; a bone outside the
	 * body starts from the cells next to it, at a price */
	for (i = 0; i < job->n_solid; i++)
		distance[i] = FAR_AWAY;
	for (pass = 0; pass < 2; pass++)
	{
		for (i = 0; i < job->n_solid; i++)
		{
			gfloat p[3];
			gfloat d = G_MAXFLOAT;

			cell_center (vox, job->cells[i], p);
			for (s = job->first[bone]; s < job->first[bone + 1]; s++)
				d = MIN (d, segment_distance (&job->segments[s], p));
			nearest = MIN (nearest, d);
			if (pass == 0 && d > 0.87f * vox->cell)
				continue;
			if (pass == 1 && d > nearest + vox->cell)
				continue;
			distance[i] = pass == 0 ? d : 2.0f * d;
		}
		if (nearest <= 0.87f * vox->cell || nearest == G_MAXFLOAT)
			break;
	}
	if (nearest == G_MAXFLOAT)
		goto points;   /* not a bone with a segment */
	for (i = 0; i < job->n_solid; i++)
		if (distance[i] < FAR_AWAY)
			heap_push (heap, distance[i], i);

	while (heap->len > 0)
	{
		HeapItem item = heap_pop (heap);
		guint32  cell = job->cells[item.id];
		gint     x = (gint) (cell % (guint32) vox->n[0]);
		gint     y = (gint) (cell / (guint32) vox->n[0] % (guint32) vox->n[1]);
		gint     z = (gint) (cell / (guint32) vox->n[0] / (guint32) vox->n[1]);
		gint     dx;
		gint     dy;
		gint     dz;

		if (item.distance > distance[item.id])
			continue;
		/* the grid has an empty border, but a border is cheap to check */
		for (dz = -1; dz <= 1; dz++)
		for (dy = -1; dy <= 1; dy++)
		for (dx = -1; dx <= 1; dx++)
		{
			static const gfloat steps[4] = { 0.0f, 1.0f, 1.41421356f, 1.73205081f };
			gint                kind = dx * dx + dy * dy + dz * dz;
			guint32             next;
			gfloat              d;

			if (kind == 0 || x + dx < 0 || y + dy < 0 || z + dz < 0 || x + dx >= vox->n[0] ||
			    y + dy >= vox->n[1] || z + dz >= vox->n[2])
				continue;
			next = job->ids[voxel_at (vox, x + dx, y + dy, z + dz)];
			if (next == LRG_TEXEL_NONE)
				continue;
			d = item.distance + steps[kind] * vox->cell;
			if (d < distance[next])
			{
				distance[next] = d;
				heap_push (heap, d, next);
			}
		}
	}

points:
	for (i = 0; i < job->n_points; i++)
	{
		const gfloat *p = job->points + (gsize) i * 3;
		gfloat        best = FAR_AWAY;
		gint          at[3];
		gint          x;
		gint          y;
		gint          z;
		guint         axis;

		for (axis = 0; axis < 3; axis++)
			at[axis] = CLAMP (voxel_coord (vox, p[axis], axis), 0, vox->n[axis] - 1);
		for (z = MAX (at[2] - 1, 0); z <= MIN (at[2] + 1, vox->n[2] - 1); z++)
		for (y = MAX (at[1] - 1, 0); y <= MIN (at[1] + 1, vox->n[1] - 1); y++)
		for (x = MAX (at[0] - 1, 0); x <= MIN (at[0] + 1, vox->n[0] - 1); x++)
		{
			guint32 id = job->ids[voxel_at (vox, x, y, z)];
			gfloat  c[3];

			if (id == LRG_TEXEL_NONE || distance[id] >= FAR_AWAY)
				continue;
			set3 (c, voxel_center (vox, x, 0), voxel_center (vox, y, 1), voxel_center (vox, z, 2));
			best = MIN (best, distance[id] + distance3 (p, c));
		}
		job->distances[(gsize) i * job->n_bones + bone] = best;
	}
}

static void
measure_range (gsize    first,
               gsize    last,
               gpointer user_data)
{
	for (; first < last; first++)
		measure_bone ((const BindJob *) user_data, (guint) first);
}

/* Whether each index has its bone, at a place that is a number. */
static gboolean
check_bones (LrgSkeleton  *skeleton,
             GError      **error)
{
	guint n_bones = lrg_skeleton_get_bone_count (skeleton);
	guint i;

	for (i = 0; i < n_bones; i++)
	{
		LrgBone           *bone = lrg_skeleton_get_bone (skeleton, (gint) i);
		const LrgBonePose *pose;

		if (bone == NULL)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "The skeleton has no bone %u, but another index twice", i);
			return FALSE;
		}
		pose = lrg_bone_get_bind_pose (bone);
		if (!isfinite (pose->position_x) || !isfinite (pose->position_y) || !isfinite (pose->position_z) ||
		    !isfinite (pose->rotation_x) || !isfinite (pose->rotation_y) || !isfinite (pose->rotation_z) ||
		    !isfinite (pose->rotation_w) || !isfinite (pose->scale_x) || !isfinite (pose->scale_y) ||
		    !isfinite (pose->scale_z))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "The bind pose of bone %u is not finite", i);
			return FALSE;
		}
	}
	return TRUE;
}

static gint
compare_segments (gconstpointer a,
                  gconstpointer b)
{
	guint bone_a = ((const Segment *) a)->bone;
	guint bone_b = ((const Segment *) b)->bone;

	return bone_a < bone_b ? -1 : bone_a > bone_b;
}

/* Segments of the bones in the bind pose, sorted by bone: to each child, or
 * to the tip. */
static GArray *
bone_segments (LrgAutoRig  *self,
               LrgSkeleton *skeleton,
               GError     **error)
{
	guint                   n_bones = lrg_skeleton_get_bone_count (skeleton);
	g_autofree LrgBonePose *world = g_new0 (LrgBonePose, MAX (n_bones, 1));
	g_autofree guint8      *has_child = g_new0 (guint8, MAX (n_bones, 1));
	GArray                 *segments;
	guint                   i;

	if (n_bones == 0 || n_bones > G_MAXUINT16 ||
	    !lrg_skeleton_compute_bind_world_poses (skeleton, world, n_bones))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The skeleton needs bones with indices 0 .. count - 1");
		return NULL;
	}
	if (!check_bones (skeleton, error))
		return NULL;
	segments = g_array_new (FALSE, TRUE, sizeof (Segment));
	for (i = 0; i < n_bones; i++)
	{
		gint    parent = lrg_bone_get_parent_index (lrg_skeleton_get_bone (skeleton, (gint) i));
		Segment segment;

		if (parent < 0 || parent >= (gint) n_bones)
			continue;
		segment.bone = (guint) parent;
		set3 (segment.a, world[parent].position_x, world[parent].position_y, world[parent].position_z);
		set3 (segment.b, world[i].position_x, world[i].position_y, world[i].position_z);
		g_array_append_val (segments, segment);
		has_child[parent] = 1;
	}
	for (i = 0; i < n_bones; i++)
	{
		LrgBone      *bone = lrg_skeleton_get_bone (skeleton, (gint) i);
		Segment       segment;
		const gfloat *tail = NULL;
		gint          parent = lrg_bone_get_parent_index (bone);

		if (has_child[i])
			continue;
		segment.bone = i;
		set3 (segment.a, world[i].position_x, world[i].position_y, world[i].position_z);
		if (skeleton == self->fitted)
			tail = g_hash_table_lookup (self->tails, lrg_bone_get_name (bone));
		memcpy (segment.b, segment.a, sizeof segment.b);
		if (tail != NULL)
		{
			LrgBonePose end;

			lrg_bone_pose_set_identity (&end);
			lrg_bone_pose_set_position (&end, tail[0], tail[1], tail[2]);
			lrg_bone_pose_compose_into (&world[i], &end, &end);
			set3 (segment.b, end.position_x, end.position_y, end.position_z);
		}
		if (tail == NULL && parent >= 0 && parent < (gint) n_bones)
		{
			/* a tip of someone else's skeleton goes on straight */
			gfloat from[3];
			gfloat step;
			gfloat length = lrg_bone_get_length (bone);

			set3 (from, world[parent].position_x, world[parent].position_y, world[parent].position_z);
			step = distance3 (from, segment.a);
			if (!(length > 0.0f))
				length = 0.5f * step;
			if (step > 0.0f)
				lerp3 (from, segment.a, 1.0f + MIN (length, step) / step, segment.b);
		}
		g_array_append_val (segments, segment);
	}
	g_array_sort (segments, compare_segments);
	return segments;
}

static guint32
find_root (guint32 *parent,
           guint32  i)
{
	while (parent[i] != i)
	{
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

/*
 * adopt_loose_parts:
 * Parts no bone reaches (they touch the body nowhere) take the weights of
 * the nearest place that has some, one set for the whole part, so that
 * they move without bending.
 */
static void
adopt_loose_parts (const Voxels  *vox,
                   const gfloat  *points,
                   guint          n_points,
                   guint          n_bones,
                   const guint32 *corners,
                   gsize          n_corners,
                   const guint8  *reached,
                   gfloat        *weights)
{
	g_autofree guint32 *part = NULL;
	g_autofree guint32 *owner = NULL;
	g_autofree guint32 *donor = NULL;
	g_autofree guint32 *queue = NULL;
	gsize               head = 0;
	gsize               tail = 0;
	gsize               k;
	guint               i;
	gboolean            any = FALSE;

	for (i = 0; i < n_points && !any; i++)
		any = !reached[i];
	if (!any)
		return;

	part = g_new (guint32, n_points);
	for (i = 0; i < n_points; i++)
		part[i] = i;
	for (k = 0; k + 2 < n_corners; k += 3)
	{
		part[find_root (part, corners[k + 1])] = find_root (part, corners[k]);
		part[find_root (part, corners[k + 2])] = find_root (part, corners[k]);
	}

	/* spread out from the reached positions through all of space */
	owner = g_new (guint32, vox->n_cells);
	queue = g_new (guint32, vox->n_cells);
	donor = g_new (guint32, n_points);
	memset (owner, 0xff, vox->n_cells * sizeof (guint32));
	memset (donor, 0xff, n_points * sizeof (guint32));
	for (i = 0; i < n_points; i++)
	{
		const gfloat *p = points + (gsize) i * 3;
		gsize         cell;

		if (!reached[i])
			continue;
		cell = voxel_at (vox, CLAMP (voxel_coord (vox, p[0], 0), 0, vox->n[0] - 1),
		                 CLAMP (voxel_coord (vox, p[1], 1), 0, vox->n[1] - 1),
		                 CLAMP (voxel_coord (vox, p[2], 2), 0, vox->n[2] - 1));
		if (owner[cell] == LRG_TEXEL_NONE)
		{
			owner[cell] = i;
			queue[tail++] = (guint32) cell;
		}
	}
	while (head < tail)
	{
		guint32 cell = queue[head++];
		gint    x = (gint) (cell % (guint32) vox->n[0]);
		gint    y = (gint) (cell / (guint32) vox->n[0] % (guint32) vox->n[1]);
		gint    z = (gint) (cell / (guint32) vox->n[0] / (guint32) vox->n[1]);
		gint    side;

		for (side = 0; side < 6; side++)
		{
			gint  nx = x + (side == 0) - (side == 1);
			gint  ny = y + (side == 2) - (side == 3);
			gint  nz = z + (side == 4) - (side == 5);
			gsize next;

			if (nx < 0 || ny < 0 || nz < 0 || nx >= vox->n[0] || ny >= vox->n[1] || nz >= vox->n[2])
				continue;
			next = voxel_at (vox, nx, ny, nz);
			if (owner[next] != LRG_TEXEL_NONE)
				continue;
			owner[next] = owner[cell];
			queue[tail++] = (guint32) next;
		}
	}

	/* of all owners a part meets, the closest */
	for (i = 0; i < n_points; i++)
	{
		const gfloat *p = points + (gsize) i * 3;
		guint32       root;
		guint32       from;

		if (reached[i])
			continue;
		root = find_root (part, i);
		from = owner[voxel_at (vox, CLAMP (voxel_coord (vox, p[0], 0), 0, vox->n[0] - 1),
		                       CLAMP (voxel_coord (vox, p[1], 1), 0, vox->n[1] - 1),
		                       CLAMP (voxel_coord (vox, p[2], 2), 0, vox->n[2] - 1))];
		if (from == LRG_TEXEL_NONE)
			continue;
		/* the root's slot remembers the vertex of the part, not the donor */
		if (donor[root] == LRG_TEXEL_NONE)
			donor[root] = i;
		else
		{
			const gfloat *q = points + (gsize) donor[root] * 3;
			guint32       other = owner[voxel_at (vox, CLAMP (voxel_coord (vox, q[0], 0), 0, vox->n[0] - 1),
			                                      CLAMP (voxel_coord (vox, q[1], 1), 0, vox->n[1] - 1),
			                                      CLAMP (voxel_coord (vox, q[2], 2), 0, vox->n[2] - 1))];

			if (distance3 (p, points + (gsize) from * 3) < distance3 (q, points + (gsize) other * 3))
				donor[root] = i;
		}
	}
	for (i = 0; i < n_points; i++)
	{
		guint32       root;
		const gfloat *q;
		guint32       from;

		if (reached[i])
			continue;
		root = find_root (part, i);
		if (donor[root] == LRG_TEXEL_NONE)
			continue;
		q = points + (gsize) donor[root] * 3;
		from = owner[voxel_at (vox, CLAMP (voxel_coord (vox, q[0], 0), 0, vox->n[0] - 1),
		                       CLAMP (voxel_coord (vox, q[1], 1), 0, vox->n[1] - 1),
		                       CLAMP (voxel_coord (vox, q[2], 2), 0, vox->n[2] - 1))];
		memcpy (weights + (gsize) i * n_bones, weights + (gsize) from * n_bones, n_bones * sizeof (gfloat));
	}
}

/*
 * strongest_bones:
 * The largest weights of a position, at most five, in order.
 */
static guint
strongest_bones (const gfloat *weights,
                 guint         n_bones,
                 guint        *best)
{
	guint n = 0;
	guint b;
	guint i;

	for (b = 0; b < n_bones; b++)
	{
		if (!(weights[b] > 0.0f))
			continue;
		for (i = n; i > 0 && weights[best[i - 1]] < weights[b]; i--)
			if (i < 5)
				best[i] = best[i - 1];
		if (i < 5)
		{
			best[i] = b;
			n = MIN (n + 1, 5);
		}
	}
	return n;
}

/*
 * keep_four:
 * Leaves the four largest weights, lowered by the fifth: a joint that
 * drops out of the four then does so from zero, not with a jump that would
 * tear the surface between two vertices.
 */
static void
keep_four (gfloat *weights,
           guint   n_bones)
{
	guint  best[5];
	gfloat kept[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat sum = 0.0f;
	gfloat fifth;
	guint  n = strongest_bones (weights, n_bones, best);
	guint  i;

	if (n == 0)
		return;
	/* never all of the largest: five equal joints must leave something */
	fifth = n == 5 ? MIN (weights[best[4]], 0.95f * weights[best[0]]) : 0.0f;
	for (i = 0; i < MIN (n, 4); i++)
	{
		kept[i] = MAX (weights[best[i]] - fifth, 0.0f);
		sum += kept[i];
	}
	memset (weights, 0, n_bones * sizeof (gfloat));
	for (i = 0; i < MIN (n, 4); i++)
		weights[best[i]] = kept[i] / sum;
}

/*
 * smooth_weights:
 * Averages the weights of each position with its neighbours', and cuts
 * back to four joints each time.  Cutting only once at the end would leave
 * steps where many bones are about equally near.  Near neighbours count
 * more: otherwise the two ends of a tiny edge, with different neighbours,
 * would drift apart.
 */
static void
smooth_weights (gfloat        *weights,
                const gfloat  *points,
                guint          n_points,
                guint          n_bones,
                const guint32 *corners,
                gsize          n_corners,
                const guint8  *reached,
                guint          passes)
{
	g_autofree gfloat *sum = NULL;
	g_autofree gfloat *count = NULL;
	gdouble            mean = 0.0;
	guint              pass;
	gsize              k;
	guint              i;
	guint              b;

	for (k = 0; k < n_corners; k++)
		mean += distance3 (points + (gsize) corners[k] * 3,
		                   points + (gsize) corners[k % 3 == 2 ? k - 2 : k + 1] * 3) / (gdouble) n_corners;
	for (i = 0; i < n_points; i++)
		keep_four (weights + (gsize) i * n_bones, n_bones);
	if (passes == 0)
		return;
	sum = g_new (gfloat, (gsize) n_points * n_bones);
	count = g_new (gfloat, n_points);
	for (pass = 0; pass < passes; pass++)
	{
		memset (sum, 0, (gsize) n_points * n_bones * sizeof (gfloat));
		memset (count, 0, n_points * sizeof (gfloat));
		for (k = 0; k < n_corners; k++)
		{
			guint32 a = corners[k];
			guint32 c = corners[k % 3 == 2 ? k - 2 : k + 1];
			gfloat  near;

			if (a == c || !reached[a] || !reached[c])
				continue;
			near = 1.0f / (distance3 (points + (gsize) a * 3, points + (gsize) c * 3) +
			               0.05f * (gfloat) mean);
			for (b = 0; b < n_bones; b++)
			{
				sum[(gsize) a * n_bones + b] += near * weights[(gsize) c * n_bones + b];
				sum[(gsize) c * n_bones + b] += near * weights[(gsize) a * n_bones + b];
			}
			count[a] += near;
			count[c] += near;
		}
		for (i = 0; i < n_points; i++)
		{
			gfloat *w = weights + (gsize) i * n_bones;

			for (b = 0; b < n_bones && count[i] > 0.0f; b++)
				w[b] = 0.5f * w[b] + 0.5f * sum[(gsize) i * n_bones + b] / count[i];
			keep_four (w, n_bones);
		}
	}
}

/* The weights of a position as joints and weights that sum to 1. */
static void
write_strongest (const gfloat *weights,
                 guint         n_bones,
                 guint16      *joints,
                 gfloat       *out)
{
	guint  best[5];
	guint  n = strongest_bones (weights, n_bones, best);
	guint  i;
	gfloat sum = 0.0f;

	memset (joints, 0, 4 * sizeof (guint16));
	memset (out, 0, 4 * sizeof (gfloat));
	if (n == 0)
	{
		out[0] = 1.0f;
		return;
	}
	for (i = 0; i < MIN (n, 4); i++)
	{
		if (weights[best[i]] < 1e-4f * weights[best[0]])
			break;
		joints[i] = (guint16) best[i];
		out[i] = weights[best[i]];
		sum += out[i];
	}
	for (i = 0; i < 4; i++)
		out[i] /= sum;
}

gboolean
lrg_auto_rig_bind (LrgAutoRig   *self,
                   LrgMeshData  *mesh,
                   LrgSkeleton  *skeleton,
                   GError      **error)
{
	g_autoptr(Voxels)   vox = NULL;
	g_autoptr(GArray)   segments = NULL;
	g_autofree guint32 *group = NULL;
	g_autofree guint32 *corners = NULL;
	g_autofree guint32 *ids = NULL;
	g_autofree guint32 *cells = NULL;
	g_autofree gfloat  *points = NULL;
	g_autofree gfloat  *weights = NULL;
	g_autofree guint8  *reached = NULL;
	g_autofree guint16 *joints = NULL;
	g_autofree gfloat  *strongest = NULL;
	g_autofree guint   *first = NULL;
	const gfloat       *positions;
	const guint32      *indices;
	BindJob             job;
	gsize               n_indices = 0;
	gsize               k;
	guint               n_vertices;
	guint               n_points;
	guint               n_bones;
	guint               i;
	guint               b;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), FALSE);
	g_return_val_if_fail (mesh != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_SKELETON (skeleton), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!check_mesh (mesh, error))
		return FALSE;
	segments = bone_segments (self, skeleton, error);
	if (segments == NULL)
		return FALSE;
	vox = voxels_new (mesh, self->resolution, error);
	if (vox == NULL)
		return FALSE;

	/* vertices at one position are one */
	n_bones = lrg_skeleton_get_bone_count (skeleton);
	n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	group = g_new (guint32, n_vertices);
	n_points = _lrg_position_map (positions, n_vertices, group);
	if ((guint64) n_points * n_bones > MAX_WEIGHTS)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "%u positions and %u bones are too many to bind at once", n_points, n_bones);
		return FALSE;
	}
	points = g_new (gfloat, (gsize) n_points * 3);
	for (i = 0; i < n_vertices; i++)
		memcpy (points + (gsize) group[i] * 3, positions + (gsize) i * 3, 3 * sizeof (gfloat));
	corners = g_new (guint32, n_indices);
	for (k = 0; k < n_indices; k++)
		corners[k] = group[indices[k]];

	memset (&job, 0, sizeof job);
	ids = g_new (guint32, vox->n_cells);
	cells = g_new (guint32, vox->n_cells);
	for (k = 0; k < vox->n_cells; k++)
	{
		ids[k] = LRG_TEXEL_NONE;
		if (vox->solid[k])
		{
			cells[job.n_solid] = (guint32) k;
			ids[k] = job.n_solid++;
		}
	}
	weights = g_new (gfloat, (gsize) n_points * n_bones);
	job.vox = vox;
	job.ids = ids;
	job.cells = cells;
	job.segments = (const Segment *) (gpointer) segments->data;
	/* every bone has one at least */
	first = g_new0 (guint, (gsize) n_bones + 1);
	for (i = 0; i < segments->len; i++)
		first[g_array_index (segments, Segment, i).bone + 1] = i + 1;
	job.first = first;
	job.n_bones = n_bones;
	job.points = points;
	job.n_points = n_points;
	job.distances = weights;
	_lrg_parallel_for (n_bones, 1, 0, measure_range, &job);

	/* the closer the more, by the fourth power of the ratio */
	reached = g_new0 (guint8, n_points);
	for (i = 0; i < n_points; i++)
	{
		gfloat *w = weights + (gsize) i * n_bones;
		gfloat  nearest = FAR_AWAY;
		gfloat  sum = 0.0f;

		for (b = 0; b < n_bones; b++)
			nearest = MIN (nearest, w[b]);
		reached[i] = nearest < FAR_AWAY;
		for (b = 0; b < n_bones; b++)
		{
			gfloat ratio = 0.0f;

			if (reached[i] && w[b] < FAR_AWAY)
				ratio = (nearest + 0.1f * vox->cell) / (w[b] + 0.1f * vox->cell);
			w[b] = ratio * ratio * ratio * ratio;
			sum += w[b];
		}
		for (b = 0; b < n_bones && sum > 0.0f; b++)
			w[b] /= sum;
	}
	smooth_weights (weights, points, n_points, n_bones, corners, n_indices, reached, self->smoothing);
	adopt_loose_parts (vox, points, n_points, n_bones, corners, n_indices, reached, weights);

	joints = g_new (guint16, (gsize) n_vertices * 4);
	strongest = g_new (gfloat, (gsize) n_vertices * 4);
	for (i = 0; i < n_vertices; i++)
		write_strongest (weights + (gsize) group[i] * n_bones, n_bones, joints + (gsize) i * 4,
		                 strongest + (gsize) i * 4);
	return lrg_mesh_data_set_joints (mesh, joints, (gsize) n_vertices * 4) &&
	       lrg_mesh_data_set_weights (mesh, strongest, (gsize) n_vertices * 4);
}

LrgSkeleton *
lrg_auto_rig_rig (LrgAutoRig   *self,
                  LrgMeshData  *mesh,
                  GError      **error)
{
	g_autoptr(LrgSkeleton) skeleton = NULL;

	g_return_val_if_fail (LRG_IS_AUTO_RIG (self), NULL);
	g_return_val_if_fail (mesh != NULL, NULL);

	skeleton = lrg_auto_rig_fit (self, mesh, error);
	if (skeleton == NULL || !lrg_auto_rig_bind (self, mesh, skeleton, error))
		return NULL;
	return g_steal_pointer (&skeleton);
}

/* ==========================================================================
 * Posing
 * ========================================================================== */

LrgMeshData *
lrg_mesh_data_new_posed (const LrgMeshData  *self,
                         LrgSkeleton        *skeleton,
                         GError            **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autofree gfloat     *palette = NULL;
	g_autofree guint8     *known = NULL;
	g_autofree LrgBonePose *bind = NULL;
	const guint16         *joints;
	const gfloat          *weights;
	gfloat                *positions;
	gfloat                *normals = NULL;
	gfloat                *tangents = NULL;
	guint                  n_bones;
	guint                  n_vertices;
	guint                  i;
	guint                  c;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (LRG_IS_SKELETON (skeleton), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	joints = lrg_mesh_data_get_joints (self, NULL);
	weights = lrg_mesh_data_get_weights (self, NULL);
	if (joints == NULL || weights == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "The mesh has no joints and weights");
		return NULL;
	}

	/* what each bone does to the bind pose */
	n_bones = lrg_skeleton_get_bone_count (skeleton);
	bind = g_new0 (LrgBonePose, MAX (n_bones, 1));
	if (n_bones == 0 || !lrg_skeleton_compute_bind_world_poses (skeleton, bind, n_bones))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "The skeleton needs bones with indices 0 .. count - 1");
		return NULL;
	}
	if (!check_bones (skeleton, error))
		return NULL;
	lrg_skeleton_calculate_world_poses (skeleton);
	palette = g_new (gfloat, (gsize) n_bones * 16);
	for (i = 0; i < n_bones; i++)
	{
		const gfloat *own = lrg_skeleton_get_inverse_bind_matrix (skeleton, (gint) i);
		gfloat        world[16];
		gfloat        rest[16];
		gfloat        inverse[16];

		lrg_bone_pose_to_matrix (lrg_bone_get_world_pose (lrg_skeleton_get_bone (skeleton, (gint) i)), world);
		if (own == NULL)
		{
			lrg_bone_pose_to_matrix (&bind[i], rest);
			if (!lrg_math3d_invert (rest, inverse))
				lrg_math3d_identity (inverse);
			own = inverse;
		}
		lrg_math3d_multiply (world, own, palette + (gsize) i * 16);
	}

	mesh = lrg_mesh_data_copy (self);
	n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	positions = lrg_mesh_data_edit_positions (mesh);
	if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_NORMAL))
		normals = lrg_mesh_data_edit_normals (mesh);
	if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_TANGENT))
		tangents = lrg_mesh_data_edit_tangents (mesh);
	for (i = 0; i < n_vertices; i++)
	{
		gfloat m[16] = { 0.0f };
		gfloat sum = 0.0f;
		gfloat p[3];

		for (c = 0; c < 4; c++)
		{
			gfloat w = weights[(gsize) i * 4 + c];
			guint  joint = joints[(gsize) i * 4 + c];
			guint  e;

			if (!(w > 0.0f))
				continue;
			if (joint >= n_bones)
			{
				g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
				             "Vertex %u follows joint %u of %u", i, joint, n_bones);
				return NULL;
			}
			for (e = 0; e < 16; e++)
				m[e] += palette[(gsize) joint * 16 + e] * w;
			sum += w;
		}
		if (!(sum > 0.0f))
			continue;
		for (c = 0; c < 16; c++)
			m[c] /= sum;
		memcpy (p, positions + (gsize) i * 3, sizeof p);
		lrg_math3d_transform_point (m, p, positions + (gsize) i * 3);
		if (normals != NULL)
		{
			/* by the cofactors, which is the inverse transpose up to size */
			gfloat *n = normals + (gsize) i * 3;
			gfloat  q[3];
			gfloat  length;

			q[0] = (m[5] * m[10] - m[6] * m[9]) * n[0] + (m[2] * m[9] - m[1] * m[10]) * n[1] +
			       (m[1] * m[6] - m[2] * m[5]) * n[2];
			q[1] = (m[6] * m[8] - m[4] * m[10]) * n[0] + (m[0] * m[10] - m[2] * m[8]) * n[1] +
			       (m[2] * m[4] - m[0] * m[6]) * n[2];
			q[2] = (m[4] * m[9] - m[5] * m[8]) * n[0] + (m[1] * m[8] - m[0] * m[9]) * n[1] +
			       (m[0] * m[5] - m[1] * m[4]) * n[2];
			length = sqrtf (q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
			for (c = 0; c < 3 && length > 1e-12f; c++)
				n[c] = q[c] / length;
		}
		if (tangents != NULL)
		{
			gfloat *t = tangents + (gsize) i * 4;
			gfloat  q[3];
			gfloat  length;

			lrg_math3d_transform_direction (m, t, q);
			length = sqrtf (q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
			for (c = 0; c < 3 && length > 1e-12f; c++)
				t[c] = q[c] / length;
		}
	}
	return g_steal_pointer (&mesh);
}
