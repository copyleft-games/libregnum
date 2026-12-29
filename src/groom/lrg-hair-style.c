/* lrg-hair-style.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lays hair on a head.  The hairline is known by the angles at which one sees it from the
 * middle of the skull; from each place above it a guide is led as hair goes: over the skull,
 * on top of what grows further down, then by its weight, or to where it is tied.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-groom-private.h"
#include "lrg-hair-style-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-registry.h"
#include "../substance/lrg-substance-private.h"

#define GUIDES   (520u)      /* directions looked at round the skull */
#define DEG      (0.017453293f)
#define STEP     (0.006f)    /* m */
#define LONGEST  (1.2f)      /* m */
#define SITS     (0.045f)    /* m in which gravity turns a tail down: (E I / weight)^(1/3) of a hair, Goldstein and others 2012 */
#define LINE     (260u)      /* most points of a guide on its way */

GType
lrg_hair_fall_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_HAIR_FALL_DOWN, "LRG_HAIR_FALL_DOWN", "down" },
			{ LRG_HAIR_FALL_BACK, "LRG_HAIR_FALL_BACK", "back" },
			{ LRG_HAIR_FALL_TAIL, "LRG_HAIR_FALL_TAIL", "tail" },
			{ LRG_HAIR_FALL_BRAID, "LRG_HAIR_FALL_BRAID", "braid" },
			{ LRG_HAIR_FALL_BUN, "LRG_HAIR_FALL_BUN", "bun" },
			{ LRG_HAIR_FALL_BEARD, "LRG_HAIR_FALL_BEARD", "beard" },
			{ LRG_HAIR_FALL_BROWS, "LRG_HAIR_FALL_BROWS", "brows" },
			{ 0, NULL, NULL }
		};
		GType type = g_enum_register_static ("LrgHairFall", values);

		g_once_init_leave (&type_id, type);
	}
	return (GType) type_id;
}

struct _LrgHairStyle
{
	GObject  parent_instance;
	gchar   *name;
	gchar   *title;
	gint     fall;
	gfloat   ends_round;
	gfloat   tail_width;
	gfloat   band_width;
	gfloat   band_color[3];
	gfloat   lock_size;
	gfloat   lock_stray;
	gfloat   tips;
	gfloat   stray;
	gfloat   body;
	gfloat   ends;
	gfloat   part;
	gfloat   part_slant;
	gfloat   part_zigzag;
	gfloat   sweep;
	gfloat   layers;
	gfloat   volume;
	gfloat   lift;
	gfloat   fringe;
	gfloat   fringe_length;
	gfloat   top_length;
	gfloat   side_length;
	gfloat   tie_height;
	gfloat   tail_length;
	gfloat   wave;
	gfloat   wave_length;
	gfloat   wave_random;
	gfloat   clump;
	gfloat   clump_size;
	gfloat   frizz;
	gfloat   hold;
	guint    strands;
	gfloat   width;
	guint    segments;
	gfloat   root_color[3];
	gfloat   tip_color[3];
	gfloat   color_random;
	gfloat   streaks;
	gfloat   streak_color[3];
	gfloat   moustache;
	gfloat   roughness;
	guint    seed;

	gchar        *from;       /* what it is built on, as it is written */
	LrgHairStyle *base;       /* that one; nullable */
	GListStore   *regions;    /* LrgHairRegion */
	GListStore   *ties;       /* LrgHairTie */
	guint64       said;       /* by field: it says that itself */
};

#define F(member) G_STRUCT_OFFSET (LrgHairStyle, member)

static const GroomField fields[] = {
	{ "name", GROOM_FIELD_STRING, F (name), 0, 0, 0, 0, 0, NULL, "What it is asked for by" },
	{ "title", GROOM_FIELD_STRING, F (title), 0, 0, 0, 0, 0, NULL, "What it is called" },
	{ "fall", GROOM_FIELD_ENUM, F (fall), 0, 0, LRG_HAIR_FALL_DOWN, 0, 0, lrg_hair_fall_get_type, "Where hair goes" },
	{ "ends", GROOM_FIELD_FLOAT, F (ends), 0.02, 2, 0.36, 0, 0, NULL, "m below the top of the head at which it is cut" },
	{ "ends-round", GROOM_FIELD_FLOAT, F (ends_round), -0.5, 0.5, 0, 0, 0, NULL, "m that it is cut shorter in front than at the back" },
	{ "part", GROOM_FIELD_FLOAT, F (part), -1, 1, 0, 0, 0, NULL, "Where it is parted: 0 the middle, 1 above the right ear" },
	{ "part-slant", GROOM_FIELD_FLOAT, F (part_slant), -2, 2, 0, 0, 0, NULL, "How much farther to the right it ends than it begins" },
	{ "part-zigzag", GROOM_FIELD_FLOAT, F (part_zigzag), 0, 0.03, 0, 0, 0, NULL, "m that it goes to and fro" },
	{ "sweep", GROOM_FIELD_FLOAT, F (sweep), -1, 1, 0.35, 0, 0, NULL, "How far it is combed out of the face" },
	{ "layers", GROOM_FIELD_FLOAT, F (layers), 0, 1, 0.15, 0, 0, NULL, "How much shorter hair from the top is; 0: all ends at one height" },
	{ "volume", GROOM_FIELD_FLOAT, F (volume), 0, 0.2, 0.016, 0, 0, NULL, "m that the hair from the top lies above the head" },
	{ "lift", GROOM_FIELD_FLOAT, F (lift), 0, 85, 30, 0, 0, NULL, "Degrees at which it leaves the skin" },
	{ "fringe", GROOM_FIELD_FLOAT, F (fringe), 0, 1, 0, 0, 0, NULL, "How wide a fringe is, 1: from temple to temple" },
	{ "fringe-length", GROOM_FIELD_FLOAT, F (fringe_length), 0.01, 0.3, 0.06, 0, 0, NULL, "m that it hangs below the hairline" },
	{ "top-length", GROOM_FIELD_FLOAT, F (top_length), 0.003, 1, 0.09, 0, 0, NULL, "Length on top of hair that is combed back" },
	{ "side-length", GROOM_FIELD_FLOAT, F (side_length), 0.003, 1, 0.03, 0, 0, NULL, "And at the sides" },
	{ "tie-height", GROOM_FIELD_FLOAT, F (tie_height), 0, 1, 0.4, 0, 0, NULL, "Where it is tied: 0 at the nape, 1 on the crown" },
	{ "tail-length", GROOM_FIELD_FLOAT, F (tail_length), 0.02, 1, 0.32, 0, 0, NULL, "m from there on" },
	{ "tail-width", GROOM_FIELD_FLOAT, F (tail_width), 0.005, 0.3, 0.05, 0, 0, NULL, "m across where a tail is widest" },
	{ "band-width", GROOM_FIELD_FLOAT, F (band_width), 0, 0.05, 0.006, 0, 0, NULL, "m of the band round the tie of a tail; 0: none" },
	{ "band-color", GROOM_FIELD_VEC3, F (band_color), 0, 1, 0.012, 0.012, 0.014, NULL, "Linear colour of the band" },
	{ "wave", GROOM_FIELD_FLOAT, F (wave), 0, 0.05, 0, 0, 0, NULL, "m that a wave or a curl swings out" },
	{ "wave-length", GROOM_FIELD_FLOAT, F (wave_length), 0.005, 1, 0.1, 0, 0, NULL, "m from wave to wave" },
	{ "wave-random", GROOM_FIELD_FLOAT, F (wave_random), 0, 1, 0.12, 0, 0, NULL, "0: whole locks wave together, 1: each hair" },
	{ "clump", GROOM_FIELD_FLOAT, F (clump), 0, 1, 0.45, 0, 0, NULL, "How far ends gather into locks" },
	{ "clump-size", GROOM_FIELD_FLOAT, F (clump_size), 0, 0.2, 0.014, 0, 0, NULL, "m between locks" },
	{ "lock-size", GROOM_FIELD_FLOAT, F (lock_size), 0, 0.3, 0.034, 0, 0, NULL, "m between large locks, of which the others are parts; 0: none" },
	{ "lock-stray", GROOM_FIELD_FLOAT, F (lock_stray), 0, 0.1, 0.008, 0, 0, NULL, "m that a large lock goes its own way, over and under others" },
	{ "tips", GROOM_FIELD_FLOAT, F (tips), 0, 0.9, 0.14, 0, 0, NULL, "How uneven the ends are, as a part of the length" },
	{ "stray", GROOM_FIELD_FLOAT, F (stray), 0, 0.1, 0.014, 0, 0, NULL, "m that the few hairs stand off that belong to no lock" },
	{ "frizz", GROOM_FIELD_FLOAT, F (frizz), 0, 0.05, 0.001, 0, 0, NULL, "m that single hairs stray" },
	{ "hold", GROOM_FIELD_FLOAT, F (hold), 0, 20, 0, 0, 0, NULL, "What a product does: draws hair back to the style, by its weight" },
	{ "strands", GROOM_FIELD_UINT, F (strands), 100, 500000, 34000, 0, 0, NULL, "Strands that are drawn" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.00002, 0.01, 0.00045, 0, 0, NULL, "Their width, m; a hair has 0.00007" },
	{ "segments", GROOM_FIELD_UINT, F (segments), 4, 128, 24, 0, 0, NULL, "Pieces of a strand" },
	{ "root-color", GROOM_FIELD_VEC3, F (root_color), 0, 1, 0.016, 0.0075, 0.0038, NULL, "Linear colour at the root" },
	{ "tip-color", GROOM_FIELD_VEC3, F (tip_color), 0, 1, 0.038, 0.018, 0.0085, NULL, "At the tip" },
	{ "color-random", GROOM_FIELD_FLOAT, F (color_random), 0, 1, 0.22, 0, 0, NULL, "How much hairs differ in brightness" },
	{ "streaks", GROOM_FIELD_FLOAT, F (streaks), 0, 1, 0, 0, 0, NULL, "Which part of the locks has another colour" },
	{ "streak-color", GROOM_FIELD_VEC3, F (streak_color), 0, 1, 0.30, 0.19, 0.09, NULL, "Linear colour of those" },
	{ "moustache", GROOM_FIELD_FLOAT, F (moustache), 0, 0.2, 0.012, 0, 0, NULL, "Length of the hair on the lip of a beard; 0: none" },
	{ "roughness", GROOM_FIELD_FLOAT, F (roughness), 0, 1, 0.42, 0, 0, NULL, "0.3 shines, 0.6 is dull" },
	{ "body", GROOM_FIELD_FLOAT, F (body), 0, 1, 1, 0, 0, NULL, "How much it is lit as one body, dark between its locks" },
	{ "seed", GROOM_FIELD_UINT, F (seed), 0, G_MAXUINT32, 1, 0, 0, NULL, "Another one gives another head of the same style" },
};

#undef F

G_STATIC_ASSERT (G_N_ELEMENTS (fields) < 64);

enum
{
	PROP_FROM = G_N_ELEMENTS (fields) + 1,
	PROP_REGIONS,
	PROP_TIES
};

G_DEFINE_FINAL_TYPE (LrgHairStyle, lrg_hair_style, G_TYPE_OBJECT)

static void
lrg_hair_style_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgHairStyle *self = LRG_HAIR_STYLE (object);

	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_get (object, &fields[prop_id - 1], value);
	else if (prop_id == PROP_FROM)
		g_value_set_string (value, self->from);
	else if (prop_id == PROP_REGIONS)
		g_value_set_object (value, self->regions);
	else if (prop_id == PROP_TIES)
		g_value_set_object (value, self->ties);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_hair_style_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgHairStyle *self = LRG_HAIR_STYLE (object);

	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
	{
		self->said |= G_GUINT64_CONSTANT (1) << (prop_id - 1);
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
	}
	else if (prop_id == PROP_FROM)
	{
		g_free (self->from);
		self->from = g_value_dup_string (value);
	}
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_hair_style_finalize (GObject *object)
{
	LrgHairStyle *self = LRG_HAIR_STYLE (object);

	g_free (self->from);
	g_clear_object (&self->base);
	g_object_unref (self->regions);
	g_object_unref (self->ties);
	_lrg_groom_fields_clear (object, fields, G_N_ELEMENTS (fields));
	G_OBJECT_CLASS (lrg_hair_style_parent_class)->finalize (object);
}

static void
install_list (GObjectClass *klass,
              guint         id,
              const gchar  *name,
              GType         item_type)
{
	GParamSpec *spec = g_param_spec_object (name, NULL, NULL, G_TYPE_LIST_MODEL, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	lrg_data_loader_set_param_item_type (spec, item_type);
	g_object_class_install_property (klass, id, spec);
}

static void
lrg_hair_style_class_init (LrgHairStyleClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_hair_style_get_property;
	object_class->set_property = lrg_hair_style_set_property;
	object_class->finalize = lrg_hair_style_finalize;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
	/**
	 * LrgHairStyle:from:
	 *
	 * What it is built on: a preset, another style of the same file or `FILE#NAME`.  Those
	 * who load a file look for it; in code lrg_hair_style_set_base() does it.
	 *
	 * Since: 0.45
	 */
	g_object_class_install_property (object_class, PROP_FROM, g_param_spec_string ("from", NULL, "What it is built on", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	/**
	 * LrgHairStyle:regions:
	 *
	 * What is different at places of the head.
	 *
	 * Since: 0.45
	 */
	install_list (object_class, PROP_REGIONS, "regions", LRG_TYPE_HAIR_REGION);
	/**
	 * LrgHairStyle:ties:
	 *
	 * Hair that is tied up, at several places.
	 *
	 * Since: 0.45
	 */
	install_list (object_class, PROP_TIES, "ties", LRG_TYPE_HAIR_TIE);
}

static void
lrg_hair_style_init (LrgHairStyle *self)
{
	self->regions = g_list_store_new (LRG_TYPE_HAIR_REGION);
	self->ties = g_list_store_new (LRG_TYPE_HAIR_TIE);
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
}

LrgHairStyle *
lrg_hair_style_new (void)
{
	return (LrgHairStyle *) g_object_new (LRG_TYPE_HAIR_STYLE, NULL);
}

/* ---- lists ---- */

static gpointer
copy_part (gpointer part)
{
	guint             n;
	const GroomField *of = LRG_IS_HAIR_TIE (part) ? _lrg_hair_tie_fields (&n) : _lrg_hair_region_fields (&n);
	gpointer          copy = g_object_new (G_OBJECT_TYPE (part), NULL);

	_lrg_groom_fields_copy (copy, part, of, n);
	return copy;
}

static void
copy_list (GListStore *to,
           GListStore *from)
{
	guint i;

	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (from)); i++)
	{
		g_autoptr(GObject) part = g_list_model_get_item (G_LIST_MODEL (from), i);
		g_autoptr(GObject) copy = copy_part (part);

		g_list_store_append (to, copy);
	}
}

void
lrg_hair_style_add_region (LrgHairStyle  *self,
                           LrgHairRegion *region)
{
	guint i;

	g_return_if_fail (LRG_IS_HAIR_STYLE (self) && LRG_IS_HAIR_REGION (region));
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->regions)); i++)
	{
		g_autoptr(LrgHairRegion) other = g_list_model_get_item (G_LIST_MODEL (self->regions), i);

		if (other->place == region->place)
		{
			gpointer one = region;

			g_list_store_splice (self->regions, i, 1, &one, 1);
			return;
		}
	}
	g_list_store_append (self->regions, region);
}

GListModel *
lrg_hair_style_get_regions (LrgHairStyle *self)
{
	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self), NULL);
	return G_LIST_MODEL (self->regions);
}

void
lrg_hair_style_add_tie (LrgHairStyle *self,
                        LrgHairTie   *tie)
{
	g_return_if_fail (LRG_IS_HAIR_STYLE (self) && LRG_IS_HAIR_TIE (tie));
	g_list_store_append (self->ties, tie);
}

GListModel *
lrg_hair_style_get_ties (LrgHairStyle *self)
{
	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self), NULL);
	return G_LIST_MODEL (self->ties);
}

void
lrg_hair_style_clear (LrgHairStyle *self,
                      gboolean      regions,
                      gboolean      ties)
{
	g_return_if_fail (LRG_IS_HAIR_STYLE (self));
	if (regions)
		g_list_store_remove_all (self->regions);
	if (ties)
		g_list_store_remove_all (self->ties);
}

/* ---- styles built on styles ---- */

#define NAMES (2u)     /* name and title are always one's own */

gboolean
_lrg_hair_style_says (LrgHairStyle *self,
                      const gchar  *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].name, property) == 0)
			return (self->said >> i & 1u) != 0;
	return FALSE;
}

/* whether two of the same kind say the same in one field */
static gboolean
same_field (gconstpointer     a,
            gconstpointer     b,
            const GroomField *f)
{
	const guint8 *x = (const guint8 *) a + f->offset, *y = (const guint8 *) b + f->offset;

	if (f->kind == GROOM_FIELD_STRING)
		return g_strcmp0 (*(gchar *const *) x, *(gchar *const *) y) == 0;
	return memcmp (x, y, f->kind == GROOM_FIELD_VEC3 ? 3 * sizeof (gfloat) : sizeof (gfloat)) == 0;
}

void
lrg_hair_style_set_base (LrgHairStyle *self,
                         const gchar  *from,
                         LrgHairStyle *base)
{
	guint i;

	g_return_if_fail (LRG_IS_HAIR_STYLE (self) && (base == NULL || LRG_IS_HAIR_STYLE (base)) && base != self);
	/* @from may be the one that is there */
	{
		gchar *text = g_strdup (from);

		g_free (self->from);
		self->from = text;
	}
	g_clear_object (&self->base);
	if (base == NULL)
		return;
	self->base = lrg_hair_style_copy (base);
	for (i = NAMES; i < G_N_ELEMENTS (fields); i++)
		if ((self->said >> i & 1u) == 0)
			_lrg_groom_fields_copy (self, base, &fields[i], 1);
	/* regions add up, and one for the same place takes the place of the other; ties are all
	 * of one or all of the other */
	{
		g_autoptr(GListStore) own = g_object_ref (self->regions);

		self->regions = g_list_store_new (LRG_TYPE_HAIR_REGION);
		copy_list (self->regions, base->regions);
		for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (own)); i++)
		{
			g_autoptr(LrgHairRegion) one = g_list_model_get_item (G_LIST_MODEL (own), i);

			lrg_hair_style_add_region (self, one);
		}
		g_object_unref (own);
	}
	if (g_list_model_get_n_items (G_LIST_MODEL (self->ties)) == 0)
		copy_list (self->ties, base->ties);
}

LrgHairStyle *
lrg_hair_style_copy (LrgHairStyle *self)
{
	LrgHairStyle *copy;

	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self), NULL);
	copy = lrg_hair_style_new ();
	_lrg_groom_fields_copy (copy, self, fields, G_N_ELEMENTS (fields));
	copy_list (copy->regions, self->regions);
	copy_list (copy->ties, self->ties);
	copy->from = g_strdup (self->from);
	copy->base = self->base != NULL ? g_object_ref (self->base) : NULL;
	copy->said = self->said;
	return copy;
}

/* ==========================================================================
 * Files: a list of styles
 * ========================================================================== */

#define HAIR_TYPE_STYLES (hair_styles_get_type ())
G_DECLARE_FINAL_TYPE (HairStyles, hair_styles, HAIR, STYLES, GObject)

struct _HairStyles
{
	GObject     parent_instance;
	GListStore *styles;
};

G_DEFINE_FINAL_TYPE (HairStyles, hair_styles, G_TYPE_OBJECT)

static void
hair_styles_get_property (GObject    *object,
                          guint       prop_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
	if (prop_id == 1)
		g_value_set_object (value, HAIR_STYLES (object)->styles);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
hair_styles_finalize (GObject *object)
{
	g_object_unref (HAIR_STYLES (object)->styles);
	G_OBJECT_CLASS (hair_styles_parent_class)->finalize (object);
}

static void
hair_styles_class_init (HairStylesClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamSpec   *spec = g_param_spec_object ("styles", NULL, NULL, G_TYPE_LIST_MODEL, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	object_class->get_property = hair_styles_get_property;
	object_class->finalize = hair_styles_finalize;
	lrg_data_loader_set_param_item_type (spec, LRG_TYPE_HAIR_STYLE);
	g_object_class_install_property (object_class, 1, spec);
}

static void
hair_styles_init (HairStyles *self)
{
	self->styles = g_list_store_new (LRG_TYPE_HAIR_STYLE);
}

static gchar *        preset_file (void);
static LrgHairStyle * load        (const gchar  *path,
                                   const gchar  *name,
                                   guint         deep,
                                   GError      **error);

static LrgDataLoader *
new_loader (void)
{
	g_autoptr(LrgRegistry)  registry = lrg_registry_new ();
	LrgDataLoader          *loader = lrg_data_loader_new ();

	lrg_registry_register (registry, "hair-styles", HAIR_TYPE_STYLES);
	lrg_registry_register (registry, "hair-style", LRG_TYPE_HAIR_STYLE);
	lrg_registry_register (registry, "hair-region", LRG_TYPE_HAIR_REGION);
	lrg_registry_register (registry, "hair-tie", LRG_TYPE_HAIR_TIE);
	lrg_data_loader_set_registry (loader, registry);
	return loader;
}

#define DEEPEST (8u)      /* styles that are built on each other */

/* @folder: where names of files begin, nullable */
static LrgHairStyle *
pick (HairStyles   *all,
      const gchar  *source,
      const gchar  *folder,
      const gchar  *name,
      guint         deep,
      GError      **error)
{
	const guint             n = g_list_model_get_n_items (G_LIST_MODEL (all->styles));
	g_autoptr(LrgHairStyle) found = NULL;
	g_autoptr(LrgHairStyle) base = NULL;
	guint                   i, k;

	for (i = 0; i < n && found == NULL; i++)
	{
		g_autoptr(LrgHairStyle) one = (LrgHairStyle *) g_list_model_get_item (G_LIST_MODEL (all->styles), i);
		const gchar            *problem = _lrg_groom_fields_problem (one);

		for (k = 0; problem == NULL && k < g_list_model_get_n_items (G_LIST_MODEL (one->regions)) + g_list_model_get_n_items (G_LIST_MODEL (one->ties)); k++)
		{
			const guint        regions = g_list_model_get_n_items (G_LIST_MODEL (one->regions));
			g_autoptr(GObject) part = k < regions ? g_list_model_get_item (G_LIST_MODEL (one->regions), k) : g_list_model_get_item (G_LIST_MODEL (one->ties), k - regions);

			problem = _lrg_groom_fields_problem (part);
			if (problem != NULL)
			{
				g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /styles/%u/%s/%u/%s", source, i, k < regions ? "regions" : "ties", k < regions ? k : k - regions, problem);
				return NULL;
			}
		}
		if (problem != NULL)
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /styles/%u/%s", source, i, problem);
			return NULL;
		}
		if (name == NULL || g_strcmp0 (one->name, name) == 0)
			found = (LrgHairStyle *) g_steal_pointer (&one);
	}
	if (found == NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: there is no hair style \"%s\"", source, name != NULL ? name : "");
		return NULL;
	}
	if (found->from == NULL || *found->from == '\0' || found->base != NULL)
		return (LrgHairStyle *) g_steal_pointer (&found);
	if (deep >= DEEPEST)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: \"%s\" is built on itself, or on more than %u others", source, found->name != NULL ? found->name : "", DEEPEST);
		return NULL;
	}
	if (strchr (found->from, '#') != NULL)
	{
		const gchar      *hash = strrchr (found->from, '#');
		g_autofree gchar *file = g_strndup (found->from, (gsize) (hash - found->from));
		g_autofree gchar *path = folder != NULL && !g_path_is_absolute (file) ? g_build_filename (folder, file, NULL) : g_strdup (file);

		base = load (path, hash + 1, deep + 1, error);
	}
	else
	{
		const gchar *bare = g_str_has_prefix (found->from, "style:") ? found->from + strlen ("style:") : found->from;
		gboolean     here = FALSE;

		/* one of the same file, but not itself: "bob" may be built on the preset "bob" */
		for (i = 0; i < n && !here && bare == found->from; i++)
		{
			g_autoptr(LrgHairStyle) one = (LrgHairStyle *) g_list_model_get_item (G_LIST_MODEL (all->styles), i);

			here = one != found && g_strcmp0 (one->name, bare) == 0;
		}
		if (here)
			base = pick (all, source, folder, bare, deep + 1, error);
		else
		{
			g_autofree gchar *path = preset_file ();

			if (path == NULL)
				g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "The hair styles of the engine are not there (data/hair/styles.hair.yaml)");
			else
				base = load (path, bare, deep + 1, error);
		}
	}
	if (base == NULL)
	{
		g_prefix_error (error, "%s: \"%s\" is built on \"%s\": ", source, found->name != NULL ? found->name : "", found->from);
		return NULL;
	}
	lrg_hair_style_set_base (found, found->from, base);
	return (LrgHairStyle *) g_steal_pointer (&found);
}

static LrgHairStyle *
load (const gchar  *path,
      const gchar  *name,
      guint         deep,
      GError      **error)
{
	g_autoptr(LrgDataLoader) loader = new_loader ();
	g_autoptr(HairStyles)    all = (HairStyles *) lrg_data_loader_load_composite_file (loader, path, HAIR_TYPE_STYLES, error);
	g_autofree gchar        *folder = g_path_get_dirname (path);

	return all != NULL ? pick (all, path, folder, name, deep, error) : NULL;
}

LrgHairStyle *
lrg_hair_style_new_from_file (const gchar  *path,
                              const gchar  *name,
                              GError      **error)
{
	g_return_val_if_fail (path != NULL, NULL);
	return load (path, name, 0, error);
}

LrgHairStyle *
lrg_hair_style_new_from_data (const gchar  *data,
                              gssize        length,
                              const gchar  *name,
                              GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;
	g_autoptr(HairStyles)    all = NULL;

	g_return_val_if_fail (data != NULL, NULL);
	loader = new_loader ();
	all = (HairStyles *) lrg_data_loader_load_composite_data (loader, data, length, HAIR_TYPE_STYLES, NULL, error);
	return all != NULL ? pick (all, "hair styles", NULL, name, 0, error) : NULL;
}

/* a word or a sentence for YAML */
static gchar *
quoted (const gchar *text)
{
	GString *out = g_string_new ("\"");

	for (; text != NULL && *text != '\0'; text++)
	{
		if (*text == '"' || *text == '\\')
			g_string_append_c (out, '\\');
		if (*text == '\n')
			g_string_append (out, "\\n");
		else
			g_string_append_c (out, *text);
	}
	g_string_append_c (out, '"');
	return g_string_free (out, FALSE);
}

/* "key: value" for each field in which @a differs from @b */
static void
write_fields (GString          *out,
              gpointer          a,
              gconstpointer     b,
              const GroomField *of,
              guint             first,
              guint             n,
              const gchar      *indent,
              const gchar     **before)
{
	guint i;

	for (i = first; i < n; i++)
	{
		g_auto(GValue)    value = G_VALUE_INIT;
		g_autofree gchar *text = NULL;
		GParamSpec       *spec = g_object_class_find_property (G_OBJECT_GET_CLASS (a), of[i].name);

		if (same_field (a, b, &of[i]))
			continue;
		g_value_init (&value, spec->value_type);
		g_object_get_property (a, of[i].name, &value);
		if (of[i].kind == GROOM_FIELD_ENUM)
			text = g_strdup (g_enum_get_value (g_type_class_peek (spec->value_type), g_value_get_enum (&value))->value_nick);
		else if (of[i].kind == GROOM_FIELD_STRING)
			text = quoted (g_value_get_string (&value));
		else if (of[i].kind == GROOM_FIELD_FLOAT)
		{
			const gfloat number = g_value_get_float (&value);

			text = _lrg_groom_numbers_to_text (&number, 1);
		}
		else if (of[i].kind == GROOM_FIELD_UINT)
			text = g_strdup_printf ("%u", g_value_get_uint (&value));
		else
			text = g_value_dup_string (&value);
		g_string_append_printf (out, "%s%s%s: %s", *before, indent, of[i].name, text);
		*before = "\n";
	}
}

/* whether @list says anything that @base does not */
static gboolean
same_list (GListStore       *list,
           GListStore       *base,
           const GroomField *of,
           guint             n)
{
	const guint many = g_list_model_get_n_items (G_LIST_MODEL (list));
	guint       i, k;

	if (many != (base != NULL ? g_list_model_get_n_items (G_LIST_MODEL (base)) : 0u))
		return FALSE;
	for (i = 0; i < many; i++)
	{
		g_autoptr(GObject) a = g_list_model_get_item (G_LIST_MODEL (list), i), b = g_list_model_get_item (G_LIST_MODEL (base), i);

		for (k = 0; k < n; k++)
			if (!same_field (a, b, &of[k]))
				return FALSE;
	}
	return TRUE;
}

/* what of @list is not the same in @base; all of it for ties, that are all or none */
static void
write_list (GString          *out,
            const gchar      *name,
            GListStore       *list,
            GListStore       *base,
            const GroomField *of,
            guint             n)
{
	guint    i, k, j;
	gboolean any = FALSE;

	if (same_list (list, base, of, n))
		return;
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (list)); i++)
	{
		g_autoptr(GObject) one = g_list_model_get_item (G_LIST_MODEL (list), i);
		g_autoptr(GObject) usual = g_object_new (G_OBJECT_TYPE (one), NULL);
		const gchar       *before = "    - {";
		gboolean           known = FALSE;

		for (j = 0; LRG_IS_HAIR_REGION (one) && base != NULL && j < g_list_model_get_n_items (G_LIST_MODEL (base)) && !known; j++)
		{
			g_autoptr(GObject) other = g_list_model_get_item (G_LIST_MODEL (base), j);

			for (k = 0; k < n && same_field (one, other, &of[k]); k++)
				;
			known = k == n;
		}
		if (known)
			continue;
		if (!any)
			g_string_append_printf (out, "\n    %s:", name);
		any = TRUE;
		g_string_append_c (out, '\n');
		/* what and where first, whether it is the usual one or not */
		{
			g_autofree gchar *nick = NULL;
			GEnumValue       *value = g_enum_get_value (g_type_class_peek (of[0].type ()), LRG_IS_HAIR_TIE (one) ? LRG_HAIR_TIE (one)->takes : LRG_HAIR_REGION (one)->place);

			nick = g_strdup_printf ("%s: %s", of[0].name, value->value_nick);
			g_string_append_printf (out, "%s%s", before, nick);
			before = ", ";
		}
		{
			GString     *rest = g_string_new (NULL);
			const gchar *sep = ", ";
			guint        f;

			for (f = 1; f < n; f++)
			{
				const gchar *own = "";

				write_fields (rest, one, usual, of, f, f + 1, sep, &own);
			}
			g_string_append (out, rest->str);
			g_string_free (rest, TRUE);
		}
		g_string_append_c (out, '}');
	}
}

/* whether each region of the base is there in some way, and ties when it has any */
static gboolean
has_all_of (LrgHairStyle *self)
{
	guint i, k;

	if (g_list_model_get_n_items (G_LIST_MODEL (self->base->ties)) > 0 && g_list_model_get_n_items (G_LIST_MODEL (self->ties)) == 0)
		return FALSE;
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->base->regions)); i++)
	{
		g_autoptr(LrgHairRegion) theirs = g_list_model_get_item (G_LIST_MODEL (self->base->regions), i);
		gboolean                 there = FALSE;

		for (k = 0; k < g_list_model_get_n_items (G_LIST_MODEL (self->regions)); k++)
		{
			g_autoptr(LrgHairRegion) own = g_list_model_get_item (G_LIST_MODEL (self->regions), k);

			there = there || own->place == theirs->place;
		}
		if (!there)
			return FALSE;
	}
	return TRUE;
}

/* one style as it stands in a file, from its "  - " on */
static gchar *
to_block (LrgHairStyle *self)
{
	g_autoptr(LrgHairStyle) usual = lrg_hair_style_new ();
	/* what the other one has can be changed but not taken away: then it says all itself */
	LrgHairStyle           *than = self->base != NULL && self->from != NULL && has_all_of (self) ? self->base : usual;
	GString                *out = g_string_new (NULL);
	const gchar            *before = "  - ";
	const GroomField       *of;
	guint                   n;

	g_string_append_printf (out, "  - name: %s", self->name != NULL ? "" : "style");
	if (self->name != NULL)
	{
		g_autofree gchar *bare = quoted (self->name);

		if (strspn (self->name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_ 0123456789") == strlen (self->name) && g_ascii_isalpha (*self->name))
			g_string_append (out, self->name);
		else
			g_string_append (out, bare);
	}
	before = "\n";
	if (self->title != NULL)
		write_fields (out, self, usual, fields, 1, 2, "    ", &before);
	if (than != usual)
		g_string_append_printf (out, "\n    from: \"%s\"", self->from);
	write_fields (out, self, than, fields, NAMES, G_N_ELEMENTS (fields), "    ", &before);
	of = _lrg_hair_region_fields (&n);
	write_list (out, "regions", self->regions, than->regions, of, n);
	of = _lrg_hair_tie_fields (&n);
	write_list (out, "ties", self->ties, than->ties, of, n);
	g_string_append_c (out, '\n');
	return g_string_free (out, FALSE);
}

gchar *
lrg_hair_style_save_to_data (LrgHairStyle  *self,
                             GError       **error)
{
	g_autofree gchar *block = NULL;

	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self), NULL);
	(void) error;
	block = to_block (self);
	return g_strconcat ("type: hair-styles\nstyles:\n", block, NULL);
}

gboolean
lrg_hair_style_save_to_file (LrgHairStyle  *self,
                             const gchar   *path,
                             GError       **error)
{
	g_autofree gchar *text = NULL, *block = NULL;
	g_autoptr(GString) all = g_string_new (NULL);
	g_auto(GStrv)     lines = NULL;
	gboolean          replaced = FALSE, inside = FALSE;
	guint             i, last;

	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self) && path != NULL, FALSE);
	if (self->name == NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "A style needs a name to be saved by");
		return FALSE;
	}
	block = to_block (self);
	if (g_file_get_contents (path, &text, NULL, NULL))
	{
		/* what makes no sense now is not made worse */
		g_autoptr(LrgDataLoader) loader = new_loader ();
		g_autoptr(HairStyles)    there = (HairStyles *) lrg_data_loader_load_composite_data (loader, text, -1, HAIR_TYPE_STYLES, NULL, error);

		if (there == NULL)
		{
			g_prefix_error (error, "%s: ", path);
			return FALSE;
		}
		lines = g_strsplit (text, "\n", -1);
		last = g_strv_length (lines);
		if (last > 0 && *lines[last - 1] == '\0')
			last--;
		for (i = 0; i < last; i++)
		{
			const gchar *line = lines[i];

			if (g_str_has_prefix (line, "  - ") || (*line != ' ' && *line != '\0' && *line != '#'))
				inside = FALSE;
			if (g_str_has_prefix (line, "  - name:"))
			{
				g_autofree gchar *named = g_strdup (line + strlen ("  - name:"));
				gchar            *words = strstr (named, " #");

				if (words != NULL)
					*words = '\0';

				g_strstrip (named);
				if (*named == '"' && strlen (named) > 1 && named[strlen (named) - 1] == '"')
				{
					named[strlen (named) - 1] = '\0';
					memmove (named, named + 1, strlen (named));
				}
				if (strcmp (named, self->name) == 0)
				{
					inside = TRUE;
					if (!replaced)
						g_string_append (all, block);
					replaced = TRUE;
				}
			}
			/* an empty line after it stays, as do words that belong to the next one */
			if (inside && *line != '\0' && !g_str_has_prefix (line, "  #"))
				continue;
			g_string_append_printf (all, "%s\n", line);
		}
		if (!replaced)
			g_string_append_printf (all, "\n%s", block);
	}
	else
		g_string_append_printf (all, "# Hair styles, see docs/modules/groom/make-your-own.org\ntype: hair-styles\nstyles:\n%s", block);
	/* it has to be found there again */
	{
		g_autoptr(LrgDataLoader) loader = new_loader ();
		g_autoptr(HairStyles)    made = (HairStyles *) lrg_data_loader_load_composite_data (loader, all->str, -1, HAIR_TYPE_STYLES, NULL, error);
		guint                    found = 0;

		for (i = 0; made != NULL && i < g_list_model_get_n_items (G_LIST_MODEL (made->styles)); i++)
		{
			g_autoptr(LrgHairStyle) one = g_list_model_get_item (G_LIST_MODEL (made->styles), i);

			found += g_strcmp0 (one->name, self->name) == 0;
		}
		/* twice is as bad: the one that was there would count, and this one not */
		if (made == NULL || found != 1)
		{
			if (error != NULL && *error == NULL)
				g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "\"%s\" cannot be put in there: its list is not written as two spaces, \"- name:\", with the name first", self->name);
			g_prefix_error (error, "%s: ", path);
			return FALSE;
		}
	}
	return g_file_set_contents (path, all->str, (gssize) all->len, error);
}

/* beside the engine's materials */
gchar *
_lrg_hair_style_find_data (const gchar *name)
{
	g_autofree gchar *materials = _lrg_substance_library_find_engine_folder ();
	g_autofree gchar *data = materials != NULL ? g_path_get_dirname (materials) : NULL;
	gchar            *path = data != NULL ? g_build_filename (data, "hair", name, NULL) : NULL;
	g_auto(GStrv)     folders = NULL;
	guint             i;

	if (path != NULL)
		return path;
	/* where materials were said to be, for a program that lies somewhere else */
	folders = g_strsplit (g_getenv ("LRG_MATERIAL_PATH") != NULL ? g_getenv ("LRG_MATERIAL_PATH") : "", G_SEARCHPATH_SEPARATOR_S, -1);
	for (i = 0; folders[i] != NULL && path == NULL; i++)
	{
		path = *folders[i] != '\0' ? g_build_filename (folders[i], "..", "hair", name, NULL) : NULL;
		if (path != NULL && !g_file_test (path, G_FILE_TEST_EXISTS))
			g_clear_pointer (&path, g_free);
	}
	return path;
}

static gchar *
preset_file (void)
{
	return _lrg_hair_style_find_data ("styles.hair.yaml");
}

LrgHairStyle *
lrg_hair_style_new_preset (const gchar  *name,
                           GError      **error)
{
	g_autofree gchar *path = preset_file ();

	g_return_val_if_fail (name != NULL, NULL);
	if (path == NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "The hair styles of the engine are not there (data/hair/styles.hair.yaml)");
		return NULL;
	}
	return lrg_hair_style_new_from_file (path, name, error);
}

gchar **
lrg_hair_style_list_file (const gchar  *path,
                          GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;
	g_autoptr(HairStyles)    all = NULL;
	GPtrArray               *names;
	guint                    i;

	g_return_val_if_fail (path != NULL, NULL);
	loader = new_loader ();
	all = (HairStyles *) lrg_data_loader_load_composite_file (loader, path, HAIR_TYPE_STYLES, error);
	if (all == NULL)
		return NULL;
	names = g_ptr_array_new ();
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (all->styles)); i++)
	{
		g_autoptr(LrgHairStyle) one = (LrgHairStyle *) g_list_model_get_item (G_LIST_MODEL (all->styles), i);

		g_ptr_array_add (names, g_strdup (one->name != NULL ? one->name : ""));
	}
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

gchar **
lrg_hair_style_list_presets (void)
{
	g_autofree gchar *path = preset_file ();
	gchar           **names = path != NULL ? lrg_hair_style_list_file (path, NULL) : NULL;

	return names != NULL ? names : g_new0 (gchar *, 1);
}

/* "style:NAME" for a preset, "FILE#NAME" for one of a file, with a folder before the first */
LrgHairStyle *
_lrg_hair_style_new_for_path (const gchar  *path,
                              gboolean     *out_is_style,
                              GError      **error)
{
	const gchar *slash = strrchr (path, G_DIR_SEPARATOR), *last = slash != NULL ? slash + 1 : path;
	const gchar *hash = strrchr (last, '#');

	*out_is_style = TRUE;
	if (g_str_has_prefix (last, "style:"))
		return lrg_hair_style_new_preset (last + strlen ("style:"), error);
	if (hash != NULL)
	{
		g_autofree gchar *file = g_strndup (path, (gsize) (hash - path));

		return lrg_hair_style_new_from_file (file, hash + 1, error);
	}
	*out_is_style = FALSE;
	return NULL;
}

/* ==========================================================================
 * A head
 * ========================================================================== */

typedef struct
{
	LrgMeshSurface *surface;
	GroomV3         middle;     /* of the skull */
	gfloat          top;
	gfloat          size;       /* 1 for a head 20 cm deep */
} Skull;

/* degrees from the front, and how high above the middle of the skull hair begins there; read
 * off heads of the examples, a guess for others */
static const gfloat hairline[][2] = {
	{ 0.0f, 33.0f }, { 22.0f, 35.0f }, { 42.0f, 27.0f }, { 58.0f, 15.0f }, { 72.0f, 5.0f }, { 88.0f, 2.0f },
	{ 104.0f, -4.0f }, { 118.0f, -22.0f }, { 140.0f, -36.0f }, { 180.0f, -42.0f }
};

static gfloat
hairline_at (gfloat round)
{
	guint i;

	round = fabsf (round);
	for (i = 1; i + 1 < G_N_ELEMENTS (hairline) && hairline[i][0] < round; i++)
		;
	return hairline[i - 1][1] + (hairline[i][1] - hairline[i - 1][1]) * CLAMP ((round - hairline[i - 1][0]) / (hairline[i][0] - hairline[i - 1][0]), 0.0f, 1.0f);
}

/* degrees above the hairline, below 0 beneath it; and the two angles */
static gfloat
above_hairline (const Skull *skull,
                GroomV3      p,
                gfloat      *out_round,
                gfloat      *out_high)
{
	const GroomV3 d = gv_unit_or (gv_sub (p, skull->middle), gv (0.0f, 1.0f, 0.0f));
	const gfloat  round = atan2f (d.z, d.x) / DEG, high = asinf (CLAMP (d.y, -1.0f, 1.0f)) / DEG;

	if (out_round != NULL)
		*out_round = round;
	if (out_high != NULL)
		*out_high = high;
	return high - hairline_at (round);
}

static gboolean
find_skull (Skull             *skull,
            const LrgMeshData *head,
            GError           **error)
{
	const gfloat *p = lrg_mesh_data_get_positions (head, NULL);
	const guint   n = lrg_mesh_data_get_n_vertices (head);
	gfloat        front = -G_MAXFLOAT, back = G_MAXFLOAT, left = G_MAXFLOAT, right = -G_MAXFLOAT;
	guint         i;

	memset (skull, 0, sizeof *skull);
	skull->top = -G_MAXFLOAT;
	for (i = 0; i < n; i++)
		skull->top = MAX (skull->top, p[3 * i + 1]);
	/* as deep as it is 7 to 11 cm below the top: forehead to the back of the head */
	for (i = 0; i < n; i++)
		if (p[3 * i + 1] < skull->top - 0.06f && p[3 * i + 1] > skull->top - 0.10f)
		{
			front = MAX (front, p[3 * i]);
			back = MIN (back, p[3 * i]);
			right = MAX (right, p[3 * i + 2]);
			left = MIN (left, p[3 * i + 2]);
		}
	if (!(front - back > 0.05f) || !(front - back < 0.6f))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "A hair style needs a head in metres with its top up");
		return FALSE;
	}
	skull->size = 0.5f * (front - back) / 0.1f;
	skull->middle = gv (0.5f * (front + back), skull->top - 0.095f * skull->size, 0.5f * (left + right));
	skull->surface = lrg_mesh_surface_new (head, NULL, error);
	return skull->surface != NULL;
}

gboolean
_lrg_hair_style_find_skull (const LrgMeshData *head,
                            gfloat            *middle,
                            gfloat            *length,
                            gfloat            *width,
                            GError           **error)
{
	const gfloat *p = lrg_mesh_data_get_positions (head, NULL);
	const guint   n = lrg_mesh_data_get_n_vertices (head);
	Skull         skull;
	gfloat        left = G_MAXFLOAT, right = -G_MAXFLOAT;
	guint         i;

	if (!find_skull (&skull, head, error))
		return FALSE;
	/* above the ears */
	for (i = 0; i < n; i++)
		if (p[3 * i + 1] > skull.middle.y + 0.010f * skull.size && p[3 * i + 1] < skull.top - 0.03f * skull.size)
		{
			right = MAX (right, p[3 * i + 2]);
			left = MIN (left, p[3 * i + 2]);
		}
	gv_store (middle, skull.middle);
	*length = 0.2f * skull.size;
	*width = right > left ? right - left : 0.75f * *length;
	g_object_unref (skull.surface);
	return TRUE;
}

/* ==========================================================================
 * Guides
 * ========================================================================== */

typedef struct
{
	GroomV3 at[LINE];
	guint   n;
	guint   tie;         /* the point at which it is tied, 0: nowhere */
	guint   group;
} Way;

typedef struct
{
	LrgHairStyle *style;
	Skull         skull;
	GroomV3       tie;
	GroomV3       tie_out;    /* away from the head there */
	GArray       *tail;       /* GroomV3: the middle of the tail, STEP apart */
	gfloat        turn;       /* degrees that hair is combed further back here */
} Laying;

static GroomV3
nearest_skin (const Laying *l,
              GroomV3       p,
              GroomV3      *out_normal,
              gfloat       *out_over)
{
	gfloat       q[3];
	LrgMeshPoint near;

	gv_store (q, p);
	if (!lrg_mesh_surface_closest_point (l->skull.surface, q, G_MAXFLOAT, &near))
	{
		*out_normal = gv (0.0f, 1.0f, 0.0f);
		*out_over = 1.0f;
		return p;
	}
	*out_normal = gv_load (near.normal);
	*out_over = near.backface ? -near.distance : near.distance;
	/* beside an edge the way out is straight away from it */
	if (!near.backface && near.distance > 1e-4f)
		*out_normal = gv_scale (gv_sub (p, gv_load (near.position)), 1.0f / near.distance);
	return gv_load (near.position);
}

static void
add_point (Way    *way,
           GroomV3 p)
{
	if (way->n < LINE)
		way->at[way->n++] = p;
}

/* the nearest place on the line of the parting, that ends at the whorl */
static GroomV3
parting_at (const Laying *l,
            GroomV3       root)
{
	const gfloat s = l->skull.size, x = MAX (root.x, l->skull.middle.x - 0.045f * s);
	/* 0 at the forehead, 1 at the whorl */
	const gfloat back = CLAMP ((l->skull.middle.x + 0.08f * s - x) / (0.125f * s), 0.0f, 1.0f);
	const gfloat way = x / (0.024f * s), saw = 4.0f * fabsf (way - floorf (way) - 0.5f) - 1.0f;

	return gv (x, l->skull.top, l->skull.middle.z + (l->style->part + l->style->part_slant * back) * 0.055f * s + l->style->part_zigzag * saw);
}

/* Leads a hair from @p on: @wish says where it wants to go, by the normal of the skin below;
 * it lies @over the skin.  Returns the new direction. */
static GroomV3
go_on (const Laying *l,
       GroomV3      *p,
       GroomV3       dir,
       GroomV3       wish,
       gfloat        bend,
       gfloat        over)
{
	GroomV3 normal;
	gfloat  now;

	(void) nearest_skin (l, *p, &normal, &now);
	/* near the head it goes along it */
	if (now < over + 0.02f && gv_dot (wish, normal) < 0.0f)
		wish = gv_unit_or (gv_reject (wish, normal), wish);
	dir = gv_unit_or (gv_mix (dir, gv_unit_or (wish, dir), bend), wish);
	*p = gv_mad (*p, dir, STEP);
	(void) nearest_skin (l, *p, &normal, &now);
	if (now < over)
	{
		*p = gv_mad (*p, normal, MIN (over - now, now < 0.002f ? 1.0f : 0.5f * STEP));
		if (gv_dot (dir, normal) < 0.0f)
			dir = gv_unit_or (gv_reject (dir, normal), dir);
	}
	return dir;
}

static void
lay_down (const Laying *l,
          GroomV3       root,
          GroomV3       normal,
          guint32       key,
          Way          *way)
{
	const LrgHairStyle *s = l->style;
	const gfloat        size = l->skull.size;
	const GroomV3       from = parting_at (l, root);
	GroomV3             out = gv (root.x - from.x, 0.0f, root.z - from.z), p = root, dir;
	gfloat              round, high, inside = above_hairline (&l->skull, root, &round, &high), gone = 0.0f, end, upper;
	/* 1 at the parting, 0 at the hairline of neck and sides: what grows higher lies on top */
	gfloat              top, lift;
	const gboolean      fringe = s->fringe > 0.0f && fabsf (round) < 58.0f * s->fringe && inside < 30.0f;

	top = 1.0f - CLAMP (gv_len (gv_sub (root, from)) / (0.15f * size), 0.0f, 1.0f);
	out = gv_unit_or (out, gv (0.0f, 0.0f, root.z >= from.z ? 1.0f : -1.0f));
	upper = 0.0025f + s->volume * (0.25f + 0.75f * top);
	/* a fringe lies on the forehead */
	lift = fringe ? MIN (s->lift, 12.0f) : s->lift;
	end = l->skull.top - s->ends + s->layers * 0.55f * s->ends * top + s->ends_round * (0.5f + 0.5f * cosf (round * DEG)) + 0.004f * groom_rnd2 (key, 2);
	if (fringe)
	{
		/* forwards and down, to the eyebrows or where one wants it */
		out = gv (0.8f, -0.25f, 0.25f * out.z);
		end = l->skull.middle.y + sinf (33.0f * DEG) * 0.095f * size - s->fringe_length + 0.003f * groom_rnd2 (key, 3);
		upper = 0.003f + 0.35f * s->volume * CLAMP (inside / 30.0f, 0.0f, 1.0f);
	}
	else
		out = gv_unit_or (gv_add (out, gv (-s->sweep * (0.4f + 0.6f * top), 0.0f, 0.0f)), out);
	if (l->turn != 0.0f)
		out = gv_rotate (out, gv (0.0f, 1.0f, 0.0f), (root.z >= from.z ? -l->turn : l->turn) * DEG);
	dir = gv_unit_or (gv_add (gv_scale (gv_unit_or (gv_reject (out, normal), out), cosf (lift * DEG)), gv_scale (normal, sinf (lift * DEG))), normal);
	add_point (way, p);
	while (gone < LONGEST && way->n < LINE)
	{
		const gfloat still = expf (-gone / (0.05f * size));
		GroomV3      wish = gv_mad (gv (0.0f, -1.0f, 0.0f), out, (fringe ? 0.9f : 1.6f) * still);

		/* past the temples and not over the eyes: on the forehead it goes aside and back, below
		 * that it keeps out of the face */
		if (!fringe && p.x > l->skull.middle.x + 0.03f * size && fabsf (p.z - l->skull.middle.z) < 0.078f * size)
		{
			const gfloat aside = out.z >= 0.0f ? 1.0f : -1.0f;

			wish = p.y > l->skull.middle.y - 0.02f * size ? gv (-0.35f - 1.1f * MAX (s->sweep, 0.0f), -0.22f, aside) :
			       gv_add (wish, gv (-1.4f * MAX (s->sweep, 0.0f), 0.0f, 1.3f * aside));
		}
		dir = go_on (l, &p, dir, wish, fringe ? 0.5f : 0.28f, upper * groom_smooth (0.0f, 0.03f, gone));
		gone += STEP;
		add_point (way, p);
		if (p.y < end)
			break;
	}
}

static void
lay_back (const Laying *l,
          GroomV3       root,
          GroomV3       normal,
          guint32       key,
          Way          *way)
{
	const LrgHairStyle *s = l->style;
	gfloat              round, high, length, gone = 0.0f, upper, top;
	GroomV3             p = root, dir, wish;

	(void) above_hairline (&l->skull, root, &round, &high);
	top = groom_smooth (18.0f, 48.0f, high);
	length = (s->side_length + (s->top_length - s->side_length) * top) * (1.0f - 0.12f * groom_rnd (key, 2));
	upper = 0.002f + s->volume * top * (0.55f + 0.45f * cosf (round * DEG));
	/* back over the top, down at the sides and at the back */
	wish = gv (-1.0f * (0.35f + 0.65f * top) * (fabsf (round) > 120.0f ? 0.3f : 1.0f), -0.75f * (1.0f - 0.7f * top), -s->part * top * 0.9f);
	if (l->turn != 0.0f)
		wish = gv_rotate (wish, gv (0.0f, 1.0f, 0.0f), (round >= 0.0f ? -l->turn : l->turn) * DEG);
	dir = gv_unit_or (gv_add (gv_scale (gv_unit_or (gv_reject (wish, normal), wish), cosf (s->lift * DEG)), gv_scale (normal, sinf (s->lift * DEG))), normal);
	add_point (way, p);
	while (gone < length && way->n < LINE)
	{
		dir = go_on (l, &p, dir, gv_mad (wish, gv (0.0f, -1.0f, 0.0f), gone / 0.2f), 0.16f, upper * groom_smooth (0.0f, 0.035f, gone));
		gone += STEP;
		add_point (way, p);
	}
}

/* The middle of a tail: away from the head and then down, by the length in which the weight
 * of a hair wins over its stiffness; and off the neck. */
static void
lay_tail (Laying *l,
          gfloat  side)       /* degrees from the back to the right */
{
	const LrgHairStyle *s = l->style;
	const gfloat        e = (-22.0f + 84.0f * s->tie_height) * DEG, far = 0.5f;
	const gfloat        wide = s->fall == LRG_HAIR_FALL_BRAID ? 0.017f : 0.014f;
	gfloat              from[3], way[3], gone = 0.0f;
	LrgMeshPoint        hit;
	GroomV3             p, dir;

	/* from outside, for from within one meets the ears first */
	gv_store (way, gv (cosf (e) * cosf (side * DEG), -sinf (e), -cosf (e) * sinf (side * DEG)));
	gv_store (from, gv_mad (l->skull.middle, gv_load (way), -far));
	if (lrg_mesh_surface_ray_cast (l->skull.surface, from, way, far, &hit))
	{
		l->tie = gv_load (hit.position);
		l->tie_out = gv_scale (gv_load (way), -1.0f);
	}
	else
	{
		l->tie = gv_mad (l->skull.middle, gv_load (way), -0.1f * l->skull.size);
		l->tie_out = gv_scale (gv_load (way), -1.0f);
	}
	l->tie = gv_mad (l->tie, l->tie_out, 0.008f + 0.5f * s->volume);
	l->tail = g_array_new (FALSE, FALSE, sizeof (GroomV3));
	p = l->tie;
	dir = gv_unit_or (gv_add (l->tie_out, gv (0.0f, 0.15f, 0.0f)), l->tie_out);
	g_array_append_val (l->tail, p);
	while (gone < s->tail_length)
	{
		GroomV3 normal;
		gfloat  now;

		dir = gv_unit_or (gv_mad (dir, gv (0.0f, -1.0f, 0.0f), STEP / SITS * 1.4f), dir);
		p = gv_mad (p, dir, STEP);
		(void) nearest_skin (l, p, &normal, &now);
		if (now < wide)
		{
			p = gv_mad (p, normal, wide - now);
			dir = gv_unit_or (gv_reject (dir, normal), dir);
		}
		g_array_append_val (l->tail, p);
		gone += STEP;
	}
}

static void
lay_tied (const Laying *l,
          GroomV3       root,
          GroomV3       normal,
          guint32       key,
          Way          *way)
{
	const LrgHairStyle *s = l->style;
	GroomV3             p = root, dir, side, up, middle, before;
	gfloat              gone = 0.0f, round, high, inside = above_hairline (&l->skull, root, &round, &high);
	gfloat              come, r;
	const gfloat        upper = 0.003f + s->volume * CLAMP (inside / 40.0f, 0.15f, 1.0f);
	guint               i, strand;

	dir = gv_unit_or (gv_add (gv_unit_or (gv_reject (gv_sub (l->tie, root), normal), normal), gv_scale (normal, tanf (MIN (s->lift, 60.0f) * DEG))), normal);
	add_point (way, p);
	while (gone < 0.45f && way->n < LINE - 100u)
	{
		const GroomV3 to = gv_sub (l->tie, p);
		const gfloat  left = gv_len (to);

		if (left < 1.2f * STEP)
			break;
		/* the last centimetres it comes down to the tie */
		dir = go_on (l, &p, dir, gv_scale (to, 1.0f / left), left < 0.03f ? 0.6f : 0.4f, MIN (upper * groom_smooth (0.0f, 0.03f, gone), 0.004f + 0.4f * left));
		gone += STEP;
		add_point (way, p);
	}
	way->tie = way->n;
	/* round the tie each stays on the side from which it came */
	side = gv_unit_or (gv_cross (gv (0.0f, 1.0f, 0.0f), l->tie_out), gv (0.0f, 0.0f, 1.0f));
	up = gv_cross (l->tie_out, side);
	{
		const GroomV3 came = gv_sub (root, l->tie);

		come = atan2f (gv_dot (came, up), gv_dot (came, side)) + 0.25f * groom_rnd2 (key, 4);
	}
	r = 0.35f + 0.65f * sqrtf (groom_rnd (key, 5));
	/* three strands of a braid, each from its own third of the head */
	strand = come > 0.5236f && come < 2.6180f ? 1u : cosf (come) > 0.0f ? 0u : 2u;
	way->group = s->fall == LRG_HAIR_FALL_BRAID ? strand + 1u : 0u;
	before = l->tie_out;
	/* no two are as long: it ends in a point, while a braid is tied once more */
	for (i = 1; i < (guint) ((gfloat) l->tail->len * (s->fall == LRG_HAIR_FALL_TAIL ? 1.0f - 0.38f * groom_rnd (key, 8) * groom_rnd (key, 8) - 0.12f * r : 1.0f)) && way->n < LINE; i++)
	{
		const gfloat  t = (gfloat) i * STEP;
		const GroomV3 now = g_array_index (l->tail, GroomV3, i), last = g_array_index (l->tail, GroomV3, i - 1);
		const GroomV3 ahead = gv_unit_or (gv_sub (now, last), before);
		GroomV3       at;

		side = gv_carry (side, before, ahead);
		up = gv_carry (up, before, ahead);
		before = ahead;
		middle = now;
		if (s->fall == LRG_HAIR_FALL_BUN)
		{
			/* a rope that is wound round the axis: from the outside in, and each turn a little
			 * higher than the last */
			/* a bun of less hair is smaller */
			const gfloat  large = CLAMP (s->tail_length / 0.38f, 0.45f, 1.3f);
			const gfloat  part = t / MAX (s->tail_length, 0.01f), thick = 0.0125f * large * (1.0f - 0.30f * part);
			const gfloat  wide = 0.034f * large * (1.0f - 0.82f * powf (part, 1.25f)), a = 0.7f + 6.2831853f * 2.35f * powf (part, 0.80f);
			const gfloat  b = come + 6.2831853f * 1.6f * part, high = large * (0.012f + 0.022f * groom_smooth (0.25f, 1.0f, part));
			const GroomV3 s0 = gv_unit_or (gv_cross (gv (0.0f, 1.0f, 0.0f), l->tie_out), gv (0.0f, 0.0f, 1.0f)), u0 = gv_cross (l->tie_out, s0);
			const GroomV3 aside = gv_add (gv_scale (s0, cosf (a)), gv_scale (u0, sinf (a)));
			const gfloat  in = groom_smooth (0.0f, 0.03f, t);

			at = gv_mad (l->tie, l->tie_out, high * in);
			at = gv_mad (at, aside, in * (wide + thick * r * cosf (b)));
			at = gv_mad (at, l->tie_out, in * thick * r * sinf (b));
		}
		else if (s->fall == LRG_HAIR_FALL_BRAID)
		{
			/* over and under: one swing to the side, two to the front and back */
			const gfloat left = s->tail_length - t, a = 6.2831853f * (t / 0.075f + (gfloat) strand / 3.0f);
			const gfloat in = groom_smooth (0.0f, 0.035f, t) * groom_smooth (0.0f, 0.03f, left - 0.035f);
			const gfloat slim = 1.0f - 0.35f * t / s->tail_length, round_ = 0.0086f * slim * (left < 0.045f ? 0.55f + 0.65f * (0.045f - left) / 0.045f : 1.0f);

			at = gv_mad (middle, side, in * 0.0125f * slim * sinf (a) + r * round_ * cosf (3.0f * come + 9.0f * t / 0.075f * 0.35f));
			at = gv_mad (at, up, in * 0.0082f * slim * sinf (2.0f * a) + r * round_ * sinf (3.0f * come + 9.0f * t / 0.075f * 0.35f));
		}
		else
		{
			/* It swells from the tie on: by 17 degrees at first, over as long as gravity takes to
			 * bend it (Goldstein and others 2012), is widest after a third and thins to its end, for
			 * few hairs are as long as that. */
			const gfloat part = t / MAX (s->tail_length, 0.01f), most = 0.5f * s->tail_width;
			const gfloat wide = (0.0065f + (most - 0.0065f) * (1.0f - expf (-t * tanf (17.0f * DEG) * 1.6f / MAX (most, 1e-3f)))) * (1.0f - 0.62f * groom_smooth (0.35f, 1.0f, part));

			at = gv_mad (gv_mad (middle, side, wide * r * cosf (come)), up, 0.85f * wide * r * sinf (come));
		}
		{
			GroomV3 n;
			gfloat  over;

			(void) nearest_skin (l, at, &n, &over);
			if (over < 0.003f)
				at = gv_mad (at, n, 0.003f - over);
		}
		add_point (way, at);
	}
}

static gfloat
way_length (const Way *way,
            guint      from,
            guint      to)
{
	gfloat l = 0.0f;
	guint  i;

	for (i = from + 1; i < to; i++)
		l += gv_len (gv_sub (way->at[i], way->at[i - 1]));
	return l;
}

/* @n points evenly along the points @from .. @to of @way */
static void
even_out (const Way *way,
          guint      from,
          guint      to,
          guint      n,
          gfloat    *out)
{
	const gfloat all = way_length (way, from, to);
	gfloat       walked = 0.0f;
	guint        i, k = from;

	for (i = 0; i < n; i++)
	{
		const gfloat want = all * (gfloat) i / (gfloat) MAX (n - 1, 1u);
		gfloat       piece = 0.0f;

		while (k + 1 < to)
		{
			piece = gv_len (gv_sub (way->at[k + 1], way->at[k]));
			if (walked + piece >= want || k + 2 >= to)
				break;
			walked += piece;
			k++;
		}
		gv_store (out + 3 * (gsize) i, k + 1 < to ? gv_mix (way->at[k], way->at[k + 1], piece > 0.0f ? CLAMP ((want - walked) / piece, 0.0f, 1.0f) : 0.0f) : way->at[to - 1]);
	}
}

/* An elastic: a few thick threads wound round the tie, that grow from the skin under it. */
static void
add_band (const Laying *l,
          LrgGroom     *groom)
{
	const LrgHairStyle       *s = l->style;
	g_autoptr(LrgGroomLayer)  band = lrg_groom_layer_new ("band", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomShape)  under = NULL;
	const GroomV3             side = gv_unit_or (gv_cross (gv (0.0f, 1.0f, 0.0f), l->tie_out), gv (0.0f, 0.0f, 1.0f)), up = gv_cross (l->tie_out, side);
	GroomV3                   n, from, middle;
	gfloat                    line[3 * 40], over;
	guint                     i;

	from = nearest_skin (l, l->tie, &n, &over);
	/* where the tail is a little past the tie: it comes up to that from below */
	middle = gv_mad (g_array_index (l->tail, GroomV3, MIN (l->tail->len - 1u, (guint) (0.006f / STEP) + 1u)), up, -0.0065f);
	for (i = 0; i < 40; i++)
	{
		const gfloat a = 6.2831853f * 3.0f * ((gfloat) i - 3.0f) / 36.0f, r = 0.0072f + 0.30f * s->band_width, along = s->band_width * 0.30f * ((gfloat) (i - 3u) / 18.0f - 1.0f);
		GroomV3      p = i < 3 ? gv_mix (from, middle, (gfloat) i / 3.0f) : gv_mad (middle, l->tie_out, along);

		if (i >= 3)
			p = gv_mad (gv_mad (p, side, r * cosf (a)), up, r * sinf (a));
		gv_store (line + 3 * i, p);
	}
	{
		g_autoptr(LrgGroomGuide) guide = lrg_groom_guide_new (line, G_N_ELEMENTS (line));

		lrg_groom_layer_add_guide (band, guide);
	}
	under = lrg_groom_shape_new_sphere (from.x, from.y, from.z, 0.01f);
	g_list_store_append (G_LIST_STORE (band->within), under);
	g_object_set (band, "count", 1, "guide-places", 1.0f, "segments", 39, "guide-lengths", TRUE, "length", 0.15f, "length-random", 0.0f, "width", 0.55f * s->band_width, "tip-width", 1.0f, "sides", 6,
	              "comb-random", 0.0f, "clump", 0.0f, "frizz", 0.0f, "collide", FALSE, "root-depth", 0.0f, "color-random", 0.0f, "roughness", 0.75f, "soften", 0.0f, "flex", 0.0f, NULL);
	lrg_groom_layer_set_vector (band, "root-color", s->band_color[0], s->band_color[1], s->band_color[2]);
	lrg_groom_layer_set_vector (band, "tip-color", s->band_color[0], s->band_color[1], s->band_color[2]);
	lrg_groom_add_layer (groom, band);
}

/* ==========================================================================
 * Places that are different, and several ties
 * ========================================================================== */

/* a tie with all that is laid by it */
typedef struct
{
	LrgHairStyle here;       /* numbers only, nothing of it is owned */
	Laying       l;
	gint         takes;
} Knot;

static gfloat
region_weight (const Skull         *skull,
               const LrgHairRegion *region,
               GroomV3              at)
{
	const GroomV3 d = gv_unit_or (gv_sub (at, skull->middle), gv (0.0f, 1.0f, 0.0f));
	gfloat        round, high;

	(void) above_hairline (skull, at, &round, &high);
	return _lrg_hair_place_weight ((LrgHairPlace) region->place, round, high, d.z, region->soft);
}

/* what the regions make of the style at @root; returns how much one says of the length there,
 * and that in @out_length */
static gfloat
style_here (LrgHairStyle *self,
            const Skull  *skull,
            GroomV3       root,
            LrgHairStyle *here,
            gfloat       *out_turn,
            gfloat       *out_length)
{
	gfloat says = 0.0f;
	guint  i;

	memcpy (here, self, sizeof *here);
	*out_turn = 0.0f;
	*out_length = 0.0f;
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->regions)); i++)
	{
		g_autoptr(LrgHairRegion) region = g_list_model_get_item (G_LIST_MODEL (self->regions), i);
		const gfloat             w = region_weight (skull, region, root);

		if (!(w > 0.0f))
			continue;
		if (region->volume >= 0.0f)
			here->volume += (region->volume - here->volume) * w;
		if (region->lift >= 0.0f)
			here->lift += (region->lift - here->lift) * w;
		*out_turn += (region->turn - *out_turn) * w;
		if (region->length >= 0.0f)
		{
			/* a fade is even to the eye when each cm further on is as many times longer */
			const gfloat own = MAX (region->length, 0.0005f);

			*out_length = says > 0.0f ? expf (logf (*out_length) + (logf (own) - logf (*out_length)) * w) : own;
			says = says + (1.0f - says) * w;
			/* what is shorn stands */
			if (region->lift < 0.0f && own < 0.02f)
				here->lift += (55.0f - here->lift) * w;
		}
	}
	return says;
}

/* ends it @length m from its root */
static void
cut_way (Way    *way,
         gfloat  length)
{
	gfloat walked = 0.0f;
	guint  i;

	for (i = 1; i < way->n; i++)
	{
		const gfloat piece = gv_len (gv_sub (way->at[i], way->at[i - 1]));

		if (walked + piece >= length)
		{
			way->at[i] = gv_mix (way->at[i - 1], way->at[i], piece > 0.0f ? (length - walked) / piece : 0.0f);
			way->n = i + 1;
			break;
		}
		walked += piece;
	}
	/* a stubble is shorter than one step */
	if (way->n == 2)
	{
		way->at[2] = way->at[1];
		way->at[1] = gv_mix (way->at[0], way->at[2], 0.5f);
		way->n = 3;
	}
}

static void
lay_loose (const Laying *l,
           GroomV3       root,
           GroomV3       normal,
           guint32       key,
           Way          *way)
{
	way->n = way->tie = way->group = 0;
	if (l->style->fall == LRG_HAIR_FALL_BACK)
		lay_back (l, root, normal, key, way);
	else
		lay_down (l, root, normal, key, way);
}

static gint
fall_of (gint tied)
{
	return tied == LRG_GROOM_TIED_BUN ? LRG_HAIR_FALL_BUN : tied == LRG_GROOM_TIED_BRAID ? LRG_HAIR_FALL_BRAID : LRG_HAIR_FALL_TAIL;
}

static Knot *
tie_knots (LrgHairStyle *self,
           const Laying *l,
           guint         n)
{
	Knot *knots = g_new0 (Knot, MAX (n, 1u));
	guint i;

	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgHairTie) tie = g_list_model_get_item (G_LIST_MODEL (self->ties), i);
		Knot                 *knot = &knots[i];

		memcpy (&knot->here, self, sizeof knot->here);
		knot->here.fall = fall_of (tie->kind);
		knot->here.tie_height = tie->height;
		knot->here.tail_length = tie->length;
		knot->here.tail_width = tie->width;
		knot->here.band_width = tie->kind == LRG_GROOM_TIED_BUN ? 0.0f : tie->band_width;
		memcpy (knot->here.band_color, tie->band_color, sizeof tie->band_color);
		knot->l = *l;
		knot->l.style = &knot->here;
		knot->takes = tie->takes;
		lay_tail (&knot->l, tie->side);
	}
	return knots;
}

/* ==========================================================================
 * Hair of the face
 * ========================================================================== */

/* Where a point of a face is, on whatever face: 0 at the height of the chin, 1 at that of the tip
 * of the nose; degrees to the right of the front, seen from the axis of the head; m under the
 * skin there, of a head of the usual size. */
typedef struct
{
	gfloat high;
	gfloat round;
	gfloat deep;
} FacePoint;

typedef struct
{
	FacePoint from;
	FacePoint to;
	gfloat    radius;
	gfloat    falloff;
} FaceArea;

typedef struct
{
	const Skull *skull;
	gfloat       nose;       /* heights */
	gfloat       chin;
} Face;

static gboolean
ray_at (const Skull *skull,
        gfloat       y,
        gfloat       round,
        GroomV3     *out)
{
	const gfloat c = cosf (round * DEG), s = sinf (round * DEG);
	gfloat       from[3] = { skull->middle.x + 0.4f * c, y, skull->middle.z + 0.4f * s }, way[3] = { -c, 0.0f, -s };
	LrgMeshPoint hit;

	if (!lrg_mesh_surface_ray_cast (skull->surface, from, way, 0.4f, &hit))
		return FALSE;
	*out = gv_load (hit.position);
	return TRUE;
}

/* the tip of the nose stands out most of what is before the head; from there down the chin is
 * the last that comes nearly as far */
static gboolean
find_face (const Skull *skull,
           Face        *face)
{
	gfloat  far = -G_MAXFLOAT, y;
	GroomV3 p;

	face->skull = skull;
	for (y = skull->top - 0.09f * skull->size; y > skull->top - 0.20f * skull->size; y -= 0.001f)
		if (ray_at (skull, y, 0.0f, &p) && p.x > far)
		{
			far = p.x;
			face->nose = y;
		}
	face->chin = -G_MAXFLOAT;
	for (y = face->nose - 0.03f * skull->size; y > face->nose - 0.11f * skull->size; y -= 0.001f)
		if (ray_at (skull, y, 0.0f, &p) && p.x > far - 0.045f * skull->size)
			face->chin = y;
	return far > -G_MAXFLOAT && face->chin > -G_MAXFLOAT && face->nose - face->chin > 0.03f * skull->size;
}

static GroomV3
face_at (const Face      *face,
         const FacePoint *f)
{
	const gfloat y = face->chin + f->high * (face->nose - face->chin);
	GroomV3      p;

	if (!ray_at (face->skull, y, f->round, &p))
		p = gv (face->skull->middle.x + 0.07f * cosf (f->round * DEG), y, face->skull->middle.z + 0.07f * sinf (f->round * DEG));
	return gv (p.x - f->deep * face->skull->size * cosf (f->round * DEG), y, p.z - f->deep * face->skull->size * sinf (f->round * DEG));
}

static void
add_areas (const Face     *face,
           LrgGroomLayer  *layer,
           const FaceArea *areas,
           guint           n,
           gboolean        out)
{
	guint i, side;

	for (i = 0; i < n; i++)
		for (side = 0; side < 2; side++)
		{
			FacePoint                a = areas[i].from, b = areas[i].to;
			gfloat                   from[3], to[3];
			g_autoptr(LrgGroomShape) shape = NULL;

			a.round *= side == 0 ? 1.0f : -1.0f;
			b.round *= side == 0 ? 1.0f : -1.0f;
			gv_store (from, face_at (face, &a));
			gv_store (to, face_at (face, &b));
			shape = lrg_groom_shape_new_capsule (from, to, areas[i].radius * face->skull->size);
			g_object_set (shape, "falloff", areas[i].falloff * face->skull->size, NULL);
			g_list_store_append (out ? layer->exclude : layer->within, shape);
		}
}

/* Read off the beard and the brows of the people of the examples (sam-beard.rgroom,
 * sam-brows.rgroom); each counts for both sides. */
static const FaceArea cheek_areas[] = {
	{ { 1.095f, 82.7f, 0.0014f }, { 0.760f, 78.4f, -0.0007f }, 0.0157f, 0.0059f },
	{ { 0.689f, 78.0f, 0.0018f }, { 0.306f, 29.1f, 0.0035f }, 0.0206f, 0.0078f }
};
static const FaceArea chin_areas[] = {
	{ { 0.199f, 0.0f, 0.0092f }, { 0.199f, 12.6f, 0.0092f }, 0.0210f, 0.0059f },
	{ { 0.557f, 19.9f, -0.0003f }, { 0.318f, 21.9f, 0.0042f }, 0.0069f, 0.0029f }
};
static const FaceArea lip_areas[] = { { { 0.719f, 2.4f, -0.0003f }, { 0.593f, 18.9f, -0.0008f }, 0.0059f, 0.0024f } };
static const FaceArea mouth_areas[] = { { { 0.539f, 0.0f, -0.0037f }, { 0.539f, 9.6f, -0.0037f }, 0.0096f, 0.0010f } };
static const FaceArea brow_areas[] = {
	{ { 1.675f, 7.8f, 0.0029f }, { 1.723f, 16.9f, 0.0018f }, 0.0027f, 0.0014f },
	{ { 1.723f, 16.9f, 0.0018f }, { 1.693f, 28.5f, 0.0023f }, 0.0019f, 0.0016f }
};

static LrgGroomLayer *
add_face_layer (LrgHairStyle *self,
                LrgGroom     *groom,
                const gchar  *name,
                gfloat        length,
                gfloat        density)
{
	LrgGroomLayer *layer = lrg_groom_layer_new (name, LRG_GROOM_KIND_HAIR);

	/* the density of the beard of the examples; width and strands are of the hair of a head */
	g_object_set (layer, "density", density, "length", length, "length-random", 0.3f, "segments", CLAMP ((guint) (length / 0.006f) + 2u, 3u, 16u), "width", 0.00036f, "tip-width", 0.3f,
	              "root-spread", 0.4f, "root-depth", 0.001f, "skin-offset", 0.001f, "comb", 0.8f, "comb-random", 12.0f, "lift", self->lift, "lift-random", 9.0f, "children", 24,
	              "clump", 0.5f * self->clump, "clump-size", 0.005f, "frizz", MIN (self->frizz + 0.0008f, 0.1f * length), "gravity", CLAMP (length / 0.10f, 0.1f, 0.8f), "color-random", MAX (self->color_random, 0.3f),
	              "streaks", self->streaks, "soften", 0.55f, "roughness", MAX (self->roughness, 0.42f), NULL);
	lrg_groom_layer_set_vector (layer, "comb-direction", 0.25f, -1.0f, 0.0f);
	lrg_groom_layer_set_vector (layer, "root-color", self->root_color[0], self->root_color[1], self->root_color[2]);
	lrg_groom_layer_set_vector (layer, "tip-color", self->tip_color[0], self->tip_color[1], self->tip_color[2]);
	lrg_groom_layer_set_vector (layer, "streak-color", self->streak_color[0], self->streak_color[1], self->streak_color[2]);
	lrg_groom_add_layer (groom, layer);
	g_object_unref (layer);
	return layer;
}

static LrgGroom *
grow_on_face (LrgHairStyle  *self,
              const Skull   *skull,
              GError       **error)
{
	LrgGroom      *groom;
	LrgGroomLayer *layer;
	Face           face;

	if (!find_face (skull, &face))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "A beard and brows need a head with a nose and a chin that looks along x");
		return NULL;
	}
	groom = lrg_groom_new (self->name != NULL ? self->name : "face");
	g_object_set (groom, "seed", self->seed, NULL);
	if (self->fall == LRG_HAIR_FALL_BROWS)
	{
		guint side;

		/* each is combed to its own side */
		for (side = 0; side < 2; side++)
		{
			g_autoptr(LrgGroomShape) temple = NULL;
			guint                    i;

			layer = add_face_layer (self, groom, side == 0 ? "brows" : "brows left", CLAMP (self->side_length, 0.003f, 0.02f), 2600000.0f);
			g_object_set (layer, "width", 0.00015f, "root-spread", 0.55f, "comb", 0.92f, "lift", MIN (self->lift, 9.0f), "children", 0, "clump", 0.15f, "clump-size", 0.002f, "frizz", 0.0004f, "gravity", 0.0f, "collide", FALSE,
			              "root-depth", 0.0005f, "skin-offset", 0.0003f, NULL);
			lrg_groom_layer_set_vector (layer, "comb-direction", 0.0f, 0.35f, 0.0f);
			add_areas (&face, layer, brow_areas, G_N_ELEMENTS (brow_areas), FALSE);
			/* the shapes come in pairs, the right one first */
			for (i = G_N_ELEMENTS (brow_areas); i-- > 0;)
				g_list_store_remove (layer->within, 2 * i + (side == 0 ? 1 : 0));
			{
				const FacePoint at = { brow_areas[0].from.high, side == 0 ? 78.0f : -78.0f, -0.02f };
				const GroomV3   p = face_at (&face, &at);

				temple = lrg_groom_shape_new_sphere (p.x, p.y, p.z, 0.001f);
				g_object_set (temple, "falloff", 0.3f, NULL);
				g_list_store_append (layer->attract, temple);
			}
		}
		return groom;
	}
	if (self->side_length > 0.0f)
	{
		layer = add_face_layer (self, groom, "cheeks", self->side_length, 250000.0f);
		add_areas (&face, layer, cheek_areas, G_N_ELEMENTS (cheek_areas), FALSE);
	}
	if (self->top_length > 0.0f)
	{
		layer = add_face_layer (self, groom, "chin", self->top_length, 250000.0f);
		add_areas (&face, layer, chin_areas, G_N_ELEMENTS (chin_areas), FALSE);
		add_areas (&face, layer, mouth_areas, G_N_ELEMENTS (mouth_areas), TRUE);
	}
	if (self->moustache > 0.0f)
	{
		layer = add_face_layer (self, groom, "moustache", self->moustache, 250000.0f);
		add_areas (&face, layer, lip_areas, G_N_ELEMENTS (lip_areas), FALSE);
		add_areas (&face, layer, mouth_areas, G_N_ELEMENTS (mouth_areas), TRUE);
	}
	return groom;
}

LrgGroom *
lrg_hair_style_to_groom (LrgHairStyle       *self,
                         const LrgMeshData  *head,
                         LrgMeshData       **out_skin,
                         GError            **error)
{
	const guint              n_ties = self != NULL ? g_list_model_get_n_items (G_LIST_MODEL (self->ties)) : 0u;
	const gboolean           tied = self != NULL && self->fall >= LRG_HAIR_FALL_TAIL && self->fall <= LRG_HAIR_FALL_BUN;
	Laying                   l;
	LrgGroom                *groom;
	g_autoptr(LrgGroomLayer) layer = NULL;
	g_autofree gfloat       *line = NULL, *mask = NULL;
	g_autofree Way          *way = NULL;
	g_autofree Knot         *knots = NULL;
	guint                    i, k, n_points, n = 0, n_long = 0, v;
	gdouble                  all = 0.0;
	gfloat                   mean;
	gboolean                 any_color = FALSE, any_woven = FALSE;

	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self) && head != NULL, NULL);
	memset (&l, 0, sizeof l);
	l.style = self;
	if (!find_skull (&l.skull, head, error))
		return NULL;
	if (self->fall == LRG_HAIR_FALL_BEARD || self->fall == LRG_HAIR_FALL_BROWS)
	{
		groom = grow_on_face (self, &l.skull, error);
		g_clear_object (&l.skull.surface);
		if (groom != NULL && out_skin != NULL)
			*out_skin = lrg_mesh_data_copy (head);
		return groom;
	}
	if (tied)
		lay_tail (&l, 0.0f);
	knots = tie_knots (self, &l, n_ties);
	groom = lrg_groom_new (self->name != NULL ? self->name : "hair");
	g_object_set (groom, "seed", self->seed, NULL);
	layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	n_points = self->segments + 1;
	line = g_new (gfloat, 3 * (gsize) n_points);
	way = g_new (Way, 1);
	for (i = 0; i < GUIDES; i++)
	{
		/* evenly round the skull (Fibonacci) */
		const gfloat  y = 1.0f - 1.72f * ((gfloat) i + 0.5f) / (gfloat) GUIDES, w = sqrtf (MAX (1.0f - y * y, 0.0f)), a = 2.3999632f * (gfloat) i;
		const GroomV3 d = gv (w * cosf (a), y, w * sinf (a));
		const guint32 key = lrg_hash_mix (self->seed * 0x9e3779b9u ^ (i + 1u));
		gfloat        from[3], back[3], says, length_here;
		LrgMeshPoint  hit;
		GroomV3       root;
		LrgHairStyle  here;
		Laying        at = l;
		Knot         *knot = NULL;

		gv_store (from, gv_mad (l.skull.middle, d, 0.5f));
		gv_store (back, gv_scale (d, -1.0f));
		if (!lrg_mesh_surface_ray_cast (l.skull.surface, from, back, 0.5f, &hit))
			continue;
		root = gv_load (hit.position);
		if (above_hairline (&l.skull, root, NULL, NULL) < -1.5f)
			continue;
		way->n = way->tie = way->group = 0;
		says = style_here (self, &l.skull, root, &here, &at.turn, &length_here);
		at.style = &here;
		for (k = 0; k < n_ties && knot == NULL; k++)
		{
			gfloat round, high;

			(void) above_hairline (&l.skull, root, &round, &high);
			if (_lrg_hair_place_weight ((LrgHairPlace) knots[k].takes, round, high, d.z, 1.0f) >= 0.5f)
				knot = &knots[k];
		}
		/* too short to get there */
		if (says > 0.5f && ((knot != NULL && length_here < 1.2f * gv_len (gv_sub (knot->l.tie, root))) || (tied && length_here < 1.2f * gv_len (gv_sub (l.tie, root)))))
		{
			knot = NULL;
			here.fall = LRG_HAIR_FALL_DOWN;
			lay_loose (&at, root, gv_load (hit.normal), key, way);
			cut_way (way, length_here);
		}
		else if (knot != NULL)
		{
			knot->here.volume = here.volume;
			knot->here.lift = here.lift;
			lay_tied (&knot->l, root, gv_load (hit.normal), key, way);
			/* groups are of one tie, and of one strand of its braid */
			way->group += 4u * (guint) (knot - knots + 1);
			any_woven = any_woven || knot->here.fall != LRG_HAIR_FALL_TAIL;
		}
		else if (tied)
			lay_tied (&at, root, gv_load (hit.normal), key, way);
		else
		{
			lay_loose (&at, root, gv_load (hit.normal), key, way);
			if (says > 0.0f && way->n > 2)
			{
				const gfloat own = way_length (way, 0, way->n), want = expf (logf (own) + (logf (length_here) - logf (own)) * says);

				if (want > own)
				{
					here.ends += want - own + 0.03f;
					here.layers = 0.0f;
					here.top_length = here.side_length = want * 1.2f;
					lay_loose (&at, root, gv_load (hit.normal), key, way);
				}
				cut_way (way, want * (1.0f - 0.04f * groom_rnd (key, 9)));
			}
		}
		if (way->n < 3)
			continue;
		/* all come to the tie at the same point, or a lock would be a mix of what is before it
		 * and what is behind */
		if (way->tie > 2 && way->tie + 2 < way->n)
		{
			const guint before = MAX (n_points / 4u, 5u);

			even_out (way, 0, way->tie, before, line);
			even_out (way, way->tie - 1, way->n, n_points - before + 1u, line + 3 * (gsize) (before - 1u));
		}
		else
			even_out (way, 0, way->n, n_points, line);
		{
			g_autoptr(LrgGroomGuide) guide = lrg_groom_guide_new (line, 3 * (gsize) n_points);
			const gfloat             length = way_length (way, 0, way->n);

			if (guide == NULL)
				continue;
			g_object_set (guide, "group", way->group, "tie", knot != NULL ? (guint) (knot - knots) + 1u : 0u, NULL);
			lrg_groom_layer_add_guide (layer, guide);
			/* waves are counted on what is as long as the style has it */
			if (says < 0.5f)
			{
				all += length;
				n_long++;
			}
			n++;
		}
	}
	if (n < 8)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "A hair style needs a head that looks along x");
		g_clear_object (&l.skull.surface);
		g_clear_pointer (&l.tail, g_array_unref);
		for (k = 0; k < n_ties; k++)
			g_array_unref (knots[k].l.tail);
		g_object_unref (groom);
		return NULL;
	}
	mean = n_long > 0 ? (gfloat) (all / n_long) : 0.05f;
	g_object_set (layer, "count", self->strands, "length", mean, "length-random", tied ? 0.0f : self->fall == LRG_HAIR_FALL_BACK ? 0.15f : 0.06f, "segments", self->segments,
	              "width", self->width, "tip-width", 0.45f, "root-depth", 0.0008f, "skin-offset", 0.0022f, "comb-random", tied ? 0.0f : 3.0f, "clump", self->clump, "clump-size", self->clump_size,
	              "clump-shape", 0.8f, "frizz", self->frizz, "frizz-frequency", MAX (mean / 0.09f, 1.0f), "color-random", self->color_random, "soften", 0.25f, "guide-places", tied || n_ties > 0 ? 1.0f : 0.0f,
	              "body-depth", (tied || any_woven ? 0.0032f : 0.0045f) * l.skull.size,
	              "roughness", self->roughness, "mask-layer", "hairline", "guide-lengths", TRUE, "keep-parting", tied ? 0.0f : 1.0f, "hold", self->hold, NULL);
	g_object_set (layer, "lock-size", self->fall == LRG_HAIR_FALL_BRAID || self->fall == LRG_HAIR_FALL_BUN ? 0.0f : self->lock_size, "lock-stray", self->lock_stray, "stray", self->stray,
	              "tip-random", self->fall == LRG_HAIR_FALL_BRAID || self->fall == LRG_HAIR_FALL_BUN ? 0.0f : self->tips, "body", self->body, NULL);
	if (self->wave > 0.0f)
		g_object_set (layer, "curl-radius", self->wave, "curl-turns", mean / self->wave_length, "curl-random", self->wave_random, NULL);
	lrg_groom_layer_set_vector (layer, "root-color", self->root_color[0], self->root_color[1], self->root_color[2]);
	lrg_groom_layer_set_vector (layer, "tip-color", self->tip_color[0], self->tip_color[1], self->tip_color[2]);
	if (self->streaks > 0.0f)
	{
		g_object_set (layer, "streaks", self->streaks, NULL);
		lrg_groom_layer_set_vector (layer, "streak-color", self->streak_color[0], self->streak_color[1], self->streak_color[2]);
	}
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->regions)); i++)
	{
		g_autoptr(LrgHairRegion) region = g_list_model_get_item (G_LIST_MODEL (self->regions), i);

		any_color = any_color || region->color_amount > 0.0f;
	}
	if (any_color)
		g_object_set (layer, "color-layer", "hair-color", "skin-color", 1.0f, NULL);
	if (tied)
	{
		g_object_set (layer, "tied", self->fall == LRG_HAIR_FALL_BUN ? LRG_GROOM_TIED_BUN : self->fall == LRG_HAIR_FALL_BRAID ? LRG_GROOM_TIED_BRAID : LRG_GROOM_TIED_TAIL, NULL);
		lrg_groom_layer_set_vector (layer, "tie-at", l.tie.x, l.tie.y, l.tie.z);
	}
	for (k = 0; k < n_ties; k++)
	{
		const gint             fall = knots[k].here.fall;
		g_autoptr(LrgGroomTie) tie = lrg_groom_tie_new (fall == LRG_HAIR_FALL_BUN ? LRG_GROOM_TIED_BUN : fall == LRG_HAIR_FALL_BRAID ? LRG_GROOM_TIED_BRAID : LRG_GROOM_TIED_TAIL,
		                                                knots[k].l.tie.x, knots[k].l.tie.y, knots[k].l.tie.z);

		lrg_groom_layer_add_tie (layer, tie);
	}
	lrg_groom_add_layer (groom, layer);
	if (tied && self->fall != LRG_HAIR_FALL_BUN && self->band_width > 0.0f)
		add_band (&l, groom);
	for (k = 0; k < n_ties; k++)
	{
		if (knots[k].here.band_width > 0.0f)
			add_band (&knots[k].l, groom);
		g_array_unref (knots[k].l.tail);
	}
	if (out_skin != NULL)
	{
		const gfloat      *p = lrg_mesh_data_get_positions (head, NULL);
		const guint        many = lrg_mesh_data_get_n_vertices (head);
		g_autofree gfloat *colors = any_color ? g_new (gfloat, 3 * (gsize) MAX (many, 1u)) : NULL;

		*out_skin = lrg_mesh_data_copy (head);
		mask = g_new (gfloat, MAX (many, 1u));
		for (v = 0; v < many; v++)
		{
			const GroomV3 at = gv_load (p + 3 * (gsize) v);
			GroomV3       off = gv_sub (at, l.skull.middle);

			/* thinner towards the edge; ears stand off the skull and have none */
			mask[v] = groom_smooth (-1.0f, 7.0f, above_hairline (&l.skull, at, NULL, NULL));
			if (fabsf (off.z) > 0.077f * l.skull.size && off.y < 0.012f * l.skull.size)
				mask[v] = 0.0f;
			if (colors == NULL)
				continue;
			colors[3 * v] = colors[3 * v + 1] = colors[3 * v + 2] = 1.0f;
			for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->regions)); i++)
			{
				g_autoptr(LrgHairRegion) region = g_list_model_get_item (G_LIST_MODEL (self->regions), i);
				const gfloat             w = region->color_amount * region_weight (&l.skull, region, at);

				/* it multiplies that of the style, whose middle it takes to the other one */
				for (k = 0; k < 3; k++)
					colors[3 * v + k] += (region->color[k] / MAX (0.5f * (self->root_color[k] + self->tip_color[k]), 1e-5f) - colors[3 * v + k]) * w;
			}
		}
		(void) lrg_mesh_data_set_layer (*out_skin, "hairline", 1, mask, many);
		if (colors != NULL)
			(void) lrg_mesh_data_set_layer (*out_skin, "hair-color", 3, colors, 3 * (gsize) many);
	}
	g_clear_object (&l.skull.surface);
	g_clear_pointer (&l.tail, g_array_unref);
	return groom;
}

LrgGroomCoat *
lrg_hair_style_grow (LrgHairStyle       *self,
                     const LrgMeshData  *head,
                     GError            **error)
{
	g_autoptr(LrgMeshData) skin = NULL;
	g_autoptr(LrgGroom)    groom = NULL;

	g_return_val_if_fail (LRG_IS_HAIR_STYLE (self) && head != NULL, NULL);
	groom = lrg_hair_style_to_groom (self, head, &skin, error);
	return groom != NULL ? lrg_groom_grow (groom, skin, error) : NULL;
}

/* ---- for those who edit it ---- */

const GroomField *
_lrg_hair_style_fields (guint *n)
{
	*n = G_N_ELEMENTS (fields);
	return fields;
}
