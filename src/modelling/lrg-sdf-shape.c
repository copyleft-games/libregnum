/* lrg-sdf-shape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSdfShape: evaluation, bounds and YAML of shape graphs.
 */

#include "config.h"

#include <float.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-sdf-shape.h"
#include "lrg-sdf-shape-private.h"
#include "lrg-mesh-field.h"
#include "lrg-modelling-private.h"
#include "lrg-sdf-mesher.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../shading/lrg-noise.h"

#define MAX_PARAMS (6)
#define MAX_VALUES (12)

/* deepest graph in a file */
#define MAX_DEPTH (64)

/* a distance this many times too large is not worth skipping space for */
#define MAX_LIPSCHITZ (8.0)

/* steepest slope of a noise octave of frequency 1 */
#define NOISE_SLOPE (5.0)

#define BEND_SAMPLES (64)

/* bounds are searched in cells of 1 / 32 of their size, a few times */
#define TIGHTEN_DEPTH  (5)
#define TIGHTEN_PASSES (4)

/* most nodes that one distance of a shape from a file may look at */
#define MAX_VISITS (65536.0)

/* An empty box has min above max. */
typedef struct
{
	gfloat min[3];
	gfloat max[3];
} Box;

struct _LrgSdfShape
{
	GObject          parent_instance;

	LrgSdfShapeType  type;
	gchar           *name;
	gfloat           values[MAX_VALUES];
	GPtrArray       *children;

	gfloat           location[3];
	gfloat           rotation[3];
	gfloat           scale[3];
	gboolean         placed;        /* the transform is not the identity */
	gfloat           inverse[16];
	gfloat           smallest;      /* lowest scale factor */

	gboolean         has_color;
	gfloat           color[4];      /* as on screen */
	gfloat           linear[4];
	gint             slot;

	/* a frozen copy knows the box of its children (see children_extent()) */
	gboolean         frozen;
	gboolean         has_extent;
	Box              extent;

	/* LRG_SDF_SHAPE_MESH */
	LrgMeshField    *field;

	/* LRG_SDF_SHAPE_FUNCTION */
	LrgSdf3Func      func;
	gpointer         func_data;
	GDestroyNotify   func_destroy;
	gfloat           func_min[3];
	gfloat           func_max[3];
};

G_DEFINE_FINAL_TYPE (LrgSdfShape, lrg_sdf_shape, G_TYPE_OBJECT)

GType
lrg_sdf_shape_type_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SDF_SHAPE_SPHERE, "LRG_SDF_SHAPE_SPHERE", "sphere" },
		{ LRG_SDF_SHAPE_ELLIPSOID, "LRG_SDF_SHAPE_ELLIPSOID", "ellipsoid" },
		{ LRG_SDF_SHAPE_BOX, "LRG_SDF_SHAPE_BOX", "box" },
		{ LRG_SDF_SHAPE_CAPSULE, "LRG_SDF_SHAPE_CAPSULE", "capsule" },
		{ LRG_SDF_SHAPE_ROUND_CONE, "LRG_SDF_SHAPE_ROUND_CONE", "round-cone" },
		{ LRG_SDF_SHAPE_CYLINDER, "LRG_SDF_SHAPE_CYLINDER", "cylinder" },
		{ LRG_SDF_SHAPE_CONE, "LRG_SDF_SHAPE_CONE", "cone" },
		{ LRG_SDF_SHAPE_TORUS, "LRG_SDF_SHAPE_TORUS", "torus" },
		{ LRG_SDF_SHAPE_PLANE, "LRG_SDF_SHAPE_PLANE", "plane" },
		{ LRG_SDF_SHAPE_MESH, "LRG_SDF_SHAPE_MESH", "mesh" },
		{ LRG_SDF_SHAPE_FUNCTION, "LRG_SDF_SHAPE_FUNCTION", "function" },
		{ LRG_SDF_SHAPE_UNION, "LRG_SDF_SHAPE_UNION", "union" },
		{ LRG_SDF_SHAPE_SUBTRACT, "LRG_SDF_SHAPE_SUBTRACT", "subtract" },
		{ LRG_SDF_SHAPE_INTERSECT, "LRG_SDF_SHAPE_INTERSECT", "intersect" },
		{ LRG_SDF_SHAPE_ROUND, "LRG_SDF_SHAPE_ROUND", "round" },
		{ LRG_SDF_SHAPE_SHELL, "LRG_SDF_SHAPE_SHELL", "shell" },
		{ LRG_SDF_SHAPE_MIRROR, "LRG_SDF_SHAPE_MIRROR", "mirror" },
		{ LRG_SDF_SHAPE_TWIST, "LRG_SDF_SHAPE_TWIST", "twist" },
		{ LRG_SDF_SHAPE_BEND, "LRG_SDF_SHAPE_BEND", "bend" },
		{ LRG_SDF_SHAPE_TAPER, "LRG_SDF_SHAPE_TAPER", "taper" },
		{ LRG_SDF_SHAPE_DISPLACE, "LRG_SDF_SHAPE_DISPLACE", "displace" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSdfShapeType"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Parameters
 * ========================================================================== */

typedef enum
{
	PARAM_NUMBER,
	PARAM_WHOLE,
	PARAM_AXIS
} ParamKind;

/* A parameter of a type; "at" is its place in values. */
typedef struct
{
	const gchar *name;
	ParamKind    kind;
	guint        at;
	guint        n;
	gfloat       initial[3];
	gfloat       min;
	gfloat       max;
} Param;

#define BIG   (1e9f)
#define TINY  (1e-6f)

static const Param params[][MAX_PARAMS + 1] = {
	/* sphere */
	{ { "radius", PARAM_NUMBER, 0, 1, { 1 }, 0, BIG } },
	/* ellipsoid */
	{ { "radii", PARAM_NUMBER, 0, 3, { 1, 0.75f, 0.5f }, TINY, BIG } },
	/* box */
	{ { "size", PARAM_NUMBER, 0, 3, { 2, 2, 2 }, 0, BIG },
	  { "round", PARAM_NUMBER, 3, 1, { 0 }, 0, BIG } },
	/* capsule */
	{ { "from", PARAM_NUMBER, 0, 3, { 0, -0.5f, 0 }, -BIG, BIG },
	  { "to", PARAM_NUMBER, 3, 3, { 0, 0.5f, 0 }, -BIG, BIG },
	  { "radius", PARAM_NUMBER, 6, 1, { 0.5f }, 0, BIG } },
	/* round cone */
	{ { "from", PARAM_NUMBER, 0, 3, { 0, -0.5f, 0 }, -BIG, BIG },
	  { "to", PARAM_NUMBER, 3, 3, { 0, 0.75f, 0 }, -BIG, BIG },
	  { "radius", PARAM_NUMBER, 6, 1, { 0.5f }, 0, BIG },
	  { "radius2", PARAM_NUMBER, 7, 1, { 0.25f }, 0, BIG } },
	/* cylinder */
	{ { "radius", PARAM_NUMBER, 0, 1, { 1 }, 0, BIG },
	  { "height", PARAM_NUMBER, 1, 1, { 2 }, 0, BIG },
	  { "round", PARAM_NUMBER, 2, 1, { 0 }, 0, BIG } },
	/* cone */
	{ { "radius", PARAM_NUMBER, 0, 1, { 1 }, 0, BIG },
	  { "radius2", PARAM_NUMBER, 1, 1, { 0 }, 0, BIG },
	  { "height", PARAM_NUMBER, 2, 1, { 2 }, TINY, BIG },
	  { "round", PARAM_NUMBER, 3, 1, { 0 }, 0, BIG } },
	/* torus */
	{ { "radius", PARAM_NUMBER, 0, 1, { 0.75f }, 0, BIG },
	  { "radius2", PARAM_NUMBER, 1, 1, { 0.25f }, 0, BIG } },
	/* plane */
	{ { "normal", PARAM_NUMBER, 0, 3, { 0, 1, 0 }, -BIG, BIG },
	  { "offset", PARAM_NUMBER, 3, 1, { 0 }, -BIG, BIG } },
	/* mesh, function */
	{ { NULL } },
	{ { NULL } },
	/* union, subtract, intersect */
	{ { "smooth", PARAM_NUMBER, 0, 1, { 0 }, 0, BIG } },
	{ { "smooth", PARAM_NUMBER, 0, 1, { 0 }, 0, BIG } },
	{ { "smooth", PARAM_NUMBER, 0, 1, { 0 }, 0, BIG } },
	/* round */
	{ { "distance", PARAM_NUMBER, 0, 1, { 0 }, -BIG, BIG } },
	/* shell */
	{ { "thickness", PARAM_NUMBER, 0, 1, { 0.1f }, 0, BIG } },
	/* mirror */
	{ { "axis", PARAM_AXIS, 0, 1, { 0 }, 0, 2 },
	  { "offset", PARAM_NUMBER, 1, 1, { 0 }, -BIG, BIG },
	  { "smooth", PARAM_NUMBER, 2, 1, { 0 }, 0, BIG } },
	/* twist */
	{ { "axis", PARAM_AXIS, 0, 1, { 1 }, 0, 2 },
	  { "angle", PARAM_NUMBER, 1, 1, { 0 }, -1000, 1000 } },
	/* bend */
	{ { "axis", PARAM_AXIS, 0, 1, { 1 }, 0, 2 },
	  { "toward", PARAM_AXIS, 1, 1, { 0 }, 0, 2 },
	  { "angle", PARAM_NUMBER, 2, 1, { 0 }, -1000, 1000 },
	  { "from", PARAM_NUMBER, 3, 1, { 0 }, -BIG, BIG },
	  { "to", PARAM_NUMBER, 4, 1, { 0 }, -BIG, BIG } },
	/* taper */
	{ { "axis", PARAM_AXIS, 0, 1, { 1 }, 0, 2 },
	  { "from", PARAM_NUMBER, 1, 1, { -1 }, -BIG, BIG },
	  { "to", PARAM_NUMBER, 2, 1, { 1 }, -BIG, BIG },
	  { "scale_from", PARAM_NUMBER, 3, 1, { 1 }, 0.01f, 1000 },
	  { "scale_to", PARAM_NUMBER, 4, 1, { 1 }, 0.01f, 1000 } },
	/* displace */
	{ { "amplitude", PARAM_NUMBER, 0, 1, { 0 }, -BIG, BIG },
	  { "frequency", PARAM_NUMBER, 1, 1, { 1 }, 0, 1e6f },
	  { "octaves", PARAM_WHOLE, 2, 1, { 1 }, 1, 16 },
	  { "seed", PARAM_WHOLE, 3, 1, { 0 }, 0, 16777216 } }
};

static const Param *
find_param (const LrgSdfShape *self,
            const gchar       *name)
{
	const Param *p;

	for (p = params[self->type]; p->name != NULL; p++)
		if (g_strcmp0 (p->name, name) == 0)
			return p;
	return NULL;
}

static gboolean
takes_children (LrgSdfShapeType type)
{
	return type >= LRG_SDF_SHAPE_UNION;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_sdf_shape_finalize (GObject *object)
{
	LrgSdfShape *self = LRG_SDF_SHAPE (object);

	g_free (self->name);
	g_clear_pointer (&self->children, g_ptr_array_unref);
	g_clear_object (&self->field);
	if (self->func_destroy != NULL)
		self->func_destroy (self->func_data);

	G_OBJECT_CLASS (lrg_sdf_shape_parent_class)->finalize (object);
}

static void
lrg_sdf_shape_class_init (LrgSdfShapeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_sdf_shape_finalize;
}

static void
lrg_sdf_shape_init (LrgSdfShape *self)
{
	self->children = g_ptr_array_new_with_free_func (g_object_unref);
	self->scale[0] = self->scale[1] = self->scale[2] = 1.0f;
	self->smallest = 1.0f;
	self->slot = -1;
	self->values[0] = 1.0f;   /* g_object_new() makes a sphere */
}

static void
update_transform (LrgSdfShape *self)
{
	gfloat matrix[16];
	gint   k;

	self->placed = FALSE;
	for (k = 0; k < 3; k++)
		if (self->location[k] != 0.0f || self->rotation[k] != 0.0f || self->scale[k] != 1.0f)
			self->placed = TRUE;
	self->smallest = MIN (fabsf (self->scale[0]), MIN (fabsf (self->scale[1]), fabsf (self->scale[2])));
	lrg_math3d_compose (self->location, self->rotation, self->scale, matrix);
	if (!lrg_math3d_invert (matrix, self->inverse))
		lrg_math3d_identity (self->inverse);
}

static LrgSdfShape *
new_of_type (LrgSdfShapeType type)
{
	LrgSdfShape *self = (LrgSdfShape *) g_object_new (LRG_TYPE_SDF_SHAPE, NULL);
	const Param *p;
	guint        i;

	self->type = type;
	for (p = params[type]; p->name != NULL; p++)
		for (i = 0; i < p->n; i++)
			self->values[p->at + i] = p->initial[i];
	return self;
}

LrgSdfShape *
lrg_sdf_shape_new (LrgSdfShapeType type)
{
	g_return_val_if_fail ((guint) type <= LRG_SDF_SHAPE_DISPLACE, NULL);
	g_return_val_if_fail (type != LRG_SDF_SHAPE_MESH && type != LRG_SDF_SHAPE_FUNCTION, NULL);

	return new_of_type (type);
}

LrgSdfShape *
lrg_sdf_shape_new_combined (LrgSdfShapeType  type,
                            LrgSdfShape     *a,
                            LrgSdfShape     *b,
                            gfloat           smooth)
{
	LrgSdfShape *self;

	g_return_val_if_fail (type >= LRG_SDF_SHAPE_UNION && type <= LRG_SDF_SHAPE_INTERSECT, NULL);
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (a) && LRG_IS_SDF_SHAPE (b), NULL);

	self = new_of_type (type);
	lrg_sdf_shape_set_param (self, "smooth", MAX (smooth, 0.0f));
	lrg_sdf_shape_add_child (self, a);
	lrg_sdf_shape_add_child (self, b);
	return self;
}

LrgSdfShape *
lrg_sdf_shape_new_mesh (const LrgMeshData  *mesh,
                        GError            **error)
{
	LrgMeshField *field;
	LrgSdfShape  *self;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	field = lrg_mesh_field_new (mesh, error);
	if (field == NULL)
		return NULL;
	self = new_of_type (LRG_SDF_SHAPE_MESH);
	self->field = field;
	return self;
}

LrgSdfShape *
lrg_sdf_shape_new_function (LrgSdf3Func     func,
                            gpointer        user_data,
                            GDestroyNotify  destroy,
                            const gfloat   *min,
                            const gfloat   *max)
{
	LrgSdfShape *self;
	gint         k;

	g_return_val_if_fail (func != NULL, NULL);
	g_return_val_if_fail (min != NULL && max != NULL, NULL);
	for (k = 0; k < 3; k++)
		g_return_val_if_fail (isfinite (min[k]) && isfinite (max[k]) && max[k] >= min[k], NULL);

	self = new_of_type (LRG_SDF_SHAPE_FUNCTION);
	self->func = func;
	self->func_data = user_data;
	self->func_destroy = destroy;
	memcpy (self->func_min, min, sizeof self->func_min);
	memcpy (self->func_max, max, sizeof self->func_max);
	return self;
}

/* ==========================================================================
 * Accessors
 * ========================================================================== */

LrgSdfShapeType
lrg_sdf_shape_get_shape_type (LrgSdfShape *self)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), LRG_SDF_SHAPE_SPHERE);

	return self->type;
}

void
lrg_sdf_shape_set_name (LrgSdfShape *self,
                        const gchar *name)
{
	gchar *copy;

	g_return_if_fail (LRG_IS_SDF_SHAPE (self));

	copy = g_strdup (name);
	g_free (self->name);
	self->name = copy;
}

const gchar *
lrg_sdf_shape_get_name (LrgSdfShape *self)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);

	return self->name;
}

LrgSdfShape *
lrg_sdf_shape_find (LrgSdfShape *self,
                    const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	if (g_strcmp0 (self->name, name) == 0)
		return self;
	for (i = 0; i < self->children->len; i++)
	{
		LrgSdfShape *found = lrg_sdf_shape_find ((LrgSdfShape *) g_ptr_array_index (self->children, i), name);

		if (found != NULL)
			return found;
	}
	return NULL;
}

gchar **
lrg_sdf_shape_get_param_names (LrgSdfShape *self)
{
	GPtrArray   *names;
	const Param *p;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);

	names = g_ptr_array_new ();
	for (p = params[self->type]; p->name != NULL; p++)
		g_ptr_array_add (names, g_strdup (p->name));
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

static gboolean
set_values (LrgSdfShape  *self,
            const gchar  *name,
            const gfloat *values,
            guint         n)
{
	const Param *p = find_param (self, name);
	guint        i;

	if (p == NULL || p->n != n)
		return FALSE;
	for (i = 0; i < n; i++)
	{
		if (!isfinite (values[i]) || values[i] < p->min || values[i] > p->max)
			return FALSE;
		if (p->kind != PARAM_NUMBER && values[i] != floorf (values[i]))
			return FALSE;
	}
	/* a direction of no length has no meaning */
	if (self->type == LRG_SDF_SHAPE_PLANE && n == 3 &&
	    !(values[0] * values[0] + values[1] * values[1] + values[2] * values[2] > 0.0f))
		return FALSE;
	memcpy (self->values + p->at, values, n * sizeof (gfloat));
	return TRUE;
}

gboolean
lrg_sdf_shape_set_param (LrgSdfShape *self,
                         const gchar *name,
                         gfloat       value)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	return set_values (self, name, &value, 1);
}

gfloat
lrg_sdf_shape_get_param (LrgSdfShape *self,
                         const gchar *name)
{
	const Param *p;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), 0.0f);
	g_return_val_if_fail (name != NULL, 0.0f);

	p = find_param (self, name);
	return p != NULL && p->n == 1 ? self->values[p->at] : 0.0f;
}

gboolean
lrg_sdf_shape_set_vector (LrgSdfShape *self,
                          const gchar *name,
                          gfloat       x,
                          gfloat       y,
                          gfloat       z)
{
	gfloat values[3];

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	values[0] = x;
	values[1] = y;
	values[2] = z;
	return set_values (self, name, values, 3);
}

gboolean
lrg_sdf_shape_get_vector (LrgSdfShape *self,
                          const gchar *name,
                          gfloat      *out)
{
	const Param *p;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (name != NULL && out != NULL, FALSE);

	p = find_param (self, name);
	if (p == NULL || p->n != 3)
	{
		out[0] = out[1] = out[2] = 0.0f;
		return FALSE;
	}
	memcpy (out, self->values + p->at, 3 * sizeof (gfloat));
	return TRUE;
}

static gboolean
contains (const LrgSdfShape *self,
          const LrgSdfShape *other)
{
	guint i;

	if (self == other)
		return TRUE;
	for (i = 0; i < self->children->len; i++)
		if (contains ((const LrgSdfShape *) g_ptr_array_index (self->children, i), other))
			return TRUE;
	return FALSE;
}

gboolean
lrg_sdf_shape_add_child (LrgSdfShape *self,
                         LrgSdfShape *child)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (child), FALSE);

	if (!takes_children (self->type) || contains (child, self))
		return FALSE;
	g_ptr_array_add (self->children, g_object_ref (child));
	return TRUE;
}

void
lrg_sdf_shape_remove_child (LrgSdfShape *self,
                            guint        index)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));
	g_return_if_fail (index < self->children->len);

	g_ptr_array_remove_index (self->children, index);
}

guint
lrg_sdf_shape_get_n_children (LrgSdfShape *self)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), 0);

	return self->children->len;
}

LrgSdfShape *
lrg_sdf_shape_get_child (LrgSdfShape *self,
                         guint        index)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);

	return index < self->children->len ? (LrgSdfShape *) g_ptr_array_index (self->children, index) : NULL;
}

void
lrg_sdf_shape_set_location (LrgSdfShape *self,
                            gfloat       x,
                            gfloat       y,
                            gfloat       z)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));

	self->location[0] = x;
	self->location[1] = y;
	self->location[2] = z;
	update_transform (self);
}

void
lrg_sdf_shape_set_rotation (LrgSdfShape *self,
                            gfloat       x,
                            gfloat       y,
                            gfloat       z)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));

	self->rotation[0] = x;
	self->rotation[1] = y;
	self->rotation[2] = z;
	update_transform (self);
}

gboolean
lrg_sdf_shape_set_scale (LrgSdfShape *self,
                         gfloat       x,
                         gfloat       y,
                         gfloat       z)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);

	if (!isfinite (x) || !isfinite (y) || !isfinite (z) || fabsf (x) < TINY || fabsf (y) < TINY || fabsf (z) < TINY)
		return FALSE;
	self->scale[0] = x;
	self->scale[1] = y;
	self->scale[2] = z;
	update_transform (self);
	return TRUE;
}

void
lrg_sdf_shape_get_transform (LrgSdfShape *self,
                             gfloat      *out_location,
                             gfloat      *out_rotation,
                             gfloat      *out_scale)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));

	if (out_location != NULL)
		memcpy (out_location, self->location, sizeof self->location);
	if (out_rotation != NULL)
		memcpy (out_rotation, self->rotation, sizeof self->rotation);
	if (out_scale != NULL)
		memcpy (out_scale, self->scale, sizeof self->scale);
}

void
lrg_sdf_shape_set_color (LrgSdfShape *self,
                         gfloat       r,
                         gfloat       g,
                         gfloat       b,
                         gfloat       a)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));

	self->color[0] = CLAMP (r, 0.0f, 1.0f);
	self->color[1] = CLAMP (g, 0.0f, 1.0f);
	self->color[2] = CLAMP (b, 0.0f, 1.0f);
	self->color[3] = CLAMP (a, 0.0f, 1.0f);
	lrg_mesh_data_color_from_srgb (self->color, self->linear);
	self->has_color = TRUE;
}

void
lrg_sdf_shape_unset_color (LrgSdfShape *self)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));

	self->has_color = FALSE;
}

gboolean
lrg_sdf_shape_get_color (LrgSdfShape *self,
                         gfloat      *out)
{
	gint k;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	for (k = 0; k < 4; k++)
		out[k] = self->has_color ? self->color[k] : 1.0f;
	return self->has_color;
}

void
lrg_sdf_shape_set_material_slot (LrgSdfShape *self,
                                 gint         slot)
{
	g_return_if_fail (LRG_IS_SDF_SHAPE (self));

	self->slot = CLAMP (slot, -1, 65535);
}

gint
lrg_sdf_shape_get_material_slot (LrgSdfShape *self)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), -1);

	return self->slot;
}

/* ==========================================================================
 * Evaluation
 *
 * Every function takes an optional Material that it fills with the colour
 * and slot of the surface nearest to the point.  Colours are handed down
 * the graph, so that every surface has one before they are blended.
 * ========================================================================== */

typedef struct
{
	gfloat color[4];
	gint   slot;
} Material;

/* Evaluates a node.  With @out, @given is what a surface without a material
 * of its own shows: that of the nodes above. */
static gfloat eval (const LrgSdfShape *self,
                    const gfloat      *p,
                    const Material    *given,
                    Material          *out);

/* The box of the children of a deformation, in its own space.  FALSE when
 * they are empty or without end.  A frozen copy has it at hand. */
static gboolean children_extent (const LrgSdfShape *self,
                                 Box               *extent);

static gfloat
length2 (gfloat x,
         gfloat y)
{
	return sqrtf (x * x + y * y);
}

/* Combines @b into @d / @m: union with sign 1, intersection with sign -1. */
static gfloat
blend (gfloat          d,
       gfloat          b,
       gfloat          smooth,
       gfloat          sign,
       Material       *m,
       const Material *mb)
{
	gfloat da = d * sign;
	gfloat db = b * sign;

	if (m != NULL)
	{
		gfloat t = smooth > 0.0f ? CLAMP (0.5f + 0.5f * (da - db) / smooth, 0.0f, 1.0f)
		                         : (db < da ? 1.0f : 0.0f);
		gint   k;

		for (k = 0; k < 4; k++)
			m->color[k] += (mb->color[k] - m->color[k]) * t;
		if (t > 0.5f)
			m->slot = mb->slot;
	}
	return sign * lrg_sdf_smooth_union (da, db, smooth);
}

/* The children as one shape. */
static gfloat
eval_children (const LrgSdfShape *self,
               const gfloat      *p,
               const Material    *given,
               gfloat             smooth,
               Material          *out)
{
	gfloat   d = FLT_MAX;
	Material other;
	guint    i;

	for (i = 0; i < self->children->len; i++)
	{
		const LrgSdfShape *child = (const LrgSdfShape *) g_ptr_array_index (self->children, i);

		if (i == 0)
			d = eval (child, p, given, out);
		else
		{
			gfloat b = eval (child, p, given, out != NULL ? &other : NULL);

			d = blend (d, b, smooth, 1.0f, out, &other);
		}
	}
	return d;
}

static gfloat
eval_subtract (const LrgSdfShape *self,
               const gfloat      *p,
               const Material    *given,
               Material          *out)
{
	gfloat   smooth = self->values[0];
	gfloat   d = FLT_MAX;
	Material other;
	guint    i;

	for (i = 0; i < self->children->len; i++)
	{
		const LrgSdfShape *child = (const LrgSdfShape *) g_ptr_array_index (self->children, i);
		gfloat             b;

		if (i == 0)
		{
			d = eval (child, p, given, out);
			continue;
		}
		/* the cut shows the cutter's material, or that of what is cut */
		b = eval (child, p, out, out != NULL ? &other : NULL);
		d = blend (d, -b, smooth, -1.0f, out, &other);
	}
	return d;
}

static gfloat
eval_intersect (const LrgSdfShape *self,
                const gfloat      *p,
                const Material    *given,
                Material          *out)
{
	gfloat   d = FLT_MAX;
	Material other;
	guint    i;

	for (i = 0; i < self->children->len; i++)
	{
		const LrgSdfShape *child = (const LrgSdfShape *) g_ptr_array_index (self->children, i);

		if (i == 0)
			d = eval (child, p, given, out);
		else
		{
			gfloat b = eval (child, p, given, out != NULL ? &other : NULL);

			d = blend (d, b, self->values[0], -1.0f, out, &other);
		}
	}
	return d;
}

static gfloat
eval_mirror (const LrgSdfShape *self,
             const gfloat      *p,
             const Material    *given,
             Material          *out)
{
	gint     axis = (gint) self->values[0];
	Material other;
	gfloat   q[3];
	gfloat   d;
	gfloat   b;

	memcpy (q, p, sizeof q);
	q[axis] = 2.0f * self->values[1] - p[axis];
	d = eval_children (self, p, given, 0.0f, out);
	b = eval_children (self, q, given, 0.0f, out != NULL ? &other : NULL);
	return blend (d, b, self->values[2], 1.0f, out, &other);
}

/* Largest distance of a box from the line along @axis. */
static gfloat
box_reach (const Box *box,
           gint       axis)
{
	gfloat sum = 0.0f;
	gint   k;

	for (k = 0; k < 3; k++)
	{
		gfloat reach = MAX (fabsf (box->min[k]), fabsf (box->max[k]));

		if (k != axis)
			sum += reach * reach;
	}
	return sqrtf (sum);
}

static gfloat
eval_twist (const LrgSdfShape *self,
            const gfloat      *p,
            const Material    *given,
            Material          *out)
{
	gint   axis = (gint) self->values[0];
	gint   b = (axis + 1) % 3;
	gint   c = (axis + 2) % 3;
	gfloat rate = self->values[1];
	gfloat s = sinf (-rate * p[axis]);
	gfloat co = cosf (-rate * p[axis]);
	gfloat away = length2 (p[b], p[c]);
	gfloat r = rate * away;
	gfloat q[3];
	gfloat d;
	Box    extent;

	q[axis] = p[axis];
	q[b] = co * p[b] - s * p[c];
	q[c] = s * p[b] + co * p[c];
	d = eval_children (self, q, given, 0.0f, out) / sqrtf (1.0f + r * r);
	/* Far from the axis that is much too small, and a blend or a shell would
	 * find a surface there.  The distance to the cylinder that the children
	 * turn in is never too large. */
	if (d > 0.0f && rate != 0.0f && children_extent (self, &extent))
	{
		gfloat side = MAX (away - box_reach (&extent, axis), 0.0f);
		gfloat end = MAX (MAX (extent.min[axis] - p[axis], p[axis] - extent.max[axis]), 0.0f);

		d = MAX (d, length2 (side, end));
	}
	return d;
}

static gfloat
taper_scale (const LrgSdfShape *self,
             gfloat             at)
{
	gfloat from = self->values[1];
	gfloat to = self->values[2];
	gfloat t = to != from ? (at - from) / (to - from) : (at < from ? 0.0f : 1.0f);

	return self->values[3] + (self->values[4] - self->values[3]) * CLAMP (t, 0.0f, 1.0f);
}

static gfloat
eval_taper (const LrgSdfShape *self,
            const gfloat      *p,
            const Material    *given,
            Material          *out)
{
	gint   axis = (gint) self->values[0];
	gfloat s = taper_scale (self, p[axis]);
	gfloat q[3];
	gint   k;

	for (k = 0; k < 3; k++)
		q[k] = k == axis ? p[k] : p[k] / s;
	return eval_children (self, q, given, 0.0f, out) * MIN (s, 1.0f);
}

/* The bend of a node, with the bent part from lo to hi around the anchor
 * that stays in place, and always toward +b. */
typedef struct
{
	gint     a;
	gint     b;
	gint     c;
	gfloat   sign;
	gfloat   radius;
	gfloat   anchor;
	gboolean limited;
	gfloat   lo;
	gfloat   hi;
} Bend;

static gboolean
get_bend (const LrgSdfShape *self,
          Bend              *bend)
{
	gfloat angle = self->values[2];

	bend->a = (gint) self->values[0];
	bend->b = (gint) self->values[1];
	if (bend->b == bend->a)
		bend->b = (bend->a + 1) % 3;
	bend->c = 3 - bend->a - bend->b;
	bend->sign = angle < 0.0f ? -1.0f : 1.0f;
	bend->limited = self->values[3] != self->values[4];
	bend->lo = MIN (self->values[3], self->values[4]);
	bend->hi = MAX (self->values[3], self->values[4]);
	bend->anchor = bend->limited ? CLAMP (0.0f, bend->lo, bend->hi) : 0.0f;
	bend->lo -= bend->anchor;
	bend->hi -= bend->anchor;
	if (fabsf (angle) < 1e-5f)
		return FALSE;
	bend->radius = 1.0f / fabsf (angle);
	return TRUE;
}

typedef struct
{
	gfloat   d;
	Material material;
} Nearest;

static void
bend_candidate (const LrgSdfShape *self,
                const Bend        *bend,
                const gfloat      *p,
                const Material    *given,
                gfloat             a,
                gfloat             b,
                gfloat             divide,
                gfloat             least,
                gfloat             add,
                Nearest           *nearest)
{
	Material material;
	gfloat   q[3];
	gfloat   d;

	q[bend->a] = a + bend->anchor;
	q[bend->b] = b * bend->sign;
	q[bend->c] = p[bend->c];
	d = eval_children (self, q, given, 0.0f, given != NULL ? &material : NULL) / divide;
	if (d > 0.0f)
		d = MAX (d, least);
	if (add > 0.0f)
		d = MAX (d, 0.0f) + add;
	if (d < nearest->d)
	{
		nearest->d = d;
		if (given != NULL)
			nearest->material = material;
	}
}

static gfloat
eval_bend (const LrgSdfShape *self,
           const gfloat      *p,
           const Material    *given,
           Material          *out)
{
	Bend     bend;
	Nearest  nearest;
	gfloat   pa;
	gfloat   pb;
	gfloat   r;
	gfloat   theta;
	gfloat   divide;
	gfloat   radius;
	gfloat   least = 0.0f;
	gboolean inside = FALSE;
	Box      extent;
	gint     i;

	if (!get_bend (self, &bend))
		return eval_children (self, p, given, 0.0f, out);
	radius = bend.radius;
	pa = p[bend.a] - bend.anchor;
	pb = p[bend.b] * bend.sign;
	r = length2 (radius - pb, pa);
	theta = atan2f (pa, radius - pb);
	/* near the centre a small step is a long way along the shape */
	divide = r < radius ? radius / MAX (r, 1e-3f * radius) : 1.0f;
	/* at the centre that alone is near 0, as if there were a surface: but the
	 * children do not come closer to it than their box */
	if (r < radius && children_extent (self, &extent))
		least = radius - r - (bend.sign > 0.0f ? extent.max[bend.b] : -extent.min[bend.b]);
	nearest.d = FLT_MAX;
	if (given != NULL)
		nearest.material = *given;
	for (i = -1; i <= 1; i++)
	{
		gfloat a = (theta + (gfloat) i * 2.0f * (gfloat) G_PI) * radius;

		if (bend.limited)
		{
			if (a < bend.lo || a > bend.hi)
				continue;
		}
		else if (i != 0 && (i > 0) == (theta > 0.0f))
			continue;   /* only the way round the other side */
		inside = TRUE;
		bend_candidate (self, &bend, p, given, a, radius - r, divide, least, 0.0f, &nearest);
	}
	if (bend.limited)
	{
		gfloat a[2];
		gfloat b[2];

		/* the straight ends */
		for (i = 0; i < 2; i++)
		{
			gfloat end = i == 0 ? bend.lo : bend.hi;
			gfloat s = sinf (end / radius);
			gfloat c = cosf (end / radius);
			gfloat x = pb - (radius - radius * c);
			gfloat y = pa - radius * s;

			a[i] = x * s + y * c;
			b[i] = x * c - y * s;
			if (i == 0 ? a[i] <= 0.0f : a[i] >= 0.0f)
			{
				inside = TRUE;
				bend_candidate (self, &bend, p, given, end + a[i], b[i], 1.0f, 0.0f, 0.0f, &nearest);
			}
		}
		for (i = 0; i < 2 && !inside; i++)
			bend_candidate (self, &bend, p, given, i == 0 ? bend.lo : bend.hi, b[i], 1.0f, 0.0f,
			                fabsf (a[i]) + 1e-6f, &nearest);
	}
	if (out != NULL)
		*out = nearest.material;
	return nearest.d;
}

static gfloat
eval_displace (const LrgSdfShape *self,
               const gfloat      *p,
               const Material    *given,
               Material          *out)
{
	gfloat f = self->values[1];

	return eval_children (self, p, given, 0.0f, out) -
	       self->values[0] * lrg_noise_fbm3 (p[0] * f, p[1] * f, p[2] * f, (gint) self->values[2],
	                                         2.0f, 0.5f, 0.0f, (guint32) self->values[3]);
}

/* A cylinder or truncated cone along Y. */
static gfloat
capped_cone (const gfloat *p,
             gfloat        r1,
             gfloat        r2,
             gfloat        height,
             gfloat        round)
{
	gfloat h = height * 0.5f;
	gfloat qx = length2 (p[0], p[2]);
	gfloat qy = p[1];
	gfloat cax;
	gfloat cay;
	gfloat cbx;
	gfloat cby;
	gfloat t;
	gfloat k1x;
	gfloat k1y;
	gfloat k2x;
	gfloat k2y;
	gfloat s;

	/* the outer size stays, as with a round box */
	round = CLAMP (round, 0.0f, MIN (h, MAX (r1, r2)));
	h -= round;
	r1 = MAX (r1 - round, 0.0f);
	r2 = MAX (r2 - round, 0.0f);
	k1x = r2;
	k1y = h;
	k2x = r2 - r1;
	k2y = 2.0f * h;
	cax = qx - MIN (qx, qy < 0.0f ? r1 : r2);
	cay = fabsf (qy) - h;
	t = k2x * k2x + k2y * k2y;
	t = t > 0.0f ? CLAMP (((k1x - qx) * k2x + (k1y - qy) * k2y) / t, 0.0f, 1.0f) : 0.0f;
	cbx = qx - k1x + k2x * t;
	cby = qy - k1y + k2y * t;
	s = cbx < 0.0f && cay < 0.0f ? -1.0f : 1.0f;
	return s * sqrtf (MIN (cax * cax + cay * cay, cbx * cbx + cby * cby)) - round;
}

static gfloat
round_cone (const gfloat *p,
            const gfloat *values)
{
	gfloat axis[3];
	gfloat rel[3];
	gfloat q[3];
	gfloat h = 0.0f;
	gfloat along = 0.0f;
	gfloat across = 0.0f;
	gint   k;

	for (k = 0; k < 3; k++)
	{
		axis[k] = values[3 + k] - values[k];
		rel[k] = p[k] - values[k];
		h += axis[k] * axis[k];
	}
	h = sqrtf (h);
	for (k = 0; k < 3; k++)
		along += h > 0.0f ? rel[k] * axis[k] / h : 0.0f;
	for (k = 0; k < 3; k++)
	{
		gfloat side = rel[k] - (h > 0.0f ? axis[k] / h * along : 0.0f);

		across += side * side;
	}
	q[0] = sqrtf (across);
	q[1] = along;
	q[2] = 0.0f;
	return lrg_sdf3_round_cone (q, values[6], values[7], h);
}

static gfloat
eval_mesh (const LrgSdfShape *self,
           const gfloat      *p,
           const Material    *given,
           Material          *out)
{
	if (out != NULL)
	{
		LrgMeshSurface    *surface = lrg_mesh_field_get_surface (self->field);
		const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (surface);
		LrgMeshPoint       point;

		if (lrg_mesh_surface_closest_point (surface, p, G_MAXFLOAT, &point))
		{
			guint slot = 0;

			if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
				lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, point.triangle,
				                           point.u, point.v, out->color);
			if (lrg_mesh_data_get_submesh (mesh, lrg_mesh_data_get_triangle_submesh (mesh, point.triangle),
			                               NULL, &slot, NULL, NULL) && slot > 0)
				out->slot = (gint) slot;
		}
	}
	return lrg_mesh_field_distance (self->field, p);
}

static gfloat
eval_primitive (const LrgSdfShape *self,
                const gfloat      *p,
                const Material    *given,
                Material          *out)
{
	const gfloat *v = self->values;
	gfloat        half[3];
	gfloat        length;

	switch (self->type)
	{
	case LRG_SDF_SHAPE_SPHERE:
		return lrg_sdf3_sphere (p, v[0]);
	case LRG_SDF_SHAPE_ELLIPSOID:
		return lrg_sdf3_ellipsoid (p, v);
	case LRG_SDF_SHAPE_BOX:
		half[0] = v[0] * 0.5f;
		half[1] = v[1] * 0.5f;
		half[2] = v[2] * 0.5f;
		return lrg_sdf3_round_box (p, half, v[3]);
	case LRG_SDF_SHAPE_CAPSULE:
		return lrg_sdf3_capsule (p, v, v + 3, v[6]);
	case LRG_SDF_SHAPE_ROUND_CONE:
		return round_cone (p, v);
	case LRG_SDF_SHAPE_CYLINDER:
		return capped_cone (p, v[0], v[0], v[1], MIN (v[2], v[0]));
	case LRG_SDF_SHAPE_CONE:
		return capped_cone (p, v[0], v[1], v[2], v[3]);
	case LRG_SDF_SHAPE_TORUS:
		return lrg_sdf3_torus (p, v);
	case LRG_SDF_SHAPE_PLANE:
		length = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		return (p[0] * v[0] + p[1] * v[1] + p[2] * v[2]) / length - v[3];
	case LRG_SDF_SHAPE_MESH:
		return eval_mesh (self, p, given, out);
	case LRG_SDF_SHAPE_FUNCTION:
		return self->func (p, self->func_data);
	default:
		return FLT_MAX;
	}
}

static gfloat
eval (const LrgSdfShape *self,
      const gfloat      *p,
      const Material    *given,
      Material          *out)
{
	Material own;
	gfloat   q[3];
	gfloat   d;

	if (out == NULL)
		given = NULL;
	else
	{
		own = *given;
		if (self->has_color)
			memcpy (own.color, self->linear, sizeof own.color);
		if (self->slot >= 0)
			own.slot = self->slot;
		given = &own;
		*out = own;
	}
	if (self->placed)
	{
		lrg_math3d_transform_point (self->inverse, p, q);
		p = q;
	}
	switch (self->type)
	{
	case LRG_SDF_SHAPE_UNION:
		d = eval_children (self, p, given, self->values[0], out);
		break;
	case LRG_SDF_SHAPE_SUBTRACT:
		d = eval_subtract (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_INTERSECT:
		d = eval_intersect (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_ROUND:
		d = eval_children (self, p, given, 0.0f, out) - self->values[0];
		break;
	case LRG_SDF_SHAPE_SHELL:
		d = lrg_sdf_onion (eval_children (self, p, given, 0.0f, out), 0.5f * self->values[0]);
		break;
	case LRG_SDF_SHAPE_MIRROR:
		d = eval_mirror (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_TWIST:
		d = eval_twist (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_BEND:
		d = eval_bend (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_TAPER:
		d = eval_taper (self, p, given, out);
		break;
	case LRG_SDF_SHAPE_DISPLACE:
		d = eval_displace (self, p, given, out);
		break;
	default:
		d = eval_primitive (self, p, given, out);
		break;
	}
	return d * self->smallest;
}

gfloat
_lrg_sdf_shape_eval (const LrgSdfShape *self,
                     const gfloat      *p)
{
	return eval (self, p, NULL, NULL);
}

guint
_lrg_sdf_shape_eval_material (const LrgSdfShape *self,
                              const gfloat      *p,
                              gfloat            *color)
{
	Material given;
	Material material;

	memcpy (given.color, color, sizeof given.color);
	given.slot = 0;
	eval (self, p, &given, &material);
	memcpy (color, material.color, sizeof material.color);
	return (guint) MAX (material.slot, 0);
}

gboolean
_lrg_sdf_shape_has_material (const LrgSdfShape *self)
{
	guint i;

	if (self->has_color || self->slot > 0)
		return TRUE;
	if (self->field != NULL)
	{
		const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (lrg_mesh_field_get_surface (self->field));

		if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR) ||
		    lrg_mesh_data_get_n_material_slots (mesh) > 1)
			return TRUE;
	}
	for (i = 0; i < self->children->len; i++)
		if (_lrg_sdf_shape_has_material ((const LrgSdfShape *) g_ptr_array_index (self->children, i)))
			return TRUE;
	return FALSE;
}

gboolean
_lrg_sdf_shape_is_thread_safe (const LrgSdfShape *self)
{
	guint i;

	if (self->type == LRG_SDF_SHAPE_FUNCTION)
		return FALSE;
	for (i = 0; i < self->children->len; i++)
		if (!_lrg_sdf_shape_is_thread_safe ((const LrgSdfShape *) g_ptr_array_index (self->children, i)))
			return FALSE;
	return TRUE;
}

gfloat
lrg_sdf_shape_distance (LrgSdfShape  *self,
                        const gfloat *point)
{
	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), G_MAXFLOAT);
	g_return_val_if_fail (point != NULL, G_MAXFLOAT);

	return eval (self, point, NULL, NULL);
}

/* ==========================================================================
 * Bounds
 * ========================================================================== */

static const Box empty_box = { { FLT_MAX, FLT_MAX, FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } };

static gboolean
box_is_empty (const Box *box)
{
	return box->min[0] > box->max[0] || box->min[1] > box->max[1] || box->min[2] > box->max[2];
}

static void
box_add (Box          *box,
         const gfloat *p)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		box->min[k] = MIN (box->min[k], p[k]);
		box->max[k] = MAX (box->max[k], p[k]);
	}
}

static void
box_grow (Box    *box,
          gfloat  by)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		box->min[k] -= by;
		box->max[k] += by;
	}
}

static void
box_transform (Box          *box,
               const gfloat *matrix)
{
	Box  out = empty_box;
	gint i;
	gint k;

	for (i = 0; i < 8; i++)
	{
		gfloat p[3];
		gfloat q[3];

		for (k = 0; k < 3; k++)
			p[k] = (i >> k) & 1 ? box->max[k] : box->min[k];
		lrg_math3d_transform_point (matrix, p, q);
		box_add (&out, q);
	}
	*box = out;
}

static gboolean get_box (const LrgSdfShape *self,
                         gfloat             within,
                         Box               *box);

/* The union of the children's boxes.  FALSE: without end. */
static gboolean
children_box (const LrgSdfShape *self,
              gfloat             within,
              Box               *box)
{
	guint i;

	*box = empty_box;
	for (i = 0; i < self->children->len; i++)
	{
		Box child;

		if (!get_box ((const LrgSdfShape *) g_ptr_array_index (self->children, i), within, &child))
			return FALSE;
		if (!box_is_empty (&child))
		{
			box_add (box, child.min);
			box_add (box, child.max);
		}
	}
	return TRUE;
}

static void
bend_box (const LrgSdfShape *self,
          Box               *box)
{
	Bend   bend;
	Box    out = empty_box;
	gfloat lo;
	gfloat hi;
	gfloat step;
	gfloat reach;
	gint   i;
	gint   j;

	if (!get_bend (self, &bend))
		return;
	lo = box->min[bend.a] - bend.anchor;
	hi = box->max[bend.a] - bend.anchor;
	step = (hi - lo) / BEND_SAMPLES;
	reach = bend.radius + MAX (fabsf (box->min[bend.b]), fabsf (box->max[bend.b]));
	for (i = 0; i <= BEND_SAMPLES; i++)
		for (j = 0; j < 2; j++)
		{
			gfloat a = lo + step * (gfloat) i;
			gfloat b = (j == 0 ? box->min[bend.b] : box->max[bend.b]) * bend.sign;
			gfloat bent = bend.limited ? CLAMP (a, bend.lo, bend.hi) : a;
			gfloat s = sinf (bent / bend.radius);
			gfloat c = cosf (bent / bend.radius);
			gfloat q[3];

			q[bend.a] = (bend.radius - b) * s + (a - bent) * c + bend.anchor;
			q[bend.b] = (bend.radius - (bend.radius - b) * c + (a - bent) * s) * bend.sign;
			q[bend.c] = box->min[bend.c];
			box_add (&out, q);
			q[bend.c] = box->max[bend.c];
			box_add (&out, q);
		}
	/* between two samples the arc bulges this much, and an end of the bent
	 * part between them may stick out as far */
	step /= bend.radius;
	box_grow (&out, reach * MIN (step * step * 0.5f, 2.0f));
	*box = out;
}

/* What a twist can reach: the box turned round the axis. */
static void
twist_box (const LrgSdfShape *self,
           Box               *box)
{
	gint   axis = (gint) self->values[0];
	gfloat reach = box_reach (box, axis);
	gint   k;

	for (k = 0; k < 3; k++)
		if (k != axis)
		{
			box->min[k] = -reach;
			box->max[k] = reach;
		}
}

/* The children of a bend within the distance @within, bent. */
static gboolean
bent_children_box (const LrgSdfShape *self,
                   gfloat             within,
                   Box               *box)
{
	Bend     bend;
	Box      extent;
	Box      wide;
	gfloat   inner;
	gfloat   centre;
	gboolean known = children_extent (self, &extent);

	if (!children_box (self, within, box))
		return FALSE;
	if (!get_bend (self, &bend))
		return TRUE;
	if (!box_is_empty (box))
		bend_box (self, box);
	if (!(within > 0.0f))
		return TRUE;

	/* toward the centre of the circle distances shrink: more of the children
	 * is within reach, but only inside the circle */
	inner = 1e-3f * bend.radius;
	if (known)
		inner = MAX (inner, bend.radius - within -
		                    (bend.sign > 0.0f ? extent.max[bend.b] : -extent.min[bend.b]));
	if (inner >= bend.radius)
		return TRUE;
	if (!children_box (self, within * bend.radius / inner, &wide))
		return FALSE;
	if (box_is_empty (&wide))
		return TRUE;
	bend_box (self, &wide);
	centre = bend.radius * bend.sign;
	wide.min[bend.a] = MAX (wide.min[bend.a], bend.anchor - bend.radius);
	wide.max[bend.a] = MIN (wide.max[bend.a], bend.anchor + bend.radius);
	wide.min[bend.b] = MAX (wide.min[bend.b], centre - bend.radius);
	wide.max[bend.b] = MIN (wide.max[bend.b], centre + bend.radius);
	if (!box_is_empty (&wide))
	{
		box_add (box, wide.min);
		box_add (box, wide.max);
	}
	return TRUE;
}

/* The box of all points whose distance, as eval() gives it, is at most
 * @within: 0 for the shape itself, more below a node that grows it.  Uneven
 * scale and deformations give distances that are too small, so growing the
 * finished box by the same amount would cut the shape off. */
static gboolean
get_box (const LrgSdfShape *self,
         gfloat             within,
         Box               *box)
{
	const gfloat *v = self->values;
	Box           other;
	gfloat        r;
	gint          axis = 0;
	guint         i;
	gint          k;
	gboolean      bounded = TRUE;

	*box = empty_box;
	within /= self->smallest;
	switch (self->type)
	{
	case LRG_SDF_SHAPE_SPHERE:
		for (k = 0; k < 3; k++)
		{
			box->max[k] = v[0] + within;
			box->min[k] = -box->max[k];
		}
		break;
	case LRG_SDF_SHAPE_ELLIPSOID:
		/* the estimate is at least the smallest radius times the excess */
		r = 1.0f + MAX (within, 0.0f) / MIN (v[0], MIN (v[1], v[2]));
		for (k = 0; k < 3; k++)
		{
			box->max[k] = v[k] * r;
			box->min[k] = -box->max[k];
		}
		break;
	case LRG_SDF_SHAPE_BOX:
		for (k = 0; k < 3; k++)
		{
			box->max[k] = v[k] * 0.5f + within;
			box->min[k] = -box->max[k];
		}
		break;
	case LRG_SDF_SHAPE_CAPSULE:
	case LRG_SDF_SHAPE_ROUND_CONE:
		r = (self->type == LRG_SDF_SHAPE_CAPSULE ? v[6] : v[7]) + within;
		for (k = 0; k < 3; k++)
		{
			box->min[k] = MIN (v[k] - v[6] - within, v[3 + k] - r);
			box->max[k] = MAX (v[k] + v[6] + within, v[3 + k] + r);
		}
		break;
	case LRG_SDF_SHAPE_CYLINDER:
	case LRG_SDF_SHAPE_CONE:
		r = self->type == LRG_SDF_SHAPE_CONE ? MAX (v[0], v[1]) : v[0];
		box->max[0] = box->max[2] = r + within;
		box->max[1] = 0.5f * (self->type == LRG_SDF_SHAPE_CONE ? v[2] : v[1]) + within;
		for (k = 0; k < 3; k++)
			box->min[k] = -box->max[k];
		break;
	case LRG_SDF_SHAPE_TORUS:
		box->max[0] = box->max[2] = v[0] + v[1] + within;
		box->max[1] = v[1] + within;
		for (k = 0; k < 3; k++)
			box->min[k] = -box->max[k];
		break;
	case LRG_SDF_SHAPE_PLANE:
		return FALSE;
	case LRG_SDF_SHAPE_MESH:
		lrg_mesh_data_get_bounds (lrg_mesh_surface_get_mesh (lrg_mesh_field_get_surface (self->field)),
		                          box->min, box->max);
		box_grow (box, MAX (within, 0.0f));
		break;
	case LRG_SDF_SHAPE_FUNCTION:
		memcpy (box->min, self->func_min, sizeof box->min);
		memcpy (box->max, self->func_max, sizeof box->max);
		box_grow (box, MAX (within, 0.0f));
		break;
	case LRG_SDF_SHAPE_UNION:
		/* every blend adds at most a quarter of its width */
		if (self->children->len > 1)
			within += 0.25f * v[0] * (gfloat) (self->children->len - 1);
		bounded = children_box (self, within, box);
		break;
	case LRG_SDF_SHAPE_SUBTRACT:
		if (self->children->len > 0)
			bounded = get_box ((const LrgSdfShape *) g_ptr_array_index (self->children, 0), within, box);
		break;
	case LRG_SDF_SHAPE_INTERSECT:
		bounded = self->children->len == 0;
		for (i = 0; i < self->children->len; i++)
		{
			if (!get_box ((const LrgSdfShape *) g_ptr_array_index (self->children, i), within, &other))
				continue;
			for (k = 0; k < 3; k++)
			{
				box->min[k] = bounded ? MAX (box->min[k], other.min[k]) : other.min[k];
				box->max[k] = bounded ? MIN (box->max[k], other.max[k]) : other.max[k];
			}
			bounded = TRUE;
		}
		break;
	case LRG_SDF_SHAPE_ROUND:
		bounded = children_box (self, within + v[0], box);
		break;
	case LRG_SDF_SHAPE_SHELL:
		bounded = children_box (self, within + 0.5f * v[0], box);
		break;
	case LRG_SDF_SHAPE_DISPLACE:
		bounded = children_box (self, within + fabsf (v[0]), box);
		break;
	case LRG_SDF_SHAPE_MIRROR:
		bounded = children_box (self, within + 0.25f * v[2], box);
		if (!bounded || box_is_empty (box))
			break;
		axis = (gint) v[0];
		other = *box;
		other.min[axis] = 2.0f * v[1] - box->max[axis];
		other.max[axis] = 2.0f * v[1] - box->min[axis];
		box_add (box, other.min);
		box_add (box, other.max);
		break;
	case LRG_SDF_SHAPE_TWIST:
		if (within > 0.0f && children_extent (self, box))
		{
			/* eval_twist() is never below the distance to this */
			twist_box (self, box);
			box_grow (box, within);
			break;
		}
		bounded = children_box (self, within, box);
		if (bounded && !box_is_empty (box))
			twist_box (self, box);
		break;
	case LRG_SDF_SHAPE_TAPER:
		r = MIN (MIN (v[3], v[4]), 1.0f);
		bounded = children_box (self, within > 0.0f ? within / r : within, box);
		if (!bounded || box_is_empty (box))
			break;
		axis = (gint) v[0];
		for (k = 0; k < 3; k++)
			if (k != axis)
			{
				gfloat s1 = taper_scale (self, box->min[axis]);
				gfloat s2 = taper_scale (self, box->max[axis]);

				box->min[k] *= box->min[k] < 0.0f ? MAX (s1, s2) : MIN (s1, s2);
				box->max[k] *= box->max[k] > 0.0f ? MAX (s1, s2) : MIN (s1, s2);
			}
		break;
	case LRG_SDF_SHAPE_BEND:
		bounded = bent_children_box (self, within, box);
		break;
	default:
		break;
	}
	if (!bounded)
		return FALSE;
	if (box_is_empty (box))
	{
		*box = empty_box;
		return TRUE;
	}
	if (self->placed)
	{
		gfloat matrix[16];

		lrg_math3d_compose (self->location, self->rotation, self->scale, matrix);
		box_transform (box, matrix);
	}
	return TRUE;
}

static gboolean
children_extent (const LrgSdfShape *self,
                 Box               *extent)
{
	if (self->frozen)
	{
		*extent = self->extent;
		return self->has_extent;
	}
	return children_box (self, 0.0f, extent) && !box_is_empty (extent);
}

LrgSdfShape *
_lrg_sdf_shape_freeze (const LrgSdfShape *self)
{
	LrgSdfShape *copy = new_of_type (self->type);
	guint        i;

	memcpy (copy->values, self->values, sizeof copy->values);
	memcpy (copy->location, self->location, sizeof copy->location);
	memcpy (copy->rotation, self->rotation, sizeof copy->rotation);
	memcpy (copy->scale, self->scale, sizeof copy->scale);
	update_transform (copy);
	copy->has_color = self->has_color;
	memcpy (copy->color, self->color, sizeof copy->color);
	memcpy (copy->linear, self->linear, sizeof copy->linear);
	copy->slot = self->slot;
	if (self->field != NULL)
		copy->field = (LrgMeshField *) g_object_ref (self->field);
	/* the data stays with the original, which outlives the copy */
	copy->func = self->func;
	copy->func_data = self->func_data;
	memcpy (copy->func_min, self->func_min, sizeof copy->func_min);
	memcpy (copy->func_max, self->func_max, sizeof copy->func_max);
	for (i = 0; i < self->children->len; i++)
		g_ptr_array_add (copy->children,
		                 _lrg_sdf_shape_freeze ((const LrgSdfShape *) g_ptr_array_index (self->children, i)));
	if (self->type == LRG_SDF_SHAPE_TWIST || self->type == LRG_SDF_SHAPE_BEND)
		copy->has_extent = children_extent (copy, &copy->extent);
	copy->frozen = TRUE;
	return copy;
}

gboolean
lrg_sdf_shape_get_bounds (LrgSdfShape *self,
                          gfloat      *out_min,
                          gfloat      *out_max)
{
	Box      box;
	gboolean bounded;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	bounded = get_box (self, 0.0f, &box);
	if (!bounded || box_is_empty (&box))
		memset (&box, 0, sizeof box);
	memcpy (out_min, box.min, sizeof box.min);
	memcpy (out_max, box.max, sizeof box.max);
	return bounded;
}

/* ==========================================================================
 * Space skipping
 * ========================================================================== */

/* How many times too large the distance may be in @region (of the parent);
 * infinity when there is no limit. */
static gdouble
too_large (const LrgSdfShape *self,
           Box                region)
{
	const gfloat *v = self->values;
	gdouble       own = 1.0;      /* factor of this node */
	gdouble       add = 0.0;
	gdouble       most = 1.0;
	gdouble       reach;
	Bend          bend;
	Box           mirrored;
	gint          axis;
	gint          k;
	guint         i;

	if (self->placed)
		box_transform (&region, self->inverse);
	switch (self->type)
	{
	case LRG_SDF_SHAPE_ELLIPSOID:
		return 1.5 * MAX (v[0], MAX (v[1], v[2])) / MIN (v[0], MIN (v[1], v[2]));
	case LRG_SDF_SHAPE_FUNCTION:
		return INFINITY;
	case LRG_SDF_SHAPE_MIRROR:
		axis = (gint) v[0];
		mirrored = region;
		mirrored.min[axis] = 2.0f * v[1] - region.max[axis];
		mirrored.max[axis] = 2.0f * v[1] - region.min[axis];
		box_add (&region, mirrored.min);
		box_add (&region, mirrored.max);
		break;
	case LRG_SDF_SHAPE_TWIST:
		axis = (gint) v[0];
		reach = box_reach (&region, axis);
		own = sqrt (1.0 + v[1] * reach * v[1] * reach);
		for (k = 0; k < 3; k++)
			if (k != axis)
			{
				region.min[k] = (gfloat) -reach;
				region.max[k] = (gfloat) reach;
			}
		break;
	case LRG_SDF_SHAPE_TAPER:
		axis = (gint) v[0];
		reach = box_reach (&region, axis) / MIN (v[3], v[4]);
		if (v[3] != v[4])
			own = v[1] != v[2] ? (1.0 + reach * fabs ((v[4] - v[3]) / (v[2] - v[1]))) *
			                     MAX (v[3], v[4]) / MIN (v[3], v[4])
			                   : INFINITY;
		for (k = 0; k < 3; k++)
			if (k != axis)
			{
				region.min[k] = (gfloat) -reach;
				region.max[k] = (gfloat) reach;
			}
		break;
	case LRG_SDF_SHAPE_BEND:
		if (get_bend (self, &bend))
		{
			gdouble centre[2];
			gdouble nearest = 0.0;
			gdouble farthest = 0.0;

			centre[0] = bend.anchor;
			centre[1] = bend.radius * bend.sign;
			for (i = 0; i < 2; i++)
			{
				gint    at = i == 0 ? bend.a : bend.b;
				gdouble lo = region.min[at] - centre[i];
				gdouble hi = region.max[at] - centre[i];
				gdouble closest = lo > 0.0 ? lo : hi < 0.0 ? hi : 0.0;
				gdouble away = MAX (fabs (lo), fabs (hi));

				nearest += closest * closest;
				farthest += away * away;
			}
			nearest = sqrt (nearest);
			farthest = sqrt (farthest) + G_PI * bend.radius;
			if (nearest <= 0.0)
				return INFINITY;
			own = MAX (1.0, bend.radius / nearest);
			region.min[bend.a] = (gfloat) (bend.anchor - farthest);
			region.max[bend.a] = (gfloat) (bend.anchor + farthest);
			region.min[bend.b] = (gfloat) -farthest;
			region.max[bend.b] = (gfloat) farthest;
		}
		break;
	case LRG_SDF_SHAPE_DISPLACE:
		add = fabs (v[0]) * v[1] * NOISE_SLOPE * v[2];
		break;
	default:
		break;
	}
	for (i = 0; i < self->children->len; i++)
		most = MAX (most, too_large ((const LrgSdfShape *) g_ptr_array_index (self->children, i), region));
	return own * most + add;
}

gdouble
_lrg_sdf_shape_get_lipschitz (const LrgSdfShape *self,
                              const gfloat      *min,
                              const gfloat      *max)
{
	Box     region;
	gdouble most;

	memcpy (region.min, min, sizeof region.min);
	memcpy (region.max, max, sizeof region.max);
	most = 1.05 * too_large (self, region);
	return most <= MAX_LIPSCHITZ ? most : 0.0;
}

/* Adds the parts of @cell that may contain some of the shape to @found. */
static void
find_shape (const LrgSdfShape *self,
            const Box         *cell,
            gint               depth,
            gdouble            slope,
            Box               *found)
{
	gfloat  middle[3];
	gdouble reach = 0.0;
	gdouble d;
	guint   i;
	gint    k;

	for (k = 0; k < 3; k++)
		if (cell->min[k] < found->min[k] || cell->max[k] > found->max[k])
			break;
	if (k == 3)
		return;
	for (k = 0; k < 3; k++)
	{
		gdouble half = 0.5 * ((gdouble) cell->max[k] - cell->min[k]);

		middle[k] = 0.5f * (cell->min[k] + cell->max[k]);
		reach += half * half;
	}
	reach = 1.001 * slope * sqrt (reach);
	d = eval (self, middle, NULL, NULL);
	if (d > reach)
		return;
	if (depth == 0 || d < -reach)
	{
		box_add (found, cell->min);
		box_add (found, cell->max);
		return;
	}
	for (i = 0; i < 8; i++)
	{
		Box part;

		for (k = 0; k < 3; k++)
		{
			part.min[k] = (i >> k) & 1 ? middle[k] : cell->min[k];
			part.max[k] = (i >> k) & 1 ? cell->max[k] : middle[k];
		}
		find_shape (self, &part, depth - 1, slope, found);
	}
}

void
_lrg_sdf_shape_tighten_bounds (const LrgSdfShape *self,
                               gfloat            *min,
                               gfloat            *max)
{
	gint pass;

	for (pass = 0; pass < TIGHTEN_PASSES; pass++)
	{
		gdouble slope = _lrg_sdf_shape_get_lipschitz (self, min, max);
		gfloat  before = 0.0f;
		gfloat  after = 0.0f;
		Box     box;
		Box     found = empty_box;
		gint    k;

		if (!(slope > 0.0))
			return;
		memcpy (box.min, min, sizeof box.min);
		memcpy (box.max, max, sizeof box.max);
		find_shape (self, &box, TIGHTEN_DEPTH, slope, &found);
		if (box_is_empty (&found))
			return;
		for (k = 0; k < 3; k++)
		{
			before = MAX (before, max[k] - min[k]);
			after = MAX (after, found.max[k] - found.min[k]);
			min[k] = found.min[k];
			max[k] = found.max[k];
		}
		if (after > 0.9f * before)
			return;
	}
}

LrgMeshData *
lrg_sdf_shape_to_mesh (LrgSdfShape  *self,
                       guint         resolution,
                       GError      **error)
{
	g_autoptr(LrgSdfMesher) mesher = NULL;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	mesher = lrg_sdf_mesher_new ();
	lrg_sdf_mesher_set_resolution (mesher, resolution);
	lrg_sdf_mesher_set_threads (mesher, 0);
	return lrg_sdf_mesher_build_shape (mesher, self, error);
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

static const gchar *const axis_names[3] = { "x", "y", "z" };

static LrgSdfShape *read_shape (TerrainReader *rd,
                                YamlNode      *node,
                                const gchar   *path,
                                guint          depth);

static gboolean
read_param (LrgSdfShape   *self,
            const Param   *param,
            TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path)
{
	gfloat values[3] = { 0.0f, 0.0f, 0.0f };
	gint   k;

	if (param->n == 3)
	{
		if (!_lrg_terrain_rd_numbers (rd, node, path, 3, 3, values, NULL))
			return FALSE;
	}
	else
	{
		const gchar *text = NULL;

		if (param->kind == PARAM_AXIS && node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
			text = yaml_node_get_scalar (node);
		for (k = 0; k < 3 && text != NULL; k++)
			if (g_ascii_strcasecmp (text, axis_names[k]) == 0)
			{
				self->values[param->at] = (gfloat) k;
				return TRUE;
			}
		if (param->kind == PARAM_AXIS)
			return _lrg_terrain_rd_fail (rd, path, "expected x, y or z");
		if (!_lrg_terrain_rd_number (rd, node, path, param->min, param->max, values))
			return FALSE;
	}
	if (!set_values (self, param->name, values, param->n))
		return _lrg_terrain_rd_fail (rd, path, param->kind == PARAM_WHOLE ? "expected a whole number"
		                                                                  : "a value is out of range");
	return TRUE;
}

static gboolean
read_scale (LrgSdfShape   *self,
            TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path)
{
	gfloat v[3];

	if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
	{
		if (!_lrg_terrain_rd_number (rd, node, path, -BIG, BIG, v))
			return FALSE;
		v[1] = v[2] = v[0];
	}
	else if (!_lrg_terrain_rd_numbers (rd, node, path, 3, 3, v, NULL))
		return FALSE;
	if (!lrg_sdf_shape_set_scale (self, v[0], v[1], v[2]))
		return _lrg_terrain_rd_fail (rd, path, "a scale factor must not be 0");
	return TRUE;
}

static gboolean
read_children (LrgSdfShape   *self,
               TerrainReader *rd,
               YamlNode      *node,
               const gchar   *path,
               guint          depth)
{
	YamlSequence *seq;
	guint         i;

	if (!takes_children (self->type))
		return _lrg_terrain_rd_fail (rd, path, "a %s has no children",
		                             _lrg_terrain_enum_nick (LRG_TYPE_SDF_SHAPE_TYPE, (gint) self->type));
	if (!_lrg_terrain_rd_sequence (rd, node, path, &seq))
		return FALSE;
	for (i = 0; i < yaml_sequence_get_length (seq); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("%s[%u]", path, i);
		LrgSdfShape      *child = read_shape (rd, yaml_sequence_get_element (seq, i), p, depth + 1);

		if (child == NULL)
			return FALSE;
		g_ptr_array_add (self->children, child);
	}
	return TRUE;
}

static LrgSdfShape *
read_shape (TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            guint          depth)
{
	g_autoptr(LrgSdfShape) self = NULL;
	YamlMapping           *map;
	gint                   type;
	guint                  i;

	if (depth > MAX_DEPTH)
	{
		_lrg_terrain_rd_fail (rd, path, "more than %d levels", MAX_DEPTH);
		return NULL;
	}
	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return NULL;
	{
		g_autofree gchar *p = g_strdup_printf ("%s/type", path);

		if (!yaml_mapping_has_member (map, "type"))
		{
			_lrg_terrain_rd_fail (rd, p, "missing");
			return NULL;
		}
		if (!_lrg_terrain_rd_enum (rd, yaml_mapping_get_member (map, "type"), p, LRG_TYPE_SDF_SHAPE_TYPE, &type))
			return NULL;
		if (type == LRG_SDF_SHAPE_MESH || type == LRG_SDF_SHAPE_FUNCTION)
		{
			_lrg_terrain_rd_fail (rd, p, "this type can only be made in code");
			return NULL;
		}
	}
	self = new_of_type ((LrgSdfShapeType) type);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);
		const Param      *param = find_param (self, key);
		gfloat            v[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		const gchar      *text;
		guint             number;
		gboolean          ok = TRUE;

		if (param != NULL)
			ok = read_param (self, param, rd, member, p);
		else if (g_strcmp0 (key, "type") == 0)
			continue;
		else if (g_strcmp0 (key, "name") == 0)
		{
			ok = _lrg_terrain_rd_string (rd, member, p, &text);
			if (ok)
				lrg_sdf_shape_set_name (self, text);
		}
		else if (g_strcmp0 (key, "location") == 0)
		{
			ok = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, v, NULL);
			if (ok)
				lrg_sdf_shape_set_location (self, v[0], v[1], v[2]);
		}
		else if (g_strcmp0 (key, "rotation") == 0)
		{
			ok = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, v, NULL);
			if (ok)
				lrg_sdf_shape_set_rotation (self, v[0], v[1], v[2]);
		}
		else if (g_strcmp0 (key, "scale") == 0)
			ok = read_scale (self, rd, member, p);
		else if (g_strcmp0 (key, "color") == 0)
		{
			ok = _lrg_terrain_rd_numbers (rd, member, p, 3, 4, v, NULL);
			if (ok)
				lrg_sdf_shape_set_color (self, v[0], v[1], v[2], v[3]);
		}
		else if (g_strcmp0 (key, "material_slot") == 0)
		{
			ok = _lrg_terrain_rd_uint (rd, member, p, 0, 65535, &number);
			if (ok)
				lrg_sdf_shape_set_material_slot (self, (gint) number);
		}
		else if (g_strcmp0 (key, "children") == 0)
			ok = read_children (self, rd, member, p, depth);
		else
			ok = _lrg_terrain_rd_fail (rd, p, "unknown key for a %s",
			                           _lrg_terrain_enum_nick (LRG_TYPE_SDF_SHAPE_TYPE, type));
		if (!ok)
			return NULL;
	}
	return (LrgSdfShape *) g_steal_pointer (&self);
}

/* How many nodes one distance looks at, when that is no more than
 * MAX_VISITS.  A mirror asks its children twice and a bend up to three times,
 * so a short file could take forever; so could a child with many parents. */
static gdouble
count_visits (const LrgSdfShape *self,
              gdouble            times)
{
	gdouble sum = times;
	guint   i;

	times *= self->type == LRG_SDF_SHAPE_MIRROR ? 2.0 : self->type == LRG_SDF_SHAPE_BEND ? 3.0 : 1.0;
	for (i = 0; i < self->children->len && sum <= MAX_VISITS; i++)
		sum += count_visits ((const LrgSdfShape *) g_ptr_array_index (self->children, i), times);
	return sum;
}

static LrgSdfShape *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlNode             *root;
	YamlMapping          *map;
	YamlNode             *shape = NULL;
	LrgSdfShape          *self;
	guint                 i;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "%s: %s", source, local->message);
		return NULL;
	}
	rd.source = source;
	rd.domain = LRG_MESH_DATA_ERROR;
	rd.code = LRG_MESH_DATA_ERROR_INVALID;
	rd.error = error;
	root = yaml_parser_get_root (parser);
	if (!_lrg_terrain_rd_mapping (&rd, root, "/", &map))
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("/%s", key);
		guint             version;

		if (g_strcmp0 (key, "version") == 0)
		{
			if (!_lrg_terrain_rd_uint (&rd, member, p, 1, LRG_SDF_SHAPE_FORMAT_VERSION, &version))
				return NULL;
		}
		else if (g_strcmp0 (key, "shape") == 0)
			shape = member;
		else
		{
			_lrg_terrain_rd_fail (&rd, p, "unknown key");
			return NULL;
		}
	}
	if (shape == NULL)
	{
		_lrg_terrain_rd_fail (&rd, "/shape", "missing");
		return NULL;
	}
	self = read_shape (&rd, shape, "/shape", 1);
	if (self != NULL && count_visits (self, 1.0) > MAX_VISITS)
	{
		_lrg_terrain_rd_fail (&rd, "/shape", "too many shapes, or mirrors and bends inside each other");
		g_clear_object (&self);
	}
	return self;
}

LrgSdfShape *
lrg_sdf_shape_new_from_data (const gchar  *data,
                             gssize        length,
                             GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", error);
}

LrgSdfShape *
lrg_sdf_shape_new_from_file (const gchar  *path,
                             GError      **error)
{
	g_autofree gchar *contents = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	return load_text (contents, (gssize) length, path, error);
}

static YamlNode *
write_shape (const LrgSdfShape  *self,
             guint               depth,
             GError            **error)
{
	g_autoptr(YamlNode) node = NULL;
	YamlMapping        *map;
	const Param        *p;
	const gchar        *nick = _lrg_terrain_enum_nick (LRG_TYPE_SDF_SHAPE_TYPE, (gint) self->type);
	guint               i;

	if (depth > MAX_DEPTH)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		             "a graph of more than %d levels cannot be written to a file", MAX_DEPTH);
		return NULL;
	}
	if (self->type == LRG_SDF_SHAPE_MESH || self->type == LRG_SDF_SHAPE_FUNCTION)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		             "a %s shape cannot be written to a file", nick);
		return NULL;
	}
	node = yaml_node_new_mapping (NULL);
	map = yaml_node_get_mapping (node);
	_lrg_terrain_set_member (map, "type", lrg_data_yaml_string (nick));
	if (self->name != NULL)
		_lrg_terrain_set_member (map, "name", lrg_data_yaml_string (self->name));
	for (p = params[self->type]; p->name != NULL; p++)
	{
		const gfloat *v = self->values + p->at;

		if (p->n == 3)
			_lrg_terrain_set_member (map, p->name, _lrg_terrain_float_list (v, 3));
		else if (p->kind == PARAM_AXIS)
			_lrg_terrain_set_member (map, p->name, lrg_data_yaml_string (axis_names[(gint) v[0]]));
		else if (p->kind == PARAM_WHOLE)
			_lrg_terrain_set_member (map, p->name, lrg_data_yaml_int ((gint64) v[0]));
		else
			_lrg_terrain_set_member (map, p->name, lrg_data_yaml_float (v[0]));
	}
	if (self->placed)
	{
		_lrg_terrain_set_member (map, "location", _lrg_terrain_float_list (self->location, 3));
		_lrg_terrain_set_member (map, "rotation", _lrg_terrain_float_list (self->rotation, 3));
		_lrg_terrain_set_member (map, "scale", _lrg_terrain_float_list (self->scale, 3));
	}
	if (self->has_color)
		_lrg_terrain_set_member (map, "color", _lrg_terrain_float_list (self->color, 4));
	if (self->slot >= 0)
		_lrg_terrain_set_member (map, "material_slot", lrg_data_yaml_int (self->slot));
	if (self->children->len > 0)
	{
		YamlNode     *list = yaml_node_new_sequence (NULL);
		YamlSequence *seq = yaml_node_get_sequence (list);

		_lrg_terrain_set_member (map, "children", list);
		for (i = 0; i < self->children->len; i++)
		{
			YamlNode *child = write_shape ((const LrgSdfShape *) g_ptr_array_index (self->children, i), depth + 1,
			                               error);

			if (child == NULL)
				return NULL;
			yaml_sequence_add_element (seq, child);
			yaml_node_unref (child);
		}
	}
	return (YamlNode *) g_steal_pointer (&node);
}

static YamlNode *
write_document (const LrgSdfShape  *self,
                GError            **error)
{
	YamlNode *root;
	YamlNode *shape;

	/* nothing is written that could not be read again */
	if (count_visits (self, 1.0) > MAX_VISITS)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "the graph has too many shapes, or mirrors and bends inside each other");
		return NULL;
	}
	shape = write_shape (self, 1, error);
	if (shape == NULL)
		return NULL;
	root = yaml_node_new_mapping (NULL);
	_lrg_terrain_set_member (yaml_node_get_mapping (root), "version",
	                         lrg_data_yaml_int (LRG_SDF_SHAPE_FORMAT_VERSION));
	_lrg_terrain_set_member (yaml_node_get_mapping (root), "shape", shape);
	return root;
}

gchar *
lrg_sdf_shape_to_data (LrgSdfShape  *self,
                       gsize        *length,
                       GError      **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	root = write_document (self, error);
	return root != NULL ? lrg_data_yaml_to_data (root, length, error) : NULL;
}

gboolean
lrg_sdf_shape_save_to_file (LrgSdfShape  *self,
                            const gchar  *path,
                            GError      **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_SDF_SHAPE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = write_document (self, error);
	return root != NULL && lrg_data_yaml_to_file (root, path, error);
}
