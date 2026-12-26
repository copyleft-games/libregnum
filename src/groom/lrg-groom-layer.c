/* lrg-groom-layer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomLayer, LrgFeatherRow and LrgGroomGuide: the settings.  The
 * growing itself is in lrg-groom-grow.c.
 */

#include "lrg-groom-private.h"
#include "../core/lrg-data-loader.h"

GType
lrg_groom_kind_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_GROOM_KIND_HAIR, "LRG_GROOM_KIND_HAIR", "hair" },
			{ LRG_GROOM_KIND_FUR, "LRG_GROOM_KIND_FUR", "fur" },
			{ LRG_GROOM_KIND_FEATHERS, "LRG_GROOM_KIND_FEATHERS", "feathers" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgGroomKind", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

GType
lrg_groom_tied_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_GROOM_TIED_NONE, "LRG_GROOM_TIED_NONE", "none" },
			{ LRG_GROOM_TIED_TAIL, "LRG_GROOM_TIED_TAIL", "tail" },
			{ LRG_GROOM_TIED_BRAID, "LRG_GROOM_TIED_BRAID", "braid" },
			{ LRG_GROOM_TIED_BUN, "LRG_GROOM_TIED_BUN", "bun" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgGroomTied", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * LrgGroomGuide
 * ========================================================================== */

G_DEFINE_FINAL_TYPE (LrgGroomGuide, lrg_groom_guide, G_TYPE_OBJECT)

static void
lrg_groom_guide_finalize (GObject *object)
{
	g_array_unref (LRG_GROOM_GUIDE (object)->points);
	G_OBJECT_CLASS (lrg_groom_guide_parent_class)->finalize (object);
}

static void
lrg_groom_guide_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgGroomGuide *self = LRG_GROOM_GUIDE (object);

	if (prop_id == 2 || prop_id == 3)
	{
		g_value_set_uint (value, prop_id == 2 ? self->group : self->tie);
		return;
	}
	if (prop_id != 1)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_value_take_string (value, _lrg_groom_numbers_to_text ((const gfloat *) (gpointer) self->points->data,
	                                                        self->points->len));
}

static void
lrg_groom_guide_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgGroomGuide    *self = LRG_GROOM_GUIDE (object);
	const gchar      *text = prop_id == 1 ? g_value_get_string (value) : NULL;
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (gfloat));

	if (prop_id == 2 || prop_id == 3)
	{
		*(prop_id == 2 ? &self->group : &self->tie) = g_value_get_uint (value);
		return;
	}
	if (prop_id != 1)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (!_lrg_groom_numbers_from_text (text, points) || points->len < 6 || points->len % 3 != 0)
	{
		g_object_set_data_full (object, "lrg-groom-problem",
		                        g_strdup ("points: expected two or more points, 'x y z, x y z'"), g_free);
		return;
	}
	g_array_set_size (self->points, 0);
	g_array_append_vals (self->points, points->data, points->len);
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_groom_guide_class_init (LrgGroomGuideClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_groom_guide_finalize;
	object_class->get_property = lrg_groom_guide_get_property;
	object_class->set_property = lrg_groom_guide_set_property;

	/**
	 * LrgGroomGuide:points:
	 *
	 * The points as text, "x y z, x y z, ...", from root to tip.
	 *
	 * Since: 0.34
	 */
	g_object_class_install_property (object_class, 1,
	                                 g_param_spec_string ("points", NULL, "Points, 'x y z, x y z'", "",
	                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
	                                                      G_PARAM_EXPLICIT_NOTIFY));

	/**
	 * LrgGroomGuide:group:
	 *
	 * Hair follows only guides of the group its nearest guide is in: the three strands of a
	 * braid are three.
	 *
	 * Since: 0.40
	 */
	g_object_class_install_property (object_class, 2,
	                                 g_param_spec_uint ("group", NULL, "Hair is no mix of guides of several groups", 0, G_MAXUINT, 0,
	                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

	/**
	 * LrgGroomGuide:tie:
	 *
	 * Which of the ties of its layer holds it, 1 for the first, 0 for none.
	 *
	 * Since: 0.40
	 */
	g_object_class_install_property (object_class, 3,
	                                 g_param_spec_uint ("tie", NULL, "Which tie of the layer holds it, 0: none", 0, 1024, 0,
	                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_groom_guide_init (LrgGroomGuide *self)
{
	self->points = g_array_new (FALSE, FALSE, sizeof (gfloat));
}

LrgGroomGuide *
lrg_groom_guide_new (const gfloat *points,
                     gsize         n_floats)
{
	LrgGroomGuide *self;
	gsize          i;

	g_return_val_if_fail (points != NULL || n_floats == 0, NULL);
	if (n_floats < 6 || n_floats % 3 != 0 || n_floats > G_MAXINT32)
		return NULL;
	for (i = 0; i < n_floats; i++)
		if (!isfinite (points[i]))
			return NULL;
	self = (LrgGroomGuide *) g_object_new (LRG_TYPE_GROOM_GUIDE, NULL);
	g_array_append_vals (self->points, points, (guint) n_floats);
	return self;
}

const gfloat *
lrg_groom_guide_get_points (LrgGroomGuide *self,
                            gsize         *n_floats)
{
	if (n_floats != NULL)
		*n_floats = 0;
	g_return_val_if_fail (LRG_IS_GROOM_GUIDE (self), NULL);
	if (n_floats != NULL)
		*n_floats = self->points->len;
	return self->points->len > 0 ? (const gfloat *) (gpointer) self->points->data : NULL;
}

/* ==========================================================================
 * LrgGroomTie
 * ========================================================================== */

static const GroomField tie_fields[] = {
	{ "kind", GROOM_FIELD_ENUM, G_STRUCT_OFFSET (LrgGroomTie, kind), 0, 0, LRG_GROOM_TIED_TAIL, 0, 0, lrg_groom_tied_get_type, "How it is held" },
	{ "at", GROOM_FIELD_VEC3, G_STRUCT_OFFSET (LrgGroomTie, at), -1e6, 1e6, 0, 0, 0, NULL, "Where" },
};

G_DEFINE_FINAL_TYPE (LrgGroomTie, lrg_groom_tie, G_TYPE_OBJECT)

static void
lrg_groom_tie_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (tie_fields))
		_lrg_groom_field_get (object, &tie_fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_groom_tie_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (tie_fields))
		_lrg_groom_field_set (object, &tie_fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_groom_tie_class_init (LrgGroomTieClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_groom_tie_get_property;
	object_class->set_property = lrg_groom_tie_set_property;
	_lrg_groom_fields_install (object_class, tie_fields, G_N_ELEMENTS (tie_fields), 1);
}

static void
lrg_groom_tie_init (LrgGroomTie *self)
{
	_lrg_groom_fields_init (self, tie_fields, G_N_ELEMENTS (tie_fields));
}

LrgGroomTie *
lrg_groom_tie_new (LrgGroomTied kind,
                   gfloat       x,
                   gfloat       y,
                   gfloat       z)
{
	LrgGroomTie *self = (LrgGroomTie *) g_object_new (LRG_TYPE_GROOM_TIE, "kind", kind, NULL);

	self->at[0] = x;
	self->at[1] = y;
	self->at[2] = z;
	return self;
}

/* ==========================================================================
 * LrgFeatherRow
 * ========================================================================== */

#define F(member) G_STRUCT_OFFSET (LrgFeatherRow, member)

static const GroomField row_fields[] = {
	{ "count", GROOM_FIELD_UINT, F (count), 1, 10000, 10, 0, 0, NULL, "Feathers in the row" },
	{ "start", GROOM_FIELD_VEC3, F (start), -1e6, 1e6, 0, 0, 0, NULL, "Root of the first feather" },
	{ "middle", GROOM_FIELD_VEC3, F (middle), -1e6, 1e6, 0, 0, 0, NULL, "Where a curved row passes half way" },
	{ "end", GROOM_FIELD_VEC3, F (end), -1e6, 1e6, 1, 0, 0, NULL, "Root of the last feather" },
	{ "curved", GROOM_FIELD_BOOLEAN, F (curved), 0, 1, 0, 0, 0, NULL, "Bend the row through the middle point" },
	{ "direction-start", GROOM_FIELD_VEC3, F (direction_start), -1e6, 1e6, 0, 0, -1, NULL, "Where the first feather points" },
	{ "direction-end", GROOM_FIELD_VEC3, F (direction_end), -1e6, 1e6, 0, 0, -1, NULL, "Where the last feather points" },
	{ "facing-start", GROOM_FIELD_VEC3, F (facing_start), -1e6, 1e6, 0, 1, 0, NULL, "Outer side of the first feather" },
	{ "facing-end", GROOM_FIELD_VEC3, F (facing_end), -1e6, 1e6, 0, 1, 0, NULL, "Outer side of the last feather" },
	{ "length-start", GROOM_FIELD_FLOAT, F (length_start), 0.0001, 1e6, 0.5, 0, 0, NULL, "Length of the first feather" },
	{ "length-middle", GROOM_FIELD_FLOAT, F (length_middle), 0, 1e6, 0, 0, 0, NULL, "Length half way (0: between the others)" },
	{ "length-end", GROOM_FIELD_FLOAT, F (length_end), 0.0001, 1e6, 0.5, 0, 0, NULL, "Length of the last feather" },
	{ "bend", GROOM_FIELD_FLOAT, F (bend), -180, 180, 0, 0, 0, NULL, "Bend of a feather towards its inner side, degrees over its length" },
	{ "roll", GROOM_FIELD_FLOAT, F (roll), -90, 90, 4, 0, 0, NULL, "Turn around the shaft, so each feather slips under the next, degrees" },
	{ "stack", GROOM_FIELD_FLOAT, F (stack), -1e3, 1e3, 0.001, 0, 0, NULL, "Rise from one feather to the next along the facing direction" },
	{ "jitter", GROOM_FIELD_FLOAT, F (jitter), 0, 1, 0.1, 0, 0, NULL, "Irregularity of place, direction and length" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.01, 100, 1, 0, 0, NULL, "Widens the vanes" },
	{ "snap", GROOM_FIELD_BOOLEAN, F (snap), 0, 1, 1, 0, 0, NULL, "Move the roots to the nearest skin" },
	{ "conform", GROOM_FIELD_BOOLEAN, F (conform), 0, 1, 0, 0, 0, NULL, "Follow the skin below, as the feathers of a coat do" },
	{ "reverse", GROOM_FIELD_BOOLEAN, F (reverse), 0, 1, 0, 0, 0, NULL, "Swap the leading and trailing vanes (the other wing)" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgFeatherRow, lrg_feather_row, G_TYPE_OBJECT)

static void
lrg_feather_row_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (row_fields))
		_lrg_groom_field_get (object, &row_fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_feather_row_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (row_fields))
		_lrg_groom_field_set (object, &row_fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_feather_row_class_init (LrgFeatherRowClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_feather_row_get_property;
	object_class->set_property = lrg_feather_row_set_property;
	_lrg_groom_fields_install (object_class, row_fields, G_N_ELEMENTS (row_fields), 1);
}

static void
lrg_feather_row_init (LrgFeatherRow *self)
{
	_lrg_groom_fields_init (self, row_fields, G_N_ELEMENTS (row_fields));
}

LrgFeatherRow *
lrg_feather_row_new (guint count)
{
	return (LrgFeatherRow *) g_object_new (LRG_TYPE_FEATHER_ROW, "count", CLAMP (count, 1, 10000), NULL);
}

gboolean
lrg_feather_row_set_vector (LrgFeatherRow *self,
                            const gchar   *name,
                            gfloat         x,
                            gfloat         y,
                            gfloat         z)
{
	g_return_val_if_fail (LRG_IS_FEATHER_ROW (self) && name != NULL, FALSE);
	return _lrg_groom_field_set_vec3 (self, row_fields, G_N_ELEMENTS (row_fields), name, x, y, z);
}

gboolean
lrg_feather_row_get_vector (LrgFeatherRow *self,
                            const gchar   *name,
                            gfloat        *out)
{
	g_return_val_if_fail (LRG_IS_FEATHER_ROW (self) && name != NULL && out != NULL, FALSE);
	return _lrg_groom_field_get_vec3 (self, row_fields, G_N_ELEMENTS (row_fields), name, out);
}

LrgFeatherRow *
lrg_feather_row_mirrored (LrgFeatherRow *self,
                          guint          axis)
{
	LrgFeatherRow *copy;

	g_return_val_if_fail (LRG_IS_FEATHER_ROW (self) && axis < 3, NULL);
	copy = (LrgFeatherRow *) g_object_new (LRG_TYPE_FEATHER_ROW, NULL);
	_lrg_groom_fields_copy (copy, self, row_fields, G_N_ELEMENTS (row_fields));
	copy->start[axis] = -copy->start[axis];
	copy->middle[axis] = -copy->middle[axis];
	copy->end[axis] = -copy->end[axis];
	copy->direction_start[axis] = -copy->direction_start[axis];
	copy->direction_end[axis] = -copy->direction_end[axis];
	copy->facing_start[axis] = -copy->facing_start[axis];
	copy->facing_end[axis] = -copy->facing_end[axis];
	copy->roll = -copy->roll;
	copy->reverse = !copy->reverse;
	return copy;
}

/* ==========================================================================
 * LrgGroomLayer
 * ========================================================================== */

#define F(member) G_STRUCT_OFFSET (LrgGroomLayer, member)

static const GroomField fields[] = {
	{ "name", GROOM_FIELD_STRING, F (name), 0, 0, 0, 0, 0, NULL, "Name of the layer, its submesh and material slot" },
	{ "kind", GROOM_FIELD_ENUM, F (kind), 0, 0, LRG_GROOM_KIND_HAIR, 0, 0, lrg_groom_kind_get_type, "What grows" },
	{ "enabled", GROOM_FIELD_BOOLEAN, F (enabled), 0, 1, 1, 0, 0, NULL, "Whether it grows at all" },
	{ "seed", GROOM_FIELD_UINT, F (seed), 0, G_MAXUINT32, 0, 0, 0, NULL, "Random seed, mixed with the groom's and the name" },
	{ "density", GROOM_FIELD_FLOAT, F (density), 0, 1e12, 1500, 0, 0, NULL, "Strands per square unit; for feathers 0 takes what overlap needs" },
	{ "count", GROOM_FIELD_UINT, F (count), 0, 100000000, 0, 0, 0, NULL, "Exact number instead of a density (0: by density)" },
	{ "max-count", GROOM_FIELD_UINT, F (max_count), 1, 100000000, 2000000, 0, 0, NULL, "Never grow more than this" },
	{ "density-layer", GROOM_FIELD_STRING, F (density_layer), 0, 0, 0, 0, 0, NULL, "1-component mesh layer that multiplies the density" },
	{ "mask-layer", GROOM_FIELD_STRING, F (mask_layer), 0, 0, 0, 0, 0, NULL, "A second one, for the region" },
	{ "submesh", GROOM_FIELD_STRING, F (submesh), 0, 0, 0, 0, 0, NULL, "Only on this submesh" },

	{ "length", GROOM_FIELD_FLOAT, F (length), 0, 1e6, 0.6, 0, 0, NULL, "Length of a strand or feather" },
	{ "length-random", GROOM_FIELD_FLOAT, F (length_random), 0, 1, 0.15, 0, 0, NULL, "How much shorter some are" },
	{ "length-layer", GROOM_FIELD_STRING, F (length_layer), 0, 0, 0, 0, 0, NULL, "1-component mesh layer that multiplies the length" },
	{ "segments", GROOM_FIELD_UINT, F (segments), 1, 256, 12, 0, 0, NULL, "Segments of a strand" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0, 1e6, 0.004, 0, 0, NULL, "Thickness of a strand at the root" },
	{ "tip-width", GROOM_FIELD_FLOAT, F (tip_width), 0, 4, 0.25, 0, 0, NULL, "Thickness at the tip, as a part of the root's" },
	{ "root-spread", GROOM_FIELD_FLOAT, F (root_spread), 0, 0.9, 0, 0, 0, NULL, "Cards: over which part of the length strands begin, for hairlines without a hard edge" },
	{ "taper", GROOM_FIELD_FLOAT, F (taper), 0.05, 16, 1.5, 0, 0, NULL, "Where it thins: over 1 near the tip, under 1 near the root" },
	{ "sides", GROOM_FIELD_UINT, F (sides), 3, 16, 3, 0, 0, NULL, "Sides of a full-detail strand" },
	{ "root-depth", GROOM_FIELD_FLOAT, F (root_depth), 0, 1e6, 0.01, 0, 0, NULL, "How deep roots sit in the skin" },

	{ "comb-direction", GROOM_FIELD_VEC3, F (comb_direction), -1e6, 1e6, 0, -1, 0, NULL, "Where strands are combed to, laid along the skin" },
	{ "comb-layer", GROOM_FIELD_STRING, F (comb_layer), 0, 0, 0, 0, 0, NULL, "3-component mesh layer of comb directions" },
	{ "comb", GROOM_FIELD_FLOAT, F (comb), 0, 1, 0.75, 0, 0, NULL, "How far strands bend from the root direction to the comb direction" },
	{ "comb-random", GROOM_FIELD_FLOAT, F (comb_random), 0, 180, 6, 0, 0, NULL, "Random turn of the direction, degrees" },
	{ "lift", GROOM_FIELD_FLOAT, F (lift), 0, 90, 60, 0, 0, NULL, "Angle between skin and strand at the root, degrees" },
	{ "lift-random", GROOM_FIELD_FLOAT, F (lift_random), 0, 90, 6, 0, 0, NULL, "Random part of the lift, degrees" },
	{ "children", GROOM_FIELD_UINT, F (children), 0, 10000, 24, 0, 0, NULL, "Strands per guide; 0 lets every strand grow on its own" },
	{ "clump", GROOM_FIELD_FLOAT, F (clump), 0, 1, 0.35, 0, 0, NULL, "How far tips gather into locks" },
	{ "clump-size", GROOM_FIELD_FLOAT, F (clump_size), 0, 1e6, 0.12, 0, 0, NULL, "Distance between locks" },
	{ "clump-shape", GROOM_FIELD_FLOAT, F (clump_shape), 0.05, 16, 1.2, 0, 0, NULL, "Where locks close: over 1 near the tip, under 1 near the root" },
	{ "curl-radius", GROOM_FIELD_FLOAT, F (curl_radius), 0, 1e6, 0, 0, 0, NULL, "Radius of curls" },
	{ "curl-turns", GROOM_FIELD_FLOAT, F (curl_turns), 0, 1000, 3, 0, 0, NULL, "Turns over the length" },
	{ "curl-random", GROOM_FIELD_FLOAT, F (curl_random), 0, 1, 0.15, 0, 0, NULL, "0 curls whole locks together, 1 each strand on its own" },
	{ "frizz", GROOM_FIELD_FLOAT, F (frizz), 0, 1e6, 0.006, 0, 0, NULL, "How far strands stray from their line" },
	{ "frizz-frequency", GROOM_FIELD_FLOAT, F (frizz_frequency), 0, 1000, 3, 0, 0, NULL, "Waves of the frizz over the length" },
	{ "gravity", GROOM_FIELD_FLOAT, F (gravity), 0, 100, 0.8, 0, 0, NULL, "How strongly strands are pulled down over their length" },
	{ "gravity-direction", GROOM_FIELD_VEC3, F (gravity_direction), -1e6, 1e6, 0, -1, 0, NULL, "Down" },
	{ "collide", GROOM_FIELD_BOOLEAN, F (collide), 0, 1, 1, 0, 0, NULL, "Keep strands out of the skin" },
	{ "skin-offset", GROOM_FIELD_FLOAT, F (skin_offset), 0, 1e6, 0.01, 0, 0, NULL, "Distance strands and feathers keep from the skin" },
	{ "guide-lengths", GROOM_FIELD_BOOLEAN, F (guide_lengths), 0, 1, 0, 0, 0, NULL, "Strands are as long as the hand-made guides round them, not as length says" },
	{ "keep-parting", GROOM_FIELD_FLOAT, F (keep_parting), 0, 1, 0, 0, 0, NULL, "How little a strand follows guides that go another way than the nearest" },
	{ "guide-places", GROOM_FIELD_FLOAT, F (guide_places), 0, 1, 0, 0, 0, NULL, "How much a strand goes where its guides are, and not beside them as its root is: for what is tied" },
	{ "lock-size", GROOM_FIELD_FLOAT, F (lock_size), 0, 1e6, 0, 0, 0, NULL, "Distance between large locks, of which those of clump-size are parts; 0: none" },
	{ "lock-pull", GROOM_FIELD_FLOAT, F (lock_pull), 0, 1, 0.6, 0, 0, NULL, "How far tips gather into the large ones" },
	{ "lock-stray", GROOM_FIELD_FLOAT, F (lock_stray), 0, 1e6, 0, 0, 0, NULL, "How far a large lock goes its own way, over and under others" },
	{ "tip-random", GROOM_FIELD_FLOAT, F (tip_random), 0, 1, 0, 0, 0, NULL, "How much shorter some locks are, as a part of the length" },
	{ "stray", GROOM_FIELD_FLOAT, F (stray), 0, 1e6, 0, 0, 0, NULL, "How far the few hairs stand off that belong to no lock" },
	{ "stray-share", GROOM_FIELD_FLOAT, F (stray_share), 0, 1, 0.012, 0, 0, NULL, "How many do" },

	{ "hold", GROOM_FIELD_FLOAT, F (hold), 0, 20, 0, 0, 0, NULL, "How hard hair that swings is drawn back to how it was combed, by its weight: gel, spray" },
	{ "tied", GROOM_FIELD_ENUM, F (tied), 0, 0, LRG_GROOM_TIED_NONE, 0, 0, lrg_groom_tied_get_type, "What holds hair that swings besides its roots" },
	{ "tie-at", GROOM_FIELD_VEC3, F (tie_at), -1e6, 1e6, 0, 0, 0, NULL, "Where it is tied" },

	{ "overlap", GROOM_FIELD_FLOAT, F (overlap), 0.1, 100, 8, 0, 0, NULL, "Feathers over each point of the skin" },
	{ "loft", GROOM_FIELD_FLOAT, F (loft), 0, 2, 0.09, 0, 0, NULL, "Height of a feather's tip over the skin, as a part of its length" },
	{ "conform", GROOM_FIELD_FLOAT, F (conform), 0, 1, 0.7, 0, 0, NULL, "0 keeps feathers straight, 1 lets them follow every curve below" },
	{ "roll-random", GROOM_FIELD_FLOAT, F (roll_random), 0, 90, 5, 0, 0, NULL, "Random turn of a feather around its shaft, degrees" },
	{ "variants", GROOM_FIELD_UINT, F (variants), 1, 64, 6, 0, 0, NULL, "Different feathers, or locks of a card" },

	{ "root-color", GROOM_FIELD_VEC3, F (root_color), 0, 1000, 0.09, 0.045, 0.02, NULL, "Linear colour of hair and fur at the root" },
	{ "tip-color", GROOM_FIELD_VEC3, F (tip_color), 0, 1000, 0.22, 0.12, 0.055, NULL, "Linear colour at the tip" },
	{ "color-random", GROOM_FIELD_FLOAT, F (color_random), 0, 1, 0.15, 0, 0, NULL, "How much the brightness varies" },
	{ "streaks", GROOM_FIELD_FLOAT, F (streaks), 0, 1, 0, 0, 0, NULL, "Which part of the locks has another colour" },
	{ "streak-color", GROOM_FIELD_VEC3, F (streak_color), 0, 1000, 0.35, 0.22, 0.1, NULL, "Linear colour of those" },
	{ "skin-color", GROOM_FIELD_FLOAT, F (skin_color), 0, 1, 0, 0, 0, NULL, "How much the colour below (color-layer or vertex colour) multiplies it" },
	{ "color-layer", GROOM_FIELD_STRING, F (color_layer), 0, 0, 0, 0, 0, NULL, "3- or 4-component mesh layer of linear colours for skin-color" },
	{ "soften", GROOM_FIELD_FLOAT, F (soften), 0, 1, 0.4, 0, 0, NULL, "Bends the normals to the skin's, for calmer light" },
	{ "body", GROOM_FIELD_FLOAT, F (body), 0, 1, 0, 0, 0, NULL, "How much hair is lit as one body: round where that is, and darker deep in it" },
	{ "body-depth", GROOM_FIELD_FLOAT, F (body_depth), 1e-5, 1e6, 0.005, 0, 0, NULL, "How deep light gets into it" },
	{ "roughness", GROOM_FIELD_FLOAT, F (roughness), 0, 1, 0.75, 0, 0, NULL, "Roughness of the layer's material" },
	{ "flex", GROOM_FIELD_FLOAT, F (flex), 0, 10, 1, 0, 0, NULL, "How much wind and motion bend it" },
};

#undef F

enum
{
	PROP_FEATHER = G_N_ELEMENTS (fields) + 1,
	PROP_ROWS,
	PROP_GUIDES,
	PROP_EXCLUDE,
	PROP_TRIMS,
	PROP_ATTRACT,
	PROP_WITHIN,
	PROP_TIES
};

G_DEFINE_FINAL_TYPE (LrgGroomLayer, lrg_groom_layer, G_TYPE_OBJECT)

static void
lrg_groom_layer_finalize (GObject *object)
{
	LrgGroomLayer *self = LRG_GROOM_LAYER (object);

	_lrg_groom_fields_clear (self, fields, G_N_ELEMENTS (fields));
	if (self->field_destroy != NULL)
		self->field_destroy (self->field_data);
	g_clear_object (&self->feather);
	g_object_unref (self->rows);
	g_object_unref (self->guides);
	g_object_unref (self->exclude);
	g_object_unref (self->trims);
	g_object_unref (self->attract);
	g_object_unref (self->within);
	g_object_unref (self->ties);
	G_OBJECT_CLASS (lrg_groom_layer_parent_class)->finalize (object);
}

static void
lrg_groom_layer_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgGroomLayer *self = LRG_GROOM_LAYER (object);

	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
	{
		_lrg_groom_field_get (object, &fields[prop_id - 1], value);
		return;
	}
	switch (prop_id)
	{
	case PROP_FEATHER: g_value_set_object (value, self->feather); break;
	case PROP_ROWS:    g_value_set_object (value, self->rows); break;
	case PROP_GUIDES:  g_value_set_object (value, self->guides); break;
	case PROP_EXCLUDE: g_value_set_object (value, self->exclude); break;
	case PROP_TRIMS:   g_value_set_object (value, self->trims); break;
	case PROP_ATTRACT: g_value_set_object (value, self->attract); break;
	case PROP_WITHIN:  g_value_set_object (value, self->within); break;
	case PROP_TIES:    g_value_set_object (value, self->ties); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_groom_layer_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
	else if (prop_id == PROP_FEATHER)
		lrg_groom_layer_set_feather (LRG_GROOM_LAYER (object), g_value_get_object (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

/* a read-only property holding a store: the document loader fills it */
static void
install_list (GObjectClass *klass,
              guint         id,
              const gchar  *name,
              const gchar  *blurb,
              GType         item_type)
{
	GParamSpec *pspec = g_param_spec_object (name, NULL, blurb, G_TYPE_LIST_MODEL,
	                                         G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	lrg_data_loader_set_param_item_type (pspec, item_type);
	g_object_class_install_property (klass, id, pspec);
}

static void
lrg_groom_layer_class_init (LrgGroomLayerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_groom_layer_finalize;
	object_class->get_property = lrg_groom_layer_get_property;
	object_class->set_property = lrg_groom_layer_set_property;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);

	/**
	 * LrgGroomLayer:feather:
	 *
	 * The feather a feather layer grows; %NULL is a contour feather.
	 *
	 * Since: 0.34
	 */
	g_object_class_install_property (object_class, PROP_FEATHER,
	                                 g_param_spec_object ("feather", NULL, "Feather", LRG_TYPE_FEATHER,
	                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
	                                                      G_PARAM_EXPLICIT_NOTIFY));
	install_list (object_class, PROP_ROWS, "rows", "Explicit rows of feathers", LRG_TYPE_FEATHER_ROW);
	install_list (object_class, PROP_GUIDES, "guides", "Guides made by hand", LRG_TYPE_GROOM_GUIDE);
	install_list (object_class, PROP_EXCLUDE, "exclude", "Areas without roots", LRG_TYPE_GROOM_SHAPE);
	install_list (object_class, PROP_TRIMS, "trims", "Solids that cut strands", LRG_TYPE_GROOM_SHAPE);
	install_list (object_class, PROP_ATTRACT, "attract", "Solids the comb direction turns to", LRG_TYPE_GROOM_SHAPE);

	/**
	 * LrgGroomLayer:within:
	 *
	 * The only areas with roots; everywhere without any.  Eyebrows, a beard.
	 *
	 * Since: 0.34
	 */
	install_list (object_class, PROP_WITHIN, "within", "The only areas with roots", LRG_TYPE_GROOM_SHAPE);
	/**
	 * LrgGroomLayer:ties:
	 *
	 * Several places where hair is tied up, see lrg_groom_layer_add_tie().
	 *
	 * Since: 0.40
	 */
	install_list (object_class, PROP_TIES, "ties", "Several places where hair is tied up", LRG_TYPE_GROOM_TIE);
}

static void
lrg_groom_layer_init (LrgGroomLayer *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
	self->rows = g_list_store_new (LRG_TYPE_FEATHER_ROW);
	self->guides = g_list_store_new (LRG_TYPE_GROOM_GUIDE);
	self->exclude = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->trims = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->attract = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->within = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->ties = g_list_store_new (LRG_TYPE_GROOM_TIE);
}

LrgGroomLayer *
lrg_groom_layer_new (const gchar  *name,
                     LrgGroomKind  kind)
{
	LrgGroomLayer *self = (LrgGroomLayer *) g_object_new (LRG_TYPE_GROOM_LAYER, "name", name, "kind", kind, NULL);

	if (kind == LRG_GROOM_KIND_FUR)
		g_object_set (self, "density", 9000.0f, "length", 0.12f, "length-random", 0.35f, "segments", 5,
		              "width", 0.007f, "tip-width", 0.1f, "lift", 45.0f, "lift-random", 10.0f, "comb", 0.6f,
		              "comb-random", 10.0f, "gravity", 0.1f, "clump", 0.3f, "clump-size", 0.05f,
		              "frizz", 0.003f, "frizz-frequency", 1.5f, "skin-offset", 0.004f, "root-depth", 0.006f,
		              "color-random", 0.2f, NULL);
	else if (kind == LRG_GROOM_KIND_FEATHERS)
	{
		g_autoptr(LrgFeather) feather = lrg_feather_new ();

		g_object_set (self, "density", 0.0f, "length", 0.28f, "length-random", 0.12f, "segments", 6,
		              "comb-random", 7.0f, "gravity", 0.0f, "clump", 0.0f, "frizz", 0.0f, "skin-offset", 0.004f,
		              "root-depth", 0.01f, "soften", 0.35f, "color-random", 0.1f, NULL);
		lrg_groom_layer_set_feather (self, feather);
	}
	return self;
}

void
lrg_groom_layer_scale (LrgGroomLayer *self,
                       gfloat         factor)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self));
	g_return_if_fail (isfinite (factor) && factor > 0.0f);
	g_object_set (self,
	              "density", CLAMP (self->density / (factor * factor), 0.0f, 1e12f),
	              "length", CLAMP (self->length * factor, 0.0f, 1e6f),
	              "width", CLAMP (self->width * factor, 0.0f, 1e6f),
	              "root-depth", CLAMP (self->root_depth * factor, 0.0f, 1e6f),
	              "clump-size", CLAMP (self->clump_size * factor, 0.0f, 1e6f),
	              "curl-radius", CLAMP (self->curl_radius * factor, 0.0f, 1e6f),
	              "frizz", CLAMP (self->frizz * factor, 0.0f, 1e6f),
	              "skin-offset", CLAMP (self->skin_offset * factor, 0.0f, 1e6f), NULL);
}

gboolean
lrg_groom_layer_set_vector (LrgGroomLayer *self,
                            const gchar   *name,
                            gfloat         x,
                            gfloat         y,
                            gfloat         z)
{
	g_return_val_if_fail (LRG_IS_GROOM_LAYER (self) && name != NULL, FALSE);
	return _lrg_groom_field_set_vec3 (self, fields, G_N_ELEMENTS (fields), name, x, y, z);
}

gboolean
lrg_groom_layer_get_vector (LrgGroomLayer *self,
                            const gchar   *name,
                            gfloat        *out)
{
	g_return_val_if_fail (LRG_IS_GROOM_LAYER (self) && name != NULL && out != NULL, FALSE);
	return _lrg_groom_field_get_vec3 (self, fields, G_N_ELEMENTS (fields), name, out);
}

LrgFeather *
lrg_groom_layer_get_feather (LrgGroomLayer *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_LAYER (self), NULL);
	return self->feather;
}

void
lrg_groom_layer_set_feather (LrgGroomLayer *self,
                             LrgFeather    *feather)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self));
	g_return_if_fail (feather == NULL || LRG_IS_FEATHER (feather));
	if (g_set_object (&self->feather, feather))
		g_object_notify (G_OBJECT (self), "feather");
}

void
lrg_groom_layer_add_row (LrgGroomLayer *self,
                         LrgFeatherRow *row)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_FEATHER_ROW (row));
	g_list_store_append (self->rows, row);
}

void
lrg_groom_layer_add_guide (LrgGroomLayer *self,
                           LrgGroomGuide *guide)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_GUIDE (guide));
	g_list_store_append (self->guides, guide);
}

void
lrg_groom_layer_add_exclusion (LrgGroomLayer *self,
                               LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->exclude, shape);
}

void
lrg_groom_layer_add_area (LrgGroomLayer *self,
                          LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->within, shape);
}

void
lrg_groom_layer_add_trim (LrgGroomLayer *self,
                          LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->trims, shape);
}

void
lrg_groom_layer_add_attractor (LrgGroomLayer *self,
                               LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->attract, shape);
}

void
lrg_groom_layer_add_tie (LrgGroomLayer *self,
                         LrgGroomTie   *tie)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self) && LRG_IS_GROOM_TIE (tie));
	g_list_store_append (self->ties, tie);
}

GArray *
_lrg_groom_layer_copy_ties (LrgGroomLayer *self)
{
	const guint n = g_list_model_get_n_items (G_LIST_MODEL (self->ties));
	GArray     *all = n > 0 ? g_array_new (FALSE, FALSE, sizeof (GroomTie)) : NULL;
	guint       i;

	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgGroomTie) tie = g_list_model_get_item (G_LIST_MODEL (self->ties), i);
		GroomTie               one;

		one.kind = tie->kind;
		memcpy (one.at, tie->at, sizeof one.at);
		g_array_append_val (all, one);
	}
	return all;
}

void
lrg_groom_layer_set_field_func (LrgGroomLayer     *self,
                                LrgGroomFieldFunc  func,
                                gpointer           user_data,
                                GDestroyNotify     destroy)
{
	g_return_if_fail (LRG_IS_GROOM_LAYER (self));
	if (self->field_destroy != NULL)
		self->field_destroy (self->field_data);
	self->field_func = func;
	self->field_data = user_data;
	self->field_destroy = destroy;
}
