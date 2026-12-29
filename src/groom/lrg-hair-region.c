/* lrg-hair-region.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Where a place of a head begins and ends is said in degrees round the head and above the
 * middle of the skull, as its hairline is, so it fits a head of any size.
 */

#include "config.h"

#include <math.h>

#include "lrg-groom-private.h"
#include "lrg-hair-style-private.h"

GType
lrg_hair_place_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_HAIR_PLACE_ALL, "LRG_HAIR_PLACE_ALL", "all" },
			{ LRG_HAIR_PLACE_FRONT, "LRG_HAIR_PLACE_FRONT", "front" },
			{ LRG_HAIR_PLACE_TOP, "LRG_HAIR_PLACE_TOP", "top" },
			{ LRG_HAIR_PLACE_CROWN, "LRG_HAIR_PLACE_CROWN", "crown" },
			{ LRG_HAIR_PLACE_SIDES, "LRG_HAIR_PLACE_SIDES", "sides" },
			{ LRG_HAIR_PLACE_LEFT, "LRG_HAIR_PLACE_LEFT", "left" },
			{ LRG_HAIR_PLACE_RIGHT, "LRG_HAIR_PLACE_RIGHT", "right" },
			{ LRG_HAIR_PLACE_BACK, "LRG_HAIR_PLACE_BACK", "back" },
			{ LRG_HAIR_PLACE_NAPE, "LRG_HAIR_PLACE_NAPE", "nape" },
			{ LRG_HAIR_PLACE_UPPER, "LRG_HAIR_PLACE_UPPER", "upper" },
			{ LRG_HAIR_PLACE_LEFT_HALF, "LRG_HAIR_PLACE_LEFT_HALF", "left-half" },
			{ LRG_HAIR_PLACE_RIGHT_HALF, "LRG_HAIR_PLACE_RIGHT_HALF", "right-half" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgHairPlace", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

/* 1 from @from on, over @soft */
static gfloat
over (gfloat at,
      gfloat from,
      gfloat soft)
{
	return groom_smooth (from - 0.5f * soft, from + 0.5f * soft, at);
}

/* How much a direction from the middle of the skull is of @place: @round degrees from the front,
 * to the right above 0, @high above the middle, @side how far it goes to the right, -1 .. 1.
 * Where the places begin is a guess that fits the heads of the examples. */
gfloat
_lrg_hair_place_weight (LrgHairPlace place,
                        gfloat       round,
                        gfloat       high,
                        gfloat       side,
                        gfloat       soft)
{
	const gfloat away = fabsf (round), s = MAX (soft, 0.5f);
	const gfloat beside = over (away, 48.0f, s) * (1.0f - over (away, 128.0f, s)) * (1.0f - over (high, 46.0f, s));
	/* 1 degree of @soft is as wide there as 1 / 57 of the skull */
	const gfloat right = groom_smooth (-0.0087f * s, 0.0087f * s, side);

	switch (place)
	{
	case LRG_HAIR_PLACE_ALL:        return 1.0f;
	case LRG_HAIR_PLACE_FRONT:      return (1.0f - over (away, 52.0f, s)) * (1.0f - over (high, 66.0f, s));
	case LRG_HAIR_PLACE_TOP:        return over (high, 46.0f, s);
	case LRG_HAIR_PLACE_CROWN:      return over (high, 34.0f, s) * over (away, 125.0f, s) * (1.0f - over (high, 74.0f, s));
	case LRG_HAIR_PLACE_SIDES:      return beside;
	case LRG_HAIR_PLACE_LEFT:       return beside * (1.0f - right);
	case LRG_HAIR_PLACE_RIGHT:      return beside * right;
	case LRG_HAIR_PLACE_BACK:       return over (away, 112.0f, s) * (1.0f - over (high, 46.0f, s));
	case LRG_HAIR_PLACE_NAPE:       return over (away, 112.0f, s) * (1.0f - over (high, -14.0f, s));
	case LRG_HAIR_PLACE_UPPER:      return over (high, 14.0f, s);
	case LRG_HAIR_PLACE_LEFT_HALF:  return 1.0f - right;
	case LRG_HAIR_PLACE_RIGHT_HALF: return right;
	default:                        return 0.0f;
	}
}

/* ==========================================================================
 * LrgHairRegion
 * ========================================================================== */

#define F(member) G_STRUCT_OFFSET (LrgHairRegion, member)

static const GroomField region_fields[] = {
	{ "place", GROOM_FIELD_ENUM, F (place), 0, 0, LRG_HAIR_PLACE_SIDES, 0, 0, lrg_hair_place_get_type, "Where it is different" },
	{ "soft", GROOM_FIELD_FLOAT, F (soft), 0, 60, 14, 0, 0, NULL, "Degrees over which it passes into what is beside it" },
	{ "length", GROOM_FIELD_FLOAT, F (length), -1, 2, -1, 0, 0, NULL, "m that hair is long there, 0.003 as shaved; -1: as the style has it" },
	{ "volume", GROOM_FIELD_FLOAT, F (volume), -1, 0.2, -1, 0, 0, NULL, "m that it lies above the head; -1: as the style has it" },
	{ "lift", GROOM_FIELD_FLOAT, F (lift), -1, 89, -1, 0, 0, NULL, "Degrees at which it leaves the skin; -1: as the style has it" },
	{ "turn", GROOM_FIELD_FLOAT, F (turn), -180, 180, 0, 0, 0, NULL, "Degrees that it is combed further back, on both sides; below 0 forwards" },
	{ "color", GROOM_FIELD_VEC3, F (color), 0, 1, 0.25, 0.15, 0.07, NULL, "Linear colour of it" },
	{ "color-amount", GROOM_FIELD_FLOAT, F (color_amount), 0, 1, 0, 0, 0, NULL, "How much it has that colour" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgHairRegion, lrg_hair_region, G_TYPE_OBJECT)

static void
lrg_hair_region_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (region_fields))
		_lrg_groom_field_get (object, &region_fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_hair_region_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (region_fields))
		_lrg_groom_field_set (object, &region_fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_hair_region_class_init (LrgHairRegionClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_hair_region_get_property;
	object_class->set_property = lrg_hair_region_set_property;
	_lrg_groom_fields_install (object_class, region_fields, G_N_ELEMENTS (region_fields), 1);
}

static void
lrg_hair_region_init (LrgHairRegion *self)
{
	_lrg_groom_fields_init (self, region_fields, G_N_ELEMENTS (region_fields));
}

LrgHairRegion *
lrg_hair_region_new (LrgHairPlace place)
{
	return (LrgHairRegion *) g_object_new (LRG_TYPE_HAIR_REGION, "place", place, NULL);
}

/* ==========================================================================
 * LrgHairTie
 * ========================================================================== */

#define F(member) G_STRUCT_OFFSET (LrgHairTie, member)

static const GroomField tie_fields[] = {
	{ "takes", GROOM_FIELD_ENUM, F (takes), 0, 0, LRG_HAIR_PLACE_ALL, 0, 0, lrg_hair_place_get_type, "Which hair it holds" },
	{ "kind", GROOM_FIELD_ENUM, F (kind), 0, 0, LRG_GROOM_TIED_TAIL, 0, 0, lrg_groom_tied_get_type, "A tail, a braid or a bun" },
	{ "height", GROOM_FIELD_FLOAT, F (height), 0, 1, 0.4, 0, 0, NULL, "Where it is tied: 0 at the nape, 1 on the crown" },
	{ "side", GROOM_FIELD_FLOAT, F (side), -150, 150, 0, 0, 0, NULL, "Degrees from the back to the right; below 0 to the left" },
	{ "length", GROOM_FIELD_FLOAT, F (length), 0.02, 1, 0.32, 0, 0, NULL, "m from there on" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.005, 0.3, 0.045, 0, 0, NULL, "m across where a tail is widest" },
	{ "band-width", GROOM_FIELD_FLOAT, F (band_width), 0, 0.05, 0.005, 0, 0, NULL, "m of the band round it; 0: none" },
	{ "band-color", GROOM_FIELD_VEC3, F (band_color), 0, 1, 0.012, 0.012, 0.014, NULL, "Linear colour of the band" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgHairTie, lrg_hair_tie, G_TYPE_OBJECT)

static void
lrg_hair_tie_get_property (GObject    *object,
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
lrg_hair_tie_set_property (GObject      *object,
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
lrg_hair_tie_class_init (LrgHairTieClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_hair_tie_get_property;
	object_class->set_property = lrg_hair_tie_set_property;
	_lrg_groom_fields_install (object_class, tie_fields, G_N_ELEMENTS (tie_fields), 1);
}

static void
lrg_hair_tie_init (LrgHairTie *self)
{
	_lrg_groom_fields_init (self, tie_fields, G_N_ELEMENTS (tie_fields));
}

LrgHairTie *
lrg_hair_tie_new (LrgHairPlace takes,
                  LrgGroomTied kind)
{
	return (LrgHairTie *) g_object_new (LRG_TYPE_HAIR_TIE, "takes", takes, "kind", kind, NULL);
}

const GroomField *
_lrg_hair_region_fields (guint *n)
{
	*n = G_N_ELEMENTS (region_fields);
	return region_fields;
}

const GroomField *
_lrg_hair_tie_fields (guint *n)
{
	*n = G_N_ELEMENTS (tie_fields);
	return tie_fields;
}
