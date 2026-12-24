/* lrg-feather.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFeather implementation.
 *
 * Every barb is a narrow strip leaving the shaft at an angle and bending
 * towards the tip.  Barbs hold together in groups; where two groups part
 * the vane has a split.  The strips overlap their neighbours a little and
 * lean, each edge over the next, so a vane is closed, has the fine relief
 * of a real one, and no two strips lie in the same plane.
 */

#include "lrg-groom-private.h"

GType
lrg_groom_detail_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_GROOM_DETAIL_FULL, "LRG_GROOM_DETAIL_FULL", "full" },
			{ LRG_GROOM_DETAIL_CARD, "LRG_GROOM_DETAIL_CARD", "card" },
			{ LRG_GROOM_DETAIL_SIMPLE, "LRG_GROOM_DETAIL_SIMPLE", "simple" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgGroomDetail", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

GType
lrg_feather_preset_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_FEATHER_PRESET_CONTOUR, "LRG_FEATHER_PRESET_CONTOUR", "contour" },
			{ LRG_FEATHER_PRESET_DOWN, "LRG_FEATHER_PRESET_DOWN", "down" },
			{ LRG_FEATHER_PRESET_COVERT, "LRG_FEATHER_PRESET_COVERT", "covert" },
			{ LRG_FEATHER_PRESET_FLIGHT, "LRG_FEATHER_PRESET_FLIGHT", "flight" },
			{ LRG_FEATHER_PRESET_TAIL, "LRG_FEATHER_PRESET_TAIL", "tail" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgFeatherPreset", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

#define F(member) G_STRUCT_OFFSET (LrgFeather, member)

static const GroomField fields[] = {
	{ "barbs", GROOM_FIELD_UINT, F (barbs), 2, 1000, 56, 0, 0, NULL, "Barbs on each side" },
	{ "barb-segments", GROOM_FIELD_UINT, F (barb_segments), 1, 32, 4, 0, 0, NULL, "Segments of a barb" },
	{ "card-rows", GROOM_FIELD_UINT, F (card_rows), 1, 16, 5, 0, 0, NULL, "Quads along the feather as a card" },
	{ "card-columns", GROOM_FIELD_UINT, F (card_columns), 1, 8, 4, 0, 0, NULL, "Quads across the feather as a card; even numbers keep the shaft on an edge" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.001, 2, 0.34, 0, 0, NULL, "Length of the longest barbs, as a part of the feather's length" },
	{ "asymmetry", GROOM_FIELD_FLOAT, F (asymmetry), 0, 1, 0, 0, 0, NULL, "0 for equal vanes, towards 1 for a narrower leading vane" },
	{ "base-taper", GROOM_FIELD_FLOAT, F (base_taper), 0.001, 1, 0.22, 0, 0, NULL, "How far from the root the vane reaches its full width" },
	{ "tip-taper", GROOM_FIELD_FLOAT, F (tip_taper), 0.05, 4, 0.42, 0, 0, NULL, "Shape of the tip: small is blunt, 1 is pointed" },
	{ "fullness", GROOM_FIELD_FLOAT, F (fullness), 1, 16, 1.6, 0, 0, NULL, "How far towards the tip the vane keeps its width: 1 narrows all along" },
	{ "barb-angle", GROOM_FIELD_FLOAT, F (barb_angle), 5, 90, 48, 0, 0, NULL, "Angle between shaft and barbs, degrees" },
	{ "barb-curve", GROOM_FIELD_FLOAT, F (barb_curve), -90, 90, 25, 0, 0, NULL, "How far barbs bend towards the tip, degrees" },
	{ "barb-width", GROOM_FIELD_FLOAT, F (barb_width), 0.05, 4, 1.25, 0, 0, NULL, "Width of a barb in units of the spacing (over 1 closes the vane)" },
	{ "downy", GROOM_FIELD_FLOAT, F (downy), 0, 1, 0.24, 0, 0, NULL, "Part of the feather, from the root, that is loose down" },
	{ "looseness", GROOM_FIELD_FLOAT, F (looseness), 0, 4, 0.5, 0, 0, NULL, "Disorder of the barbs" },
	{ "splits", GROOM_FIELD_FLOAT, F (splits), 0, 1, 0.3, 0, 0, NULL, "How far groups of barbs part" },
	{ "curve", GROOM_FIELD_FLOAT, F (curve), -2, 2, 0.08, 0, 0, NULL, "Bend of the shaft towards the body" },
	{ "camber", GROOM_FIELD_FLOAT, F (camber), -8, 8, 0.45, 0, 0, NULL, "Bend across the vane" },
	{ "shaft-width", GROOM_FIELD_FLOAT, F (shaft_width), 0, 0.2, 0.012, 0, 0, NULL, "Thickness of the shaft at the root" },
	{ "quill", GROOM_FIELD_FLOAT, F (quill), 0, 0.9, 0.05, 0, 0, NULL, "Bare part of the shaft at the root" },
	{ "base-color", GROOM_FIELD_VEC3, F (base_color), 0, 1000, 0.55, 0.55, 0.55, NULL, "Linear colour at the root" },
	{ "middle-color", GROOM_FIELD_VEC3, F (middle_color), 0, 1000, 0.45, 0.42, 0.38, NULL, "Linear colour half way" },
	{ "tip-color", GROOM_FIELD_VEC3, F (tip_color), 0, 1000, 0.4, 0.36, 0.3, NULL, "Linear colour at the tip" },
	{ "shaft-color", GROOM_FIELD_VEC3, F (shaft_color), 0, 1000, 0.6, 0.55, 0.45, NULL, "Linear colour of the shaft" },
	{ "bars", GROOM_FIELD_UINT, F (bars), 0, 64, 0, 0, 0, NULL, "Cross bars" },
	{ "bar-width", GROOM_FIELD_FLOAT, F (bar_width), 0, 1, 0.45, 0, 0, NULL, "Part of each period a bar fills" },
	{ "bar-strength", GROOM_FIELD_FLOAT, F (bar_strength), 0, 1, 0.8, 0, 0, NULL, "How strongly bars cover the colour" },
	{ "bar-color", GROOM_FIELD_VEC3, F (bar_color), 0, 1000, 0.05, 0.04, 0.03, NULL, "Linear colour of the bars" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgFeather, lrg_feather, G_TYPE_OBJECT)

static void
lrg_feather_get_property (GObject    *object,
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
lrg_feather_set_property (GObject      *object,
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
lrg_feather_class_init (LrgFeatherClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_feather_get_property;
	object_class->set_property = lrg_feather_set_property;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
}

static void
lrg_feather_init (LrgFeather *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
}

LrgFeather *
lrg_feather_new (void)
{
	return (LrgFeather *) g_object_new (LRG_TYPE_FEATHER, NULL);
}

LrgFeather *
lrg_feather_new_preset (LrgFeatherPreset preset)
{
	LrgFeather *self = lrg_feather_new ();

	switch (preset)
	{
	case LRG_FEATHER_PRESET_DOWN:
		g_object_set (self, "barbs", 110, "barb-segments", 6, "width", 0.5f, "barb-angle", 42.0f,
		              "barb-curve", 12.0f, "barb-width", 2.4f, "downy", 1.0f, "looseness", 0.9f,
		              "splits", 0.6f, "camber", 0.2f, "tip-taper", 0.35f, "shaft-width", 0.009f, NULL);
		break;
	case LRG_FEATHER_PRESET_COVERT:
		g_object_set (self, "barbs", 64, "width", 0.3f, "downy", 0.12f, "looseness", 0.3f, "splits", 0.15f,
		              "curve", 0.1f, "camber", 0.4f, "tip-taper", 0.42f, "fullness", 2.2f, "asymmetry", 0.12f, NULL);
		break;
	case LRG_FEATHER_PRESET_FLIGHT:
		g_object_set (self, "barbs", 110, "width", 0.17f, "asymmetry", 0.5f, "base-taper", 0.12f,
		              "tip-taper", 0.55f, "fullness", 5.0f, "barb-angle", 40.0f, "barb-curve", 18.0f, "downy", 0.05f,
		              "looseness", 0.25f, "splits", 0.2f, "curve", 0.09f, "camber", 1.0f,
		              "shaft-width", 0.014f, "quill", 0.1f, NULL);
		break;
	case LRG_FEATHER_PRESET_TAIL:
		g_object_set (self, "barbs", 100, "width", 0.17f, "asymmetry", 0.08f, "base-taper", 0.15f,
		              "tip-taper", 0.5f, "fullness", 5.0f, "barb-angle", 44.0f, "barb-curve", 20.0f, "downy", 0.08f,
		              "looseness", 0.3f, "splits", 0.25f, "curve", 0.05f, "camber", 0.6f,
		              "shaft-width", 0.013f, "quill", 0.08f, NULL);
		break;
	case LRG_FEATHER_PRESET_CONTOUR:
	default:
		break;
	}
	return self;
}

LrgFeather *
lrg_feather_copy (LrgFeather *self)
{
	LrgFeather *copy;

	g_return_val_if_fail (LRG_IS_FEATHER (self), NULL);
	copy = lrg_feather_new ();
	_lrg_groom_fields_copy (copy, self, fields, G_N_ELEMENTS (fields));
	return copy;
}

gboolean
lrg_feather_set_vector (LrgFeather  *self,
                        const gchar *name,
                        gfloat       x,
                        gfloat       y,
                        gfloat       z)
{
	g_return_val_if_fail (LRG_IS_FEATHER (self) && name != NULL, FALSE);
	return _lrg_groom_field_set_vec3 (self, fields, G_N_ELEMENTS (fields), name, x, y, z);
}

gboolean
lrg_feather_get_vector (LrgFeather  *self,
                        const gchar *name,
                        gfloat      *out)
{
	g_return_val_if_fail (LRG_IS_FEATHER (self) && name != NULL && out != NULL, FALSE);
	return _lrg_groom_field_get_vec3 (self, fields, G_N_ELEMENTS (fields), name, out);
}

/* ==========================================================================
 * Building
 * ========================================================================== */

gfloat
_lrg_feather_height (LrgFeather *self,
                     gfloat      x,
                     gfloat      y)
{
	return -self->curve * y * y - self->camber * x * x;
}

GroomV3
_lrg_feather_normal (LrgFeather *self,
                     gfloat      x,
                     gfloat      y)
{
	return gv_unit_or (gv (2.0f * self->camber * x, 2.0f * self->curve * y, 1.0f), gv (0.0f, 0.0f, 1.0f));
}

/* the colour at @y of the length, @edge 0 at the shaft and 1 at the rim;
 * @coarse for a mesh of a few rows */
static void
feather_color (LrgFeather *self,
               gfloat      y,
               gfloat      edge,
               gboolean    coarse,
               gfloat     *out)
{
	GroomV3 c;

	/* the root's colour is that of the down, which the coat hides */
	y = CLAMP (y, 0.0f, 1.0f);
	if (y < 0.5f)
		c = gv_mix (gv_load (self->base_color), gv_load (self->middle_color),
		            groom_smooth (0.0f, CLAMP (self->downy + 0.1f, 0.2f, 0.5f), y));
	else
		c = gv_mix (gv_load (self->middle_color), gv_load (self->tip_color), groom_smooth (0.5f, 1.0f, y));
	if (self->bars > 0 && self->bar_strength > 0.0f && coarse)
	{
		/* too few vertices for bars: their mean tone */
		c = gv_mix (c, gv_load (self->bar_color), self->bar_strength * self->bar_width);
	}
	else if (self->bars > 0 && self->bar_strength > 0.0f)
	{
		/* bars run along the barbs, so they sag towards the root at the shaft */
		gfloat p = (y - 0.06f * edge) * (gfloat) self->bars;
		gfloat f = p - floorf (p);
		gfloat half = self->bar_width * 0.5f;
		gfloat d = fabsf (f - 0.5f);

		c = gv_mix (c, gv_load (self->bar_color),
		            self->bar_strength * (1.0f - groom_smooth (MAX (half - 0.08f, 0.0f), half + 0.08f, d)));
	}
	gv_store (out, c);
	out[3] = 1.0f;
}

static guint
put_vertex (LrgMeshData  *mesh,
            GroomV3       p,
            GroomV3       n,
            const gfloat *color)
{
	guint  v = lrg_mesh_data_add_vertex (mesh, p.x, p.y, p.z);
	gfloat values[4];

	gv_store (values, n);
	lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, values);
	lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, v, color);
	return v;
}

static void
build_shaft (LrgFeather  *self,
             LrgMeshData *mesh,
             guint        rings)
{
	const guint sides = 4;
	guint       first = lrg_mesh_data_get_n_vertices (mesh);
	guint       i;
	guint       k;

	if (self->shaft_width <= 0.0f)
		return;
	for (i = 0; i <= rings; i++)
	{
		gfloat y = 0.96f * (gfloat) i / (gfloat) rings;
		gfloat r = 0.5f * self->shaft_width * (1.0f - 0.88f * y);
		gfloat color[4];

		gv_store (color, gv_load (self->shaft_color));
		color[3] = 1.0f;
		for (k = 0; k < sides; k++)
		{
			gfloat  a = 1.5707963f * (gfloat) k;
			GroomV3 n = gv (cosf (a), 0.0f, sinf (a));

			put_vertex (mesh, gv (r * n.x, y, _lrg_feather_height (self, 0.0f, y) + r * n.z * 0.8f), n, color);
		}
	}
	for (i = 0; i < rings; i++)
		for (k = 0; k < sides; k++)
		{
			guint a = first + i * sides + k;
			guint b = first + i * sides + (k + 1) % sides;

			lrg_mesh_data_add_quad (mesh, b, a, a + sides, b + sides);
		}
}

static LrgMeshData *
build_full (LrgFeather *self,
            guint32     seed)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	const gfloat deg = (gfloat) (G_PI / 180.0);
	gfloat       spacing = (1.0f - self->quill) / (gfloat) self->barbs;
	guint        segs = self->barb_segments;
	gint         side;
	guint        i;
	guint        j;

	lrg_mesh_data_reserve (mesh, self->barbs * (segs + 1) * 4 + 64, self->barbs * segs * 4 + 128);
	build_shaft (self, mesh, 12);
	for (side = -1; side <= 1; side += 2)
	{
		guint32 vane = lrg_hash_mix (seed ^ (side > 0 ? 0x1eadU : 0x7a11U));
		gfloat  group = 0.0f;
		guint   left = 0;

		for (i = 0; i < self->barbs; i++)
		{
			guint32  key = lrg_hash_mix (vane ^ (i * 0x9e3779b9U));
			gfloat   f = ((gfloat) i + 0.5f) / (gfloat) self->barbs;
			gfloat   y0 = self->quill + (1.0f - self->quill) * f;
			gfloat   down = self->downy > 0.0f ? 1.0f - groom_smooth (self->downy * 0.8f, self->downy, y0) : 0.0f;
			gfloat   length;
			gfloat   angle;
			gfloat   half;
			gfloat   wave = 6.2831853f * groom_rnd (key, 1);
			GroomV3  at;
			guint    row = 0;

			if (self->downy >= 1.0f)
				down = 1.0f;
			if (left == 0)
			{
				left = 3 + (guint) (groom_rnd (key, 2) * 9.0f);
				group = groom_rndn (key, 3) * self->splits * 9.0f * deg;
			}
			left--;
			length = self->width * (side > 0 ? 1.0f - self->asymmetry : 1.0f);
			length *= sqrtf (MIN (f / self->base_taper, 1.0f)) * powf (1.0f - powf (f, self->fullness), self->tip_taper) * 1.12f;
			length *= 1.0f + 0.06f * self->looseness * groom_rnd2 (key, 4) + 0.25f * down * groom_rnd2 (key, 5);
			length = MAX (length, spacing);
			angle = self->barb_angle * deg;
			/* barbs lie closer to the shaft towards the tip, which rounds it */
			angle *= 1.0f - 0.75f * powf (f, 2.0f + self->fullness);
			angle += group + groom_rndn (key, 6) * (1.0f * self->looseness + 14.0f * down) * deg;
			angle = CLAMP (angle, 2.0f * deg, 150.0f * deg);
			half = 0.5f * spacing * self->barb_width * (1.0f - 0.55f * down);

			at = gv (0.0f, y0, 0.0f);
			for (j = 0; j <= segs; j++)
			{
				gfloat  q = (gfloat) j / (gfloat) segs;
				gfloat  a = angle - self->barb_curve * deg * q * q;
				gfloat  color[4];
				gfloat  t;
				gfloat  puff;
				GroomV3 dir;
				GroomV3 across;
				GroomV3 n;
				GroomV3 pl;
				GroomV3 pr;
				guint   v;

				if (down > 0.0f)
					a += down * 0.5f * sinf (wave + 5.0f * q) * q;
				dir = gv ((gfloat) side * sinf (a), cosf (a), 0.0f);
				if (j > 0)
					at = gv_mad (at, dir, length / (gfloat) segs);
				across = gv (-dir.y, dir.x, 0.0f);   /* left of the barb */
				/* as wide as the gap between slanting barbs, pointed at the end */
				t = half * MAX (fabsf (sinf (a)), 0.5f) * (1.0f - 0.8f * q * q * q);
				puff = down * q * self->width * 0.35f * groom_rnd2 (key, 7);

				pl = gv_mad (at, across, t);
				pr = gv_mad (at, across, -t);
				pl.z = _lrg_feather_height (self, pl.x, pl.y) + puff + 0.12f * t;
				pr.z = _lrg_feather_height (self, pr.x, pr.y) + puff - 0.12f * t;
				n = _lrg_feather_normal (self, at.x, at.y);
				feather_color (self, at.y, q, FALSE, color);
				v = put_vertex (mesh, pl, gv_unit_or (gv_mad (n, across, 0.3f), n), color);
				put_vertex (mesh, pr, gv_unit_or (gv_mad (n, across, -0.3f), n), color);
				if (j > 0)
					lrg_mesh_data_add_quad (mesh, row + 1, v + 1, v, row);
				row = v;
			}
		}
	}
	return mesh;
}

/* the rectangle of a built feather, with a hair of room */
static void
measure (const LrgMeshData *full,
         gfloat            *bounds)
{
	gfloat lo[3] = { 0.0f, 0.0f, 0.0f };
	gfloat hi[3] = { 1.0f, 1.0f, 1.0f };

	lrg_mesh_data_get_bounds (full, lo, hi);
	bounds[0] = lo[0] - 0.01f;
	bounds[1] = hi[0] + 0.01f;
	bounds[2] = MIN (lo[1], 0.0f);
	bounds[3] = hi[1] + 0.01f;
}

/* a grid over the rectangle, bent like the vane */
static LrgMeshData *
build_card (LrgFeather   *self,
            const gfloat *bounds)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	const guint  rows = CLAMP (self->card_rows, 1, 16);
	const guint  columns = CLAMP (self->card_columns, 1, 8);
	const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	guint        i;
	guint        k;

	for (i = 0; i <= rows; i++)
		for (k = 0; k <= columns; k++)
		{
			gfloat y = bounds[2] + (bounds[3] - bounds[2]) * (gfloat) i / (gfloat) rows;
			gfloat x = 2 * k <= columns ? bounds[0] * (1.0f - 2.0f * (gfloat) k / (gfloat) columns) :
			           bounds[1] * (2.0f * (gfloat) k / (gfloat) columns - 1.0f);

			put_vertex (mesh, gv (x, y, _lrg_feather_height (self, x, y)), _lrg_feather_normal (self, x, y), white);
		}
	for (i = 0; i < rows; i++)
		for (k = 0; k < columns; k++)
		{
			guint a = i * (columns + 1) + k;

			lrg_mesh_data_add_quad (mesh, a, a + 1, a + columns + 2, a + columns + 1);
		}
	return mesh;
}

/* the outline of the full feather in a few sections */
static LrgMeshData *
build_simple (LrgFeather        *self,
              const LrgMeshData *full,
              const gfloat      *bounds)
{
	enum { ROWS = 6 };
	LrgMeshData  *mesh = lrg_mesh_data_new ();
	gfloat        lo[ROWS + 1];
	gfloat        hi[ROWS + 1];
	const gfloat *pos = lrg_mesh_data_get_positions (full, NULL);
	guint         n = lrg_mesh_data_get_n_vertices (full);
	gfloat        length = bounds[3] - 0.01f;
	guint         i;
	guint         k;

	for (i = 0; i <= ROWS; i++)
		lo[i] = hi[i] = 0.0f;
	for (i = 0; i < n; i++)
	{
		gint row = (gint) floorf (pos[i * 3 + 1] / length * (gfloat) ROWS + 0.5f);

		row = CLAMP (row, 0, ROWS);
		lo[row] = MIN (lo[row], pos[i * 3]);
		hi[row] = MAX (hi[row], pos[i * 3]);
	}
	for (i = 0; i <= ROWS; i++)
	{
		gfloat y = length * (gfloat) i / (gfloat) ROWS;

		/* the fluff at the root and the last barbs reach further than they fill */
		if (i == 0 || i == ROWS)
		{
			lo[i] *= 0.45f;
			hi[i] *= 0.45f;
		}
		/* loose down reaches further than it covers */
		if (y < self->downy)
		{
			lo[i] *= 0.65f;
			hi[i] *= 0.65f;
		}
		for (k = 0; k < 3; k++)
		{
			gfloat x = k == 0 ? lo[i] * 0.94f : k == 1 ? 0.0f : hi[i] * 0.94f;
			gfloat color[4];

			feather_color (self, y, k == 1 ? 0.0f : 1.0f, TRUE, color);
			put_vertex (mesh, gv (x, y, _lrg_feather_height (self, x, y)), _lrg_feather_normal (self, x, y), color);
		}
	}
	for (i = 0; i < ROWS; i++)
		for (k = 0; k < 2; k++)
		{
			guint a = i * 3 + k;

			lrg_mesh_data_add_quad (mesh, a, a + 1, a + 4, a + 3);
		}
	return mesh;
}

/* uv over the rectangle, tangents along the shaft */
static void
finish (LrgMeshData  *mesh,
        const gfloat *bounds)
{
	guint         n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat *pos = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat *nrm = lrg_mesh_data_get_normals (mesh, NULL);
	gfloat       *uv = lrg_mesh_data_edit_uvs (mesh);
	gfloat       *tan = lrg_mesh_data_edit_tangents (mesh);
	guint         i;

	for (i = 0; i < n; i++)
	{
		GroomV3 normal = gv_load (nrm + i * 3);

		uv[i * 2] = (pos[i * 3 + 1] - bounds[2]) / (bounds[3] - bounds[2]);
		uv[i * 2 + 1] = (bounds[1] - pos[i * 3]) / (bounds[1] - bounds[0]);
		gv_store (tan + i * 4, gv_unit_or (gv_reject (gv (0.0f, 1.0f, 0.0f), normal), gv_perp (normal)));
		tan[i * 4 + 3] = -1.0f;
	}
}

LrgMeshData *
lrg_feather_build (LrgFeather     *self,
                   guint32         seed,
                   LrgGroomDetail  detail)
{
	g_autoptr(LrgMeshData) full = NULL;
	LrgMeshData           *mesh;
	gfloat                 bounds[4];

	g_return_val_if_fail (LRG_IS_FEATHER (self), NULL);
	full = build_full (self, seed);
	measure (full, bounds);
	if (detail == LRG_GROOM_DETAIL_CARD)
		mesh = build_card (self, bounds);
	else if (detail == LRG_GROOM_DETAIL_SIMPLE)
		mesh = build_simple (self, full, bounds);
	else
		mesh = (LrgMeshData *) g_steal_pointer (&full);
	finish (mesh, bounds);
	return mesh;
}

gfloat *
_lrg_feather_barbs (const LrgMeshData *feather)
{
	enum { ROWS = 48 };
	guint         n = lrg_mesh_data_get_n_vertices (feather);
	const gfloat *pos = lrg_mesh_data_get_positions (feather, NULL);
	gfloat       *out = g_new0 (gfloat, MAX (n, 1));
	gfloat        lo[3];
	gfloat        hi[3];
	gfloat        edge[2][ROWS];
	guint         i;

	if (!lrg_mesh_data_get_bounds (feather, lo, hi) || hi[1] <= lo[1])
		return out;
	/* how wide each vane is along the shaft, from the vertices there */
	memset (edge, 0, sizeof edge);
	for (i = 0; i < n; i++)
	{
		gfloat  x = pos[(gsize) i * 3];
		guint   row = MIN ((guint) ((pos[(gsize) i * 3 + 1] - lo[1]) / (hi[1] - lo[1]) * ROWS), ROWS - 1U);
		gfloat *e = &edge[x < 0.0f ? 1 : 0][row];

		*e = MAX (*e, fabsf (x));
	}
	for (i = 0; i < n; i++)
	{
		gfloat x = pos[(gsize) i * 3];
		guint  row = MIN ((guint) ((pos[(gsize) i * 3 + 1] - lo[1]) / (hi[1] - lo[1]) * ROWS), ROWS - 1U);
		gfloat e = edge[x < 0.0f ? 1 : 0][row];

		out[i] = e > 0.0f ? fabsf (x) / e : 0.0f;
	}
	return out;
}

void
_lrg_groom_paint (LrgMeshData          *mesh,
                  LrgProceduralTexture *texture,
                  const gfloat         *barb,
                  const gfloat         *shaft,
                  const gfloat         *random)
{
	static const gchar *const names[3] = { "barb", "shaft", "random" };
	const gfloat             *values[3];
	g_autoptr(GError)         error = NULL;
	guint                     n = lrg_mesh_data_get_n_vertices (mesh);
	guint                     k;

	if (n == 0)
		return;
	values[0] = barb;
	values[1] = shaft;
	values[2] = random;
	for (k = 0; k < 3; k++)
		if (values[k] != NULL)
			lrg_mesh_data_set_layer (mesh, names[k], 1, values[k], n);
		else
			lrg_mesh_data_add_layer (mesh, names[k], 1, 0.0f);
	if (!lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.0f, FALSE, &error))
		g_warning ("The texture of a groom layer: %s", error->message);
	for (k = 0; k < 3; k++)
		lrg_mesh_data_remove_layer (mesh, names[k]);
}

void
_lrg_feather_paint (LrgMeshData          *feather,
                    LrgProceduralTexture *texture,
                    guint32               key)
{
	guint              n = lrg_mesh_data_get_n_vertices (feather);
	const gfloat      *uv = lrg_mesh_data_get_uvs (feather, NULL);
	g_autofree gfloat *barb = _lrg_feather_barbs (feather);
	g_autofree gfloat *shaft = g_new (gfloat, MAX (n, 1));
	g_autofree gfloat *random = g_new (gfloat, MAX (n, 1));
	guint              i;

	for (i = 0; i < n; i++)
	{
		shaft[i] = uv[(gsize) i * 2];
		random[i] = groom_rnd (lrg_hash_mix (key), 60);
	}
	_lrg_groom_paint (feather, texture, barb, shaft, random);
}

GrlImage *
_lrg_feather_bake_atlas (LrgFeather *self,
                         guint32     seed,
                         guint       variants,
                         guint       width,
                         guint       row_height,
                         LrgProceduralTexture *texture,
                         gfloat     *out_bounds)
{
	const guint        s = GROOM_SUPERSAMPLE;
	g_autofree guint8 *rgba = g_new0 (guint8, (gsize) width * row_height * variants * 4);
	guint              i;

	for (i = 0; i < variants; i++)
	{
		g_autoptr(LrgMeshData) full = build_full (self, seed + i);
		g_autofree gfloat     *samples = g_new0 (gfloat, (gsize) width * s * row_height * s * 4);
		gfloat                 bounds[4];

		measure (full, bounds);
		if (texture != NULL)
		{
			finish (full, bounds);
			_lrg_feather_paint (full, texture, seed + i);
		}
		_lrg_groom_raster (full, bounds, samples, width * s, row_height * s);
		_lrg_groom_resolve (samples, width, row_height, rgba + (gsize) i * row_height * width * 4, width * 4);
		if (out_bounds != NULL)
			memcpy (out_bounds + (gsize) i * 4, bounds, sizeof bounds);
	}
	return grl_image_new_from_pixels ((gint) width, (gint) (row_height * variants),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
}

GrlImage *
lrg_feather_bake_texture (LrgFeather *self,
                          guint32     seed,
                          guint       width,
                          guint       height)
{
	g_return_val_if_fail (LRG_IS_FEATHER (self), NULL);
	width = CLAMP (width, 16, 4096);
	height = CLAMP (height, 8, GROOM_MAX_ROW);
	return _lrg_feather_bake_atlas (self, seed, 1, width, height, NULL, NULL);
}
