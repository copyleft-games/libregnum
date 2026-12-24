/* lrg-groom-shape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomShape implementation.
 */

#include "lrg-groom-private.h"

GType
lrg_groom_shape_kind_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_GROOM_SHAPE_SPHERE, "LRG_GROOM_SHAPE_SPHERE", "sphere" },
			{ LRG_GROOM_SHAPE_CAPSULE, "LRG_GROOM_SHAPE_CAPSULE", "capsule" },
			{ LRG_GROOM_SHAPE_BOX, "LRG_GROOM_SHAPE_BOX", "box" },
			{ LRG_GROOM_SHAPE_PLANE, "LRG_GROOM_SHAPE_PLANE", "plane" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgGroomShapeKind", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

#define F(member) G_STRUCT_OFFSET (LrgGroomShape, member)

static const GroomField fields[] = {
	{ "kind", GROOM_FIELD_ENUM, F (kind), 0, 0, LRG_GROOM_SHAPE_SPHERE, 0, 0, lrg_groom_shape_kind_get_type,
	  "Form of the solid" },
	{ "start", GROOM_FIELD_VEC3, F (start), -1e6, 1e6, 0, 0, 0, NULL,
	  "Centre (sphere, box), first end (capsule) or a point of the plane" },
	{ "end", GROOM_FIELD_VEC3, F (end), -1e6, 1e6, 0, 1, 0, NULL, "Second end (capsule) or normal (plane)" },
	{ "size", GROOM_FIELD_VEC3, F (size), 0, 1e6, 1, 1, 1, NULL, "Full extents of a box" },
	{ "radius", GROOM_FIELD_FLOAT, F (radius), 0, 1e6, 0.1, 0, 0, NULL,
	  "Radius (sphere, capsule) or edge rounding (box, at most half its thinnest side)" },
	{ "falloff", GROOM_FIELD_FLOAT, F (falloff), 0, 1e6, 0, 0, 0, NULL,
	  "Width of the soft border outside the solid" },
	{ "strength", GROOM_FIELD_FLOAT, F (strength), -10, 10, 1, 0, 0, NULL,
	  "How strongly it works; a negative attractor pushes away" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgGroomShape, lrg_groom_shape, G_TYPE_OBJECT)

static void
lrg_groom_shape_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_get (object, &fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_groom_shape_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_groom_shape_class_init (LrgGroomShapeClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_groom_shape_get_property;
	object_class->set_property = lrg_groom_shape_set_property;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
}

static void
lrg_groom_shape_init (LrgGroomShape *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
}

LrgGroomShape *
lrg_groom_shape_new_sphere (gfloat x,
                            gfloat y,
                            gfloat z,
                            gfloat radius)
{
	LrgGroomShape *self = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, "radius", MAX (radius, 0.0f), NULL);

	lrg_groom_shape_set_vector (self, "start", x, y, z);
	return self;
}

LrgGroomShape *
lrg_groom_shape_new_capsule (const gfloat *start,
                             const gfloat *end,
                             gfloat        radius)
{
	LrgGroomShape *self;

	g_return_val_if_fail (start != NULL && end != NULL, NULL);
	self = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, "kind", LRG_GROOM_SHAPE_CAPSULE,
	                                       "radius", MAX (radius, 0.0f), NULL);
	lrg_groom_shape_set_vector (self, "start", start[0], start[1], start[2]);
	lrg_groom_shape_set_vector (self, "end", end[0], end[1], end[2]);
	return self;
}

LrgGroomShape *
lrg_groom_shape_new_box (const gfloat *center,
                         const gfloat *size)
{
	LrgGroomShape *self;

	g_return_val_if_fail (center != NULL && size != NULL, NULL);
	self = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, "kind", LRG_GROOM_SHAPE_BOX, "radius", 0.0f, NULL);
	lrg_groom_shape_set_vector (self, "start", center[0], center[1], center[2]);
	lrg_groom_shape_set_vector (self, "size", size[0], size[1], size[2]);
	return self;
}

LrgGroomShape *
lrg_groom_shape_new_plane (const gfloat *point,
                           const gfloat *normal)
{
	LrgGroomShape *self;

	g_return_val_if_fail (point != NULL && normal != NULL, NULL);
	self = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, "kind", LRG_GROOM_SHAPE_PLANE, NULL);
	lrg_groom_shape_set_vector (self, "start", point[0], point[1], point[2]);
	lrg_groom_shape_set_vector (self, "end", normal[0], normal[1], normal[2]);
	return self;
}

gboolean
lrg_groom_shape_set_vector (LrgGroomShape *self,
                            const gchar   *name,
                            gfloat         x,
                            gfloat         y,
                            gfloat         z)
{
	g_return_val_if_fail (LRG_IS_GROOM_SHAPE (self) && name != NULL, FALSE);
	return _lrg_groom_field_set_vec3 (self, fields, G_N_ELEMENTS (fields), name, x, y, z);
}

gboolean
lrg_groom_shape_get_vector (LrgGroomShape *self,
                            const gchar   *name,
                            gfloat        *out)
{
	g_return_val_if_fail (LRG_IS_GROOM_SHAPE (self) && name != NULL && out != NULL, FALSE);
	return _lrg_groom_field_get_vec3 (self, fields, G_N_ELEMENTS (fields), name, out);
}

GroomV3
_lrg_groom_shape_nearest (LrgGroomShape *self,
                          GroomV3        point)
{
	GroomV3 a = gv_load (self->start);
	GroomV3 b = gv_load (self->end);

	switch (self->kind)
	{
	case LRG_GROOM_SHAPE_CAPSULE:
	{
		GroomV3 ab = gv_sub (b, a);
		gfloat  l2 = gv_dot (ab, ab);

		return gv_mad (a, ab, l2 > 0.0f ? CLAMP (gv_dot (gv_sub (point, a), ab) / l2, 0.0f, 1.0f) : 0.0f);
	}
	case LRG_GROOM_SHAPE_PLANE:
	{
		GroomV3 n = gv_unit_or (b, gv (0.0f, 1.0f, 0.0f));

		return gv_mad (point, n, -gv_dot (gv_sub (point, a), n));
	}
	default:
		return a;
	}
}

gfloat
_lrg_groom_shape_distance (LrgGroomShape *self,
                           GroomV3        point)
{
	switch (self->kind)
	{
	case LRG_GROOM_SHAPE_BOX:
	{
		GroomV3 d = gv_sub (point, gv_load (self->start));
		/* rounder than its thinnest side the box would be gone */
		gfloat  radius = MIN (self->radius, 0.5f * MIN (self->size[0], MIN (self->size[1], self->size[2])));
		GroomV3 q = gv (fabsf (d.x) - self->size[0] * 0.5f + radius,
		                fabsf (d.y) - self->size[1] * 0.5f + radius,
		                fabsf (d.z) - self->size[2] * 0.5f + radius);
		GroomV3 o = gv (MAX (q.x, 0.0f), MAX (q.y, 0.0f), MAX (q.z, 0.0f));

		return gv_len (o) + MIN (MAX (q.x, MAX (q.y, q.z)), 0.0f) - radius;
	}
	case LRG_GROOM_SHAPE_PLANE:
		return -gv_dot (gv_sub (point, gv_load (self->start)),
		                gv_unit_or (gv_load (self->end), gv (0.0f, 1.0f, 0.0f)));
	default:
		return gv_len (gv_sub (point, _lrg_groom_shape_nearest (self, point))) - self->radius;
	}
}

gfloat
_lrg_groom_shape_amount (LrgGroomShape *self,
                         GroomV3        point)
{
	gfloat d = _lrg_groom_shape_distance (self, point);

	if (d <= 0.0f)
		return 1.0f;
	if (d >= self->falloff)
		return 0.0f;
	return 1.0f - groom_smooth (0.0f, self->falloff, d);
}

gfloat
lrg_groom_shape_get_distance (LrgGroomShape *self,
                              const gfloat  *point)
{
	g_return_val_if_fail (LRG_IS_GROOM_SHAPE (self) && point != NULL, G_MAXFLOAT);
	return _lrg_groom_shape_distance (self, gv_load (point));
}
