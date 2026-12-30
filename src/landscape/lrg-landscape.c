/* lrg-landscape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLandscape: the document, and the land made from it.
 *
 * The ground is a grid of heights: hills of noise, pressed flat or cut where
 * lines run.  A finer grid lies over the middle, where a game is played.
 * Fields are the cells of a bent chessboard; what separates them is known as
 * curves, so hedges and walls run along them.  All chance is a hash of the
 * seed and the place.
 */

#include "config.h"

#include "lrg-landscape-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-registry.h"
#include "../scene/lrg-mesh-data-bytes-private.h"
#include "../shading/lrg-noise.h"
#include "../shading/lrg-parallel-rows-private.h"

/* goes up when the same document makes another land than before */
#define LAND_VERSION (5)

#define PI_F ((gfloat) G_PI)

/* no line is longer, in units, and no yard has more corners */
#define MOST_LENGTH (200000.0f)
#define MOST_CORNERS (256)

/* fields along a side of the land, and places tried for all plants together:
 * a file that asks for more would take the memory of the machine */
#define MOST_FIELDS (512)
#define MOST_PLACES (1u << 24)

/* a road's strip beside its shoulder: a ditch, then the verge */
#define DITCH_WIDTH (2.6f)

#define ENUM_TYPE(Name, name, ...)                                        \
	GType                                                             \
	name##_get_type (void)                                            \
	{                                                                 \
		static gsize type_id = 0;                                 \
		if (g_once_init_enter (&type_id))                         \
		{                                                         \
			static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
			GType type = g_enum_register_static (#Name, values); \
			g_once_init_leave (&type_id, type);               \
		}                                                         \
		return (GType) type_id;                                   \
	}

ENUM_TYPE (LrgLandscapeGroundKind, lrg_landscape_ground_kind,
           { LRG_LANDSCAPE_GROUND_GRASS, "LRG_LANDSCAPE_GROUND_GRASS", "grass" },
           { LRG_LANDSCAPE_GROUND_HAY, "LRG_LANDSCAPE_GROUND_HAY", "hay" },
           { LRG_LANDSCAPE_GROUND_EARTH, "LRG_LANDSCAPE_GROUND_EARTH", "earth" },
           { LRG_LANDSCAPE_GROUND_GRAVEL, "LRG_LANDSCAPE_GROUND_GRAVEL", "gravel" },
           { LRG_LANDSCAPE_GROUND_ROCK, "LRG_LANDSCAPE_GROUND_ROCK", "rock" },
           { LRG_LANDSCAPE_GROUND_ASPHALT, "LRG_LANDSCAPE_GROUND_ASPHALT", "asphalt" })

ENUM_TYPE (LrgLandscapeLineKind, lrg_landscape_line_kind,
           { LRG_LANDSCAPE_LINE_ROAD, "LRG_LANDSCAPE_LINE_ROAD", "road" },
           { LRG_LANDSCAPE_LINE_PATH, "LRG_LANDSCAPE_LINE_PATH", "path" },
           { LRG_LANDSCAPE_LINE_STREAM, "LRG_LANDSCAPE_LINE_STREAM", "stream" },
           { LRG_LANDSCAPE_LINE_ROW, "LRG_LANDSCAPE_LINE_ROW", "row" },
           { LRG_LANDSCAPE_LINE_YARD, "LRG_LANDSCAPE_LINE_YARD", "yard" })

ENUM_TYPE (LrgLandscapePlace, lrg_landscape_place,
           { LRG_LANDSCAPE_PLACE_WOODS, "LRG_LANDSCAPE_PLACE_WOODS", "woods" },
           { LRG_LANDSCAPE_PLACE_BOUNDARY, "LRG_LANDSCAPE_PLACE_BOUNDARY", "boundary" },
           { LRG_LANDSCAPE_PLACE_HEDGEROW, "LRG_LANDSCAPE_PLACE_HEDGEROW", "hedgerow" },
           { LRG_LANDSCAPE_PLACE_FIELDS, "LRG_LANDSCAPE_PLACE_FIELDS", "fields" },
           { LRG_LANDSCAPE_PLACE_POINTS, "LRG_LANDSCAPE_PLACE_POINTS", "points" })

/* ==========================================================================
 * The document
 * ========================================================================== */

/* the four classes are tables of settings and nothing else */
#define SETTINGS_CLASS(Name, name, NAME)                                                  \
	G_DEFINE_FINAL_TYPE (Name, name, G_TYPE_OBJECT)                                    \
	static void                                                                        \
	name##_get_property (GObject *object, guint id, GValue *value, GParamSpec *pspec)  \
	{                                                                                  \
		if (id >= 1 && id <= G_N_ELEMENTS (name##_fields))                         \
			_lrg_groom_field_get (object, &name##_fields[id - 1], value);      \
		else                                                                       \
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);             \
	}                                                                                  \
	static void                                                                        \
	name##_set_property (GObject *object, guint id, const GValue *value, GParamSpec *pspec) \
	{                                                                                  \
		if (id >= 1 && id <= G_N_ELEMENTS (name##_fields))                         \
			_lrg_groom_field_set (object, &name##_fields[id - 1], value, pspec); \
		else                                                                       \
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);             \
	}                                                                                  \
	static void                                                                        \
	name##_finalize (GObject *object)                                                  \
	{                                                                                  \
		_lrg_groom_fields_clear (object, name##_fields, G_N_ELEMENTS (name##_fields)); \
		G_OBJECT_CLASS (name##_parent_class)->finalize (object);                   \
	}                                                                                  \
	static void                                                                        \
	name##_class_init (Name##Class *klass)                                             \
	{                                                                                  \
		GObjectClass *object_class = G_OBJECT_CLASS (klass);                       \
		object_class->finalize = name##_finalize;                                  \
		object_class->get_property = name##_get_property;                          \
		object_class->set_property = name##_set_property;                          \
		_lrg_groom_fields_install (object_class, name##_fields, G_N_ELEMENTS (name##_fields), 1); \
	}                                                                                  \
	static void                                                                        \
	name##_init (Name *self)                                                           \
	{                                                                                  \
		_lrg_groom_fields_init (self, name##_fields, G_N_ELEMENTS (name##_fields)); \
	}

#define F(member) G_STRUCT_OFFSET (LrgLandscapeGround, member)
static const GroomField lrg_landscape_ground_fields[] = {
	{ "kind", GROOM_FIELD_ENUM, F (kind), 0, 0, LRG_LANDSCAPE_GROUND_GRASS, 0, 0, lrg_landscape_ground_kind_get_type,
	  "What it is the material of" },
	{ "texture", GROOM_FIELD_STRING, F (texture), 0, 0, 0, 0, 0, NULL, "Procedural texture file" },
	{ "size", GROOM_FIELD_FLOAT, F (size), 0.05, 1000, 3, 0, 0, NULL, "Units one picture of it covers" },
};
#undef F
SETTINGS_CLASS (LrgLandscapeGround, lrg_landscape_ground, LANDSCAPE_GROUND)

#define F(member) G_STRUCT_OFFSET (LrgLandscapeLine, member)
static const GroomField lrg_landscape_line_fields[] = {
	{ "kind", GROOM_FIELD_ENUM, F (kind), 0, 0, LRG_LANDSCAPE_LINE_ROAD, 0, 0, lrg_landscape_line_kind_get_type,
	  "What runs there" },
	{ "points", GROOM_FIELD_STRING, F (points), 0, 0, 0, 0, 0, NULL,
	  "Where it runs: \"x z, x z, ...\"; a smooth curve goes through them" },
	{ "plant", GROOM_FIELD_STRING, F (plant), 0, 0, 0, 0, 0, NULL, "Name of the plant a row consists of" },
	{ "width", GROOM_FIELD_FLOAT, F (width), 0.1, 200, 6, 0, 0, NULL, "Width of a road, a path or the water" },
	{ "shoulder", GROOM_FIELD_FLOAT, F (shoulder), 0, 20, 0.7, 0, 0, NULL, "Width of the gravel on each side of a road" },
	{ "ditch", GROOM_FIELD_FLOAT, F (ditch), 0, 5, 0.3, 0, 0, NULL, "Depth of the ditches of a road" },
	{ "blend", GROOM_FIELD_FLOAT, F (blend), 0, 500, 18, 0, 0, NULL, "How far beside it the ground still follows" },
	{ "max-slope", GROOM_FIELD_FLOAT, F (max_slope), 0, 2, 0, 0, 0, NULL,
	  "The most a road rises over its way, by cutting and filling; 0: as the ground does" },
	{ "depth", GROOM_FIELD_FLOAT, F (depth), 0, 50, 1.1, 0, 0, NULL, "How deep a stream has cut in" },
	{ "spacing", GROOM_FIELD_FLOAT, F (spacing), 0.1, 1000, 3, 0, 0, NULL, "Units from one plant of a row to the next" },
};
#undef F
SETTINGS_CLASS (LrgLandscapeLine, lrg_landscape_line, LANDSCAPE_LINE)

#define F(member) G_STRUCT_OFFSET (LrgLandscapePlant, member)
static const GroomField lrg_landscape_plant_fields[] = {
	{ "name", GROOM_FIELD_STRING, F (name), 0, 0, 0, 0, 0, NULL, "What lines call it" },
	{ "tree", GROOM_FIELD_STRING, F (tree), 0, 0, 0, 0, 0, NULL, "Tree file" },
	{ "mesh", GROOM_FIELD_STRING, F (mesh), 0, 0, 0, 0, 0, NULL, "Mesh recipe or shape, instead of a tree" },
	{ "material", GROOM_FIELD_STRING, F (material), 0, 0, 0, 0, 0, NULL, "Procedural texture of the mesh" },
	{ "material-size", GROOM_FIELD_FLOAT, F (material_size), 0.01, 1000, 1, 0, 0, NULL, "Units one picture of it covers" },
	{ "place", GROOM_FIELD_ENUM, F (place), 0, 0, LRG_LANDSCAPE_PLACE_POINTS, 0, 0, lrg_landscape_place_get_type,
	  "Where it grows" },
	{ "share", GROOM_FIELD_FLOAT, F (share), 0, 1000, 1, 0, 0, NULL, "How common it is among those of the same place" },
	{ "spacing", GROOM_FIELD_FLOAT, F (spacing), 0.2, 10000, 8, 0, 0, NULL, "Units from one to the next" },
	{ "scale-min", GROOM_FIELD_FLOAT, F (scale_min), 0.01, 100, 0.8, 0, 0, NULL, "Smallest scale" },
	{ "scale-max", GROOM_FIELD_FLOAT, F (scale_max), 0.01, 100, 1.2, 0, 0, NULL, "Largest scale" },
	{ "points", GROOM_FIELD_STRING, F (points), 0, 0, 0, 0, 0, NULL, "Single ones: \"x z, x z, ...\"" },
	{ "follow-slope", GROOM_FIELD_BOOLEAN, F (follow_slope), 0, 1, 0, 0, 0, NULL, "Sinks it to the lower ground beside it" },
	{ "cast-shadows", GROOM_FIELD_BOOLEAN, F (cast_shadows), 0, 1, 1, 0, 0, NULL, "Whether it casts shadows" },
};
#undef F
SETTINGS_CLASS (LrgLandscapePlant, lrg_landscape_plant, LANDSCAPE_PLANT)

G_DEFINE_FINAL_TYPE (LrgLandscape, lrg_landscape, G_TYPE_OBJECT)

#define F(member) G_STRUCT_OFFSET (LrgLandscape, member)
static const GroomField land_fields[] = {
	{ "name", GROOM_FIELD_STRING, F (name), 0, 0, 0, 0, 0, NULL, "Name" },
	{ "seed", GROOM_FIELD_UINT, F (seed), 0, G_MAXUINT32, 1, 0, 0, NULL, "Another number, another land" },
	{ "cells", GROOM_FIELD_UINT, F (cells), 256, 4096, 1536, 0, 0, NULL, "Heights along one side; a multiple of 64" },
	{ "cell-size", GROOM_FIELD_FLOAT, F (cell_size), 0.5, 32, 2.5, 0, 0, NULL, "Units between two heights" },
	{ "hills", GROOM_FIELD_FLOAT, F (hills), 0, 2000, 45, 0, 0, NULL, "Height of the hills" },
	{ "hill-size", GROOM_FIELD_FLOAT, F (hill_size), 10, 10000, 620, 0, 0, NULL, "Units from one hill to the next" },
	{ "rim", GROOM_FIELD_FLOAT, F (rim), 0, 4000, 90, 0, 0, NULL, "How much higher the land gets toward its edge" },
	{ "calm", GROOM_FIELD_FLOAT, F (calm), 0, 10000, 90, 0, 0, NULL, "Radius around the origin that is flat" },
	{ "calm-border", GROOM_FIELD_FLOAT, F (calm_border), 1, 10000, 420, 0, 0, NULL, "Units until the hills have their height" },
	{ "clearing", GROOM_FIELD_FLOAT, F (clearing), 0, 10000, 45, 0, 0, NULL,
	  "Radius around the origin where nothing grows by itself" },
	{ "field-size", GROOM_FIELD_FLOAT, F (field_size), 0, 5000, 150, 0, 0, NULL, "Size of the fields, 0 for open land" },
	{ "woods", GROOM_FIELD_FLOAT, F (woods), 0, 1, 0.16, 0, 0, NULL, "Share of the land under trees" },
	{ "wood-size", GROOM_FIELD_FLOAT, F (wood_size), 10, 5000, 260, 0, 0, NULL, "Size of a wood" },
	{ "grass", GROOM_FIELD_FLOAT, F (grass), 0, 3, 0.32, 0, 0, NULL, "Height of tall grass, 0 for none" },
	{ "wetness", GROOM_FIELD_FLOAT, F (wetness), 0, 1, 0, 0, 0, NULL, "Puddles on roads and yards" },
};
#undef F

enum
{
	PROP_GROUNDS = G_N_ELEMENTS (land_fields) + 1,
	PROP_LINES,
	PROP_PLANTS
};

static void
lrg_landscape_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgLandscape *self = LRG_LANDSCAPE (object);

	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (land_fields))
		_lrg_groom_field_get (object, &land_fields[prop_id - 1], value);
	else if (prop_id == PROP_GROUNDS)
		g_value_set_object (value, self->grounds);
	else if (prop_id == PROP_LINES)
		g_value_set_object (value, self->lines);
	else if (prop_id == PROP_PLANTS)
		g_value_set_object (value, self->plants);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_landscape_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (land_fields))
		_lrg_groom_field_set (object, &land_fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_landscape_finalize (GObject *object)
{
	LrgLandscape *self = LRG_LANDSCAPE (object);

	_lrg_groom_fields_clear (self, land_fields, G_N_ELEMENTS (land_fields));
	g_object_unref (self->grounds);
	g_object_unref (self->lines);
	g_object_unref (self->plants);
	g_free (self->directory);
	G_OBJECT_CLASS (lrg_landscape_parent_class)->finalize (object);
}

static void
install_list (GObjectClass *klass,
              guint         id,
              const gchar  *name,
              const gchar  *blurb,
              GType         item)
{
	GParamSpec *pspec = g_param_spec_object (name, NULL, blurb, G_TYPE_LIST_MODEL, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	lrg_data_loader_set_param_item_type (pspec, item);
	g_object_class_install_property (klass, id, pspec);
}

static void
lrg_landscape_class_init (LrgLandscapeClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_landscape_finalize;
	object_class->get_property = lrg_landscape_get_property;
	object_class->set_property = lrg_landscape_set_property;
	_lrg_groom_fields_install (object_class, land_fields, G_N_ELEMENTS (land_fields), 1);
	install_list (object_class, PROP_GROUNDS, "grounds", "Materials of the ground", LRG_TYPE_LANDSCAPE_GROUND);
	install_list (object_class, PROP_LINES, "lines", "Roads, paths, streams, rows and yards", LRG_TYPE_LANDSCAPE_LINE);
	install_list (object_class, PROP_PLANTS, "plants", "What grows and stands on the land", LRG_TYPE_LANDSCAPE_PLANT);
}

static void
lrg_landscape_init (LrgLandscape *self)
{
	_lrg_groom_fields_init (self, land_fields, G_N_ELEMENTS (land_fields));
	self->grounds = g_list_store_new (LRG_TYPE_LANDSCAPE_GROUND);
	self->lines = g_list_store_new (LRG_TYPE_LANDSCAPE_LINE);
	self->plants = g_list_store_new (LRG_TYPE_LANDSCAPE_PLANT);
}

LrgLandscape *
lrg_landscape_new (void)
{
	return (LrgLandscape *) g_object_new (LRG_TYPE_LANDSCAPE, NULL);
}

void
lrg_landscape_add_ground (LrgLandscape       *self,
                          LrgLandscapeGround *ground)
{
	g_return_if_fail (LRG_IS_LANDSCAPE (self) && LRG_IS_LANDSCAPE_GROUND (ground));
	g_list_store_append (self->grounds, ground);
}

void
lrg_landscape_add_line (LrgLandscape     *self,
                        LrgLandscapeLine *line)
{
	g_return_if_fail (LRG_IS_LANDSCAPE (self) && LRG_IS_LANDSCAPE_LINE (line));
	g_list_store_append (self->lines, line);
}

void
lrg_landscape_add_plant (LrgLandscape      *self,
                         LrgLandscapePlant *plant)
{
	g_return_if_fail (LRG_IS_LANDSCAPE (self) && LRG_IS_LANDSCAPE_PLANT (plant));
	g_list_store_append (self->plants, plant);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static LrgDataLoader *
new_loader (void)
{
	g_autoptr(LrgRegistry)  registry = lrg_registry_new ();
	LrgDataLoader          *loader = lrg_data_loader_new ();

	lrg_registry_register (registry, "landscape", LRG_TYPE_LANDSCAPE);
	lrg_registry_register (registry, "ground", LRG_TYPE_LANDSCAPE_GROUND);
	lrg_registry_register (registry, "line", LRG_TYPE_LANDSCAPE_LINE);
	lrg_registry_register (registry, "plant", LRG_TYPE_LANDSCAPE_PLANT);
	lrg_data_loader_set_registry (loader, registry);
	return loader;
}

/* "x z, x z" as pairs; NULL and a reason when it is something else. */
static GArray *
read_points (const gchar  *text,
             const gchar **out_problem)
{
	g_auto(GStrv)      parts = g_strsplit (text != NULL ? text : "", ",", -1);
	g_autoptr(GArray)  points = g_array_new (FALSE, FALSE, 2 * sizeof (gfloat));
	guint              i;

	for (i = 0; parts[i] != NULL; i++)
	{
		gchar   *rest = parts[i];
		gfloat   pair[2];
		guint    k;

		if (*g_strstrip (rest) == '\0' && parts[i + 1] == NULL)
			break;
		for (k = 0; k < 2; k++)
		{
			gchar *end = NULL;

			pair[k] = (gfloat) g_ascii_strtod (rest, &end);
			if (end == rest || !isfinite (pair[k]) || fabsf (pair[k]) > 1e6f)
			{
				*out_problem = "points: expected \"x z, x z, ...\"";
				return NULL;
			}
			rest = end;
		}
		if (*g_strstrip (rest) != '\0')
		{
			*out_problem = "points: expected \"x z, x z, ...\"";
			return NULL;
		}
		g_array_append_val (points, pair);
		if (points->len > 4096)
		{
			*out_problem = "points: more than 4096";
			return NULL;
		}
	}
	return (GArray *) g_steal_pointer (&points);
}

/* The way from the first point to the last. */
static gfloat
length_of (const GArray *points)
{
	const gfloat *p = (const gfloat *) (gconstpointer) points->data;
	gfloat        length = 0.0f;
	guint         i;

	for (i = 0; i + 1 < points->len; i++)
		length += hypotf (p[i * 2 + 2] - p[i * 2], p[i * 2 + 3] - p[i * 2 + 1]);
	return length;
}

static gboolean
is_plant (LrgLandscape *self,
          const gchar  *name)
{
	guint i;

	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->plants)); i++)
	{
		g_autoptr(LrgLandscapePlant) plant = (LrgLandscapePlant *) g_list_model_get_item (G_LIST_MODEL (self->plants), i);

		if (g_strcmp0 (plant->name, name) == 0)
			return TRUE;
	}
	return FALSE;
}

/* What is wrong with item @i of a list, or NULL. */
static const gchar *
item_problem (LrgLandscape *self,
              gpointer      item)
{
	const gchar       *problem = _lrg_groom_fields_problem (item);
	g_autoptr(GArray)  points = NULL;

	if (problem != NULL)
		return problem;
	if (LRG_IS_LANDSCAPE_LINE (item))
	{
		LrgLandscapeLine *line = (LrgLandscapeLine *) item;

		points = read_points (line->points, &problem);
		if (points != NULL && points->len < (line->kind == LRG_LANDSCAPE_LINE_YARD ? 3u : 2u))
			return "points: too few";
		if (points != NULL && line->kind == LRG_LANDSCAPE_LINE_YARD && points->len > MOST_CORNERS)
			return "points: too many for a yard";
		if (points != NULL && length_of (points) > MOST_LENGTH)
			return "points: too far apart";
		if (points != NULL && line->kind == LRG_LANDSCAPE_LINE_ROW && !is_plant (self, line->plant))
			return "plant: no plant has this name";
	}
	else if (LRG_IS_LANDSCAPE_PLANT (item))
	{
		LrgLandscapePlant *plant = (LrgLandscapePlant *) item;

		points = read_points (plant->points, &problem);
		if (points != NULL && (plant->tree != NULL) == (plant->mesh != NULL))
			return "tree: expected either a tree or a mesh";
	}
	return problem;
}

/* Takes @self. */
static LrgLandscape *
check_document (LrgLandscape  *self,
                const gchar   *source,
                GError       **error)
{
	static const gchar *const names[3] = { "grounds", "lines", "plants" };
	guint k, i;

	if (self == NULL)
		return NULL;
	if (_lrg_groom_fields_problem (self) != NULL)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /%s", source,
		             _lrg_groom_fields_problem (self));
		g_object_unref (self);
		return NULL;
	}
	if (self->field_size > 0.0f && self->field_size * MOST_FIELDS < (gfloat) self->cells * self->cell_size)
	{
		g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY,
		             "%s: /field-size: expected 0 or at least %g on land of this size", source,
		             (gdouble) ((gfloat) self->cells * self->cell_size / MOST_FIELDS));
		g_object_unref (self);
		return NULL;
	}
	for (k = 0; k < 3; k++)
	{
		GListModel *list = G_LIST_MODEL (k == 0 ? self->grounds : k == 1 ? self->lines : self->plants);

		for (i = 0; i < g_list_model_get_n_items (list); i++)
		{
			g_autoptr(GObject) item = (GObject *) g_list_model_get_item (list, i);
			const gchar       *problem = item_problem (self, item);

			if (problem == NULL)
				continue;
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: /%s/%u/%s", source, names[k],
			             i, problem);
			g_object_unref (self);
			return NULL;
		}
	}
	return self;
}

/* The document at @path, and in @out_text the very bytes it was read from. */
static LrgLandscape *
load_file (const gchar  *path,
           GBytes      **out_text,
           GError      **error)
{
	g_autoptr(LrgDataLoader)  loader = new_loader ();
	gchar                    *contents = NULL;
	gsize                     length = 0;
	LrgLandscape             *self;

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	*out_text = g_bytes_new_take (contents, length);
	self = check_document ((LrgLandscape *) lrg_data_loader_load_composite_data (loader, contents, (gssize) length,
	                                                                             LRG_TYPE_LANDSCAPE, path, error),
	                       path, error);
	if (self != NULL)
		self->directory = g_path_get_dirname (path);
	return self;
}

LrgLandscape *
lrg_landscape_new_from_file (const gchar  *path,
                             GError      **error)
{
	g_autoptr(GBytes) text = NULL;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_file (path, &text, error);
}

LrgLandscape *
lrg_landscape_new_from_data (const gchar  *data,
                             gssize        length,
                             GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	loader = new_loader ();
	return check_document ((LrgLandscape *) lrg_data_loader_load_composite_data (loader, data, length, LRG_TYPE_LANDSCAPE,
	                                                                             NULL, error),
	                       "landscape", error);
}

gboolean
lrg_landscape_save_to_file (LrgLandscape  *self,
                            const gchar   *path,
                            GError       **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (LRG_IS_LANDSCAPE (self) && path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	loader = new_loader ();
	return lrg_data_loader_save_to_file (loader, G_OBJECT (self), path, error);
}

/* ==========================================================================
 * Lines
 * ========================================================================== */

/* A line as a chain of short steps. */
typedef struct
{
	guint   n;
	gfloat *x, *z;
	gfloat *way;          /* along it from its beginning */
	gfloat *y;            /* its own height */
} Chain;

static void
chain_clear (Chain *c)
{
	g_free (c->x);
	g_free (c->z);
	g_free (c->way);
	g_free (c->y);
	memset (c, 0, sizeof *c);
}

static gfloat
curve (gfloat a,
       gfloat b,
       gfloat c,
       gfloat d,
       gfloat t)
{
	/* through b and c (Catmull and Rom) */
	return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}

/* The smooth curve through @points, in steps of about @step units. */
static Chain
chain_new (const GArray *points,
           gfloat        step)
{
	g_autoptr(GArray)  out = g_array_new (FALSE, FALSE, 2 * sizeof (gfloat));
	const gfloat      *p = (const gfloat *) (gconstpointer) points->data;
	const guint        n = points->len;
	Chain              c;
	guint              i, k;

	for (i = 0; i + 1 < n; i++)
	{
		const gfloat *a = p + (i > 0 ? i - 1 : 0) * 2, *b = p + i * 2, *d = p + (i + 1) * 2, *e = p + MIN (i + 2, n - 1) * 2;
		const guint   steps = MAX ((guint) ceilf (hypotf (d[0] - b[0], d[1] - b[1]) / step), 1);

		for (k = 0; k < steps; k++)
		{
			const gfloat t = (gfloat) k / (gfloat) steps;
			const gfloat at[2] = { curve (a[0], b[0], d[0], e[0], t), curve (a[1], b[1], d[1], e[1], t) };

			g_array_append_val (out, at);
		}
	}
	g_array_append_vals (out, p + (n - 1) * 2, 1);
	c.n = out->len;
	c.x = g_new (gfloat, c.n);
	c.z = g_new (gfloat, c.n);
	c.way = g_new0 (gfloat, c.n);
	c.y = g_new0 (gfloat, c.n);
	for (i = 0; i < c.n; i++)
	{
		c.x[i] = ((const gfloat *) (gconstpointer) out->data)[i * 2];
		c.z[i] = ((const gfloat *) (gconstpointer) out->data)[i * 2 + 1];
		if (i > 0)
			c.way[i] = c.way[i - 1] + hypotf (c.x[i] - c.x[i - 1], c.z[i] - c.z[i - 1]);
	}
	return c;
}

/* A square of samples of the ground, coarse or fine. */
typedef struct
{
	guint   n;
	gfloat  cell;
	gfloat  start;        /* place of the first sample, on both axes */
	gfloat *h;
	gfloat *near;         /* distance from the edge of the nearest line, below 0 on it */
	gfloat *road;         /* 2 each */
	gfloat *stream;       /* from the middle, signed */
	gfloat *path;
	gfloat *yard;         /* from the outline, below 0 inside */
} Grid;

typedef struct
{
	Grid        *grid;
	const Chain *chain;
	gfloat       reach;
	gfloat      *best;    /* distance, G_MAXFLOAT where the chain is out of reach */
	gfloat      *at;      /* 3 each: signed distance, way, height of the chain */
} Trace;

/* The nearest point of a chain for every sample it reaches. */
static void
trace_row (guint    row,
           gpointer user_data)
{
	Trace        *t = (Trace *) user_data;
	const Grid   *g = t->grid;
	const Chain  *c = t->chain;
	const gfloat  z = g->start + (gfloat) row * g->cell;
	gfloat       *best = t->best + (gsize) row * g->n;
	gfloat       *at = t->at + (gsize) row * g->n * 3;
	guint         i, x;

	for (x = 0; x < g->n; x++)
		best[x] = G_MAXFLOAT;
	for (i = 0; i + 1 < c->n; i++)
	{
		const gfloat ax = c->x[i], az = c->z[i], bx = c->x[i + 1] - ax, bz = c->z[i + 1] - az;
		const gfloat length2 = MAX (bx * bx + bz * bz, 1e-9f);
		gint         x0, x1, k;

		if (z < MIN (az, az + bz) - t->reach || z > MAX (az, az + bz) + t->reach)
			continue;
		x0 = (gint) floorf ((MIN (ax, ax + bx) - t->reach - g->start) / g->cell);
		x1 = (gint) ceilf ((MAX (ax, ax + bx) + t->reach - g->start) / g->cell);
		for (k = MAX (x0, 0); k <= MIN (x1, (gint) g->n - 1); k++)
		{
			const gfloat px = g->start + (gfloat) k * g->cell - ax, pz = z - az;
			const gfloat u = CLAMP ((px * bx + pz * bz) / length2, 0.0f, 1.0f);
			const gfloat d = hypotf (px - u * bx, pz - u * bz);

			if (d >= best[k] || d > t->reach)
				continue;
			best[k] = d;
			at[k * 3] = px * bz - pz * bx > 0.0f ? -d : d;
			at[k * 3 + 1] = c->way[i] + u * (c->way[i + 1] - c->way[i]);
			at[k * 3 + 2] = c->y[i] + u * (c->y[i + 1] - c->y[i]);
		}
	}
}

/* The height of what @line leaves of the ground @h, @d from its middle. */
static gfloat
shape_line (const LrgLandscapeLine *line,
            gfloat                  h,
            gfloat                  d,
            gfloat                  y)
{
	const gfloat a = fabsf (d), half = 0.5f * line->width;
	gfloat       cut, edge;

	switch (line->kind)
	{
	case LRG_LANDSCAPE_LINE_ROAD:
		if (a <= half)
			return y - 0.05f * (a / half) * (a / half);
		if (a <= half + line->shoulder)
			return y - 0.05f - 0.05f * (a - half) / MAX (line->shoulder, 0.01f);
		edge = half + line->shoulder;
		cut = (a - edge) / DITCH_WIDTH;
		if (cut < 1.0f)
			return y - 0.10f + 0.08f * cut - line->ditch * 0.5f * (1.0f - cosf (cut * 2.0f * PI_F));
		return (y - 0.02f) + (h - (y - 0.02f)) * groom_smooth (edge + DITCH_WIDTH, edge + DITCH_WIDTH + MAX (line->blend, 0.1f), a);
	case LRG_LANDSCAPE_LINE_STREAM:
		/* the water is the flat bottom; its banks are steep, then ease out */
		if (a <= half)
			return y - line->depth;
		cut = groom_smooth (half, half + line->depth * 2.2f + 0.5f, a);
		return (y - line->depth) + (h - (y - line->depth)) * cut;
	case LRG_LANDSCAPE_LINE_PATH:
	default:
		/* two shallow tracks */
		cut = expf (-powf ((a - 0.27f * line->width) / (0.14f * line->width), 2.0f));
		return h - 0.05f * cut;
	}
}

/* The ground follows @line; the grid remembers how far away it is. */
static void
apply_chain (Grid                   *g,
             const LrgLandscapeLine *line,
             const Chain            *chain)
{
	const gfloat half = 0.5f * line->width;
	const gsize  n = (gsize) g->n * g->n;
	Trace        t;
	gsize        i;

	t.grid = g;
	t.chain = chain;
	t.reach = half + (line->kind == LRG_LANDSCAPE_LINE_ROAD ? line->shoulder + DITCH_WIDTH + line->blend :
	                  line->kind == LRG_LANDSCAPE_LINE_STREAM ? line->depth * 2.2f + 0.5f : 1.0f);
	t.reach = MAX (t.reach, LAND_LINE_REACH);
	t.best = g_new (gfloat, n);
	t.at = g_new (gfloat, n * 3);
	lrg_parallel_rows (g->n, trace_row, &t);
	for (i = 0; i < n; i++)
	{
		const gfloat d = t.at[i * 3];
		gfloat       edge;

		if (t.best[i] == G_MAXFLOAT)
			continue;
		g->h[i] = shape_line (line, g->h[i], d, t.at[i * 3 + 2]);
		edge = t.best[i] - half - (line->kind == LRG_LANDSCAPE_LINE_ROAD ? line->shoulder + 0.5f * DITCH_WIDTH : 0.0f);
		g->near[i] = MIN (g->near[i], edge);
		if (line->kind == LRG_LANDSCAPE_LINE_ROAD && t.best[i] < fabsf (g->road[i * 2]))
		{
			g->road[i * 2] = d;
			g->road[i * 2 + 1] = t.at[i * 3 + 1];
		}
		if (line->kind == LRG_LANDSCAPE_LINE_STREAM && t.best[i] < fabsf (g->stream[i]))
			g->stream[i] = d;
		if (line->kind == LRG_LANDSCAPE_LINE_PATH && t.best[i] < fabsf (g->path[i]))
			g->path[i] = d;
	}
	g_free (t.best);
	g_free (t.at);
}

/* A flat place with an outline. */
static void
apply_yard (Grid                   *g,
            const LrgLandscapeLine *line,
            const GArray           *points,
            gfloat                  y)
{
	const gfloat *p = (const gfloat *) (gconstpointer) points->data;
	const gfloat  blend = MIN (line->blend, 1.6f);
	gint          from[2], to[2];
	gint          ix, iz;
	guint         i;

	/* nothing asks for its distance further away than lines reach */
	for (i = 0; i < 2; i++)
	{
		gfloat low = G_MAXFLOAT, high = -G_MAXFLOAT;
		guint  k;

		for (k = 0; k < points->len; k++)
		{
			low = MIN (low, p[k * 2 + i]);
			high = MAX (high, p[k * 2 + i]);
		}
		from[i] = (gint) CLAMP ((low - 2.0f * LAND_LINE_REACH - g->start) / g->cell, 0.0f, (gfloat) g->n);
		to[i] = (gint) CLAMP ((high + 2.0f * LAND_LINE_REACH - g->start) / g->cell + 1.0f, 0.0f, (gfloat) g->n);
	}
	for (iz = from[1]; iz < to[1]; iz++)
		for (ix = from[0]; ix < to[0]; ix++)
		{
			const gfloat x = g->start + (gfloat) ix * g->cell, z = g->start + (gfloat) iz * g->cell;
			const gsize  at = (gsize) iz * g->n + (gsize) ix;
			gfloat       d2 = G_MAXFLOAT, d;
			gboolean     inside = FALSE;

			for (i = 0; i < points->len; i++)
			{
				const gfloat *a = p + i * 2, *b = p + (i + 1) % points->len * 2;
				const gfloat  ex = b[0] - a[0], ez = b[1] - a[1], wx = x - a[0], wz = z - a[1];
				const gfloat  u = CLAMP ((wx * ex + wz * ez) / MAX (ex * ex + ez * ez, 1e-9f), 0.0f, 1.0f);
				const gfloat  dx = wx - u * ex, dz = wz - u * ez;

				d2 = MIN (d2, dx * dx + dz * dz);
				if ((a[1] > z) != (b[1] > z) && x < ex * (z - a[1]) / ez + a[0])
					inside = !inside;
			}
			d = inside ? -sqrtf (d2) : sqrtf (d2);
			g->yard[at] = MIN (g->yard[at], d);
			g->near[at] = MIN (g->near[at], d);
			if (d < blend)
				g->h[at] = (y - 0.012f) + (g->h[at] - (y - 0.012f)) * groom_smooth (0.0f, MAX (blend, 0.05f), d);
		}
}

/* ==========================================================================
 * Making the land
 * ========================================================================== */

typedef struct
{
	LrgLandscape *self;
	LandData     *land;
	Grid          grid;
	GPtrArray    *lines;     /* LrgLandscapeLine */
	GPtrArray    *points;    /* GArray of each line */
	GArray       *chains;    /* Chain of each line, empty for yards */
	GPtrArray    *plants;    /* LrgLandscapePlant */
	guint32       seed;
	gfloat        turn[2];   /* of the fields */
	gfloat        home[2];   /* the origin among them */
	guint         places;    /* tried for plants so far */
} Making;

/* Whether there is one more place to try. */
static gboolean
may_try (Making *m)
{
	return ++m->places < MOST_PLACES;
}

static gfloat
noise (gfloat  x,
       gfloat  z,
       gfloat  size,
       gint    octaves,
       guint32 seed)
{
	return lrg_noise_fbm2 (x / size, z / size, octaves, 2.0f, 0.5f, 0.0f, seed);
}

/* Hills, without lines. */
static gfloat
hill_at (const Making *m,
         gfloat        x,
         gfloat        z)
{
	const LrgLandscape *l = m->self;
	const gfloat        far = hypotf (x, z);
	const gfloat        rise = groom_smooth (l->calm, l->calm + l->calm_border, far);
	const gfloat        edge = groom_smooth (0.45f, 1.0f, far / m->land->half);
	const gfloat        bend = 0.35f * l->hill_size;
	gfloat              hx, hz, h;

	if (rise <= 0.0f)
		return 0.0f;
	hx = x + bend * lrg_noise_simplex2 (x / (2.2f * l->hill_size), z / (2.2f * l->hill_size), m->seed + 1U);
	hz = z + bend * lrg_noise_simplex2 (x / (2.2f * l->hill_size), z / (2.2f * l->hill_size), m->seed + 2U);
	h = 0.5f + 0.5f * noise (hx, hz, l->hill_size, 6, m->seed + 3U);
	h = l->hills * powf (CLAMP (h, 0.0f, 1.0f), 1.35f);
	h += l->rim * edge * edge * (0.55f + 0.9f * CLAMP (0.5f + 0.5f * noise (x, z, 1.9f * l->hill_size, 5, m->seed + 4U), 0.0f, 1.0f));
	return rise * h;
}

static void
hill_row (guint    row,
          gpointer user_data)
{
	const Making *m = (const Making *) user_data;
	const Grid   *g = &m->grid;
	const gfloat  z = g->start + (gfloat) row * g->cell;
	guint         i;

	for (i = 0; i < g->n; i++)
		g->h[(gsize) row * g->n + i] = hill_at (m, g->start + (gfloat) i * g->cell, z);
}

/* The bent chessboard: where @u, @v of it lies, and the reverse. */
static void
field_to_land (const Making *m,
               gfloat        u,
               gfloat        v,
               gfloat       *out)
{
	const gfloat s = m->self->field_size, bend = 0.24f * s, size = 3.1f * s;
	const gfloat x = m->turn[0] * u - m->turn[1] * v, z = m->turn[1] * u + m->turn[0] * v;

	out[0] = x + bend * lrg_noise_simplex2 (u / size, v / size, m->seed + 21U);
	out[1] = z + bend * lrg_noise_simplex2 (u / size, v / size, m->seed + 22U);
}

static void
land_to_field (const Making *m,
               gfloat        x,
               gfloat        z,
               gfloat       *out)
{
	guint i;

	out[0] = m->turn[0] * x + m->turn[1] * z;
	out[1] = m->turn[0] * z - m->turn[1] * x;
	for (i = 0; i < 4; i++)
	{
		gfloat at[2], dx, dz;

		field_to_land (m, out[0], out[1], at);
		dx = x - at[0];
		dz = z - at[1];
		out[0] += m->turn[0] * dx + m->turn[1] * dz;
		out[1] += m->turn[0] * dz - m->turn[1] * dx;
	}
}

/* How much of a wood there is, 0 .. 1; its edge is at one half. */
static gfloat
wood_at (const Making *m,
         gfloat        x,
         gfloat        z)
{
	const LrgLandscape *l = m->self;
	/* half the noise lies between -0.2 and 0.2 */
	const gfloat limit = 0.62f - 1.05f * l->woods;
	gfloat       v;

	if (l->woods <= 0.0f || hypotf (x, z) < 1.6f * MAX (l->clearing, 30.0f))
		return 0.0f;
	v = noise (x, z, l->wood_size, 4, m->seed + 31U);
	return groom_smooth (limit - 0.05f, limit + 0.05f, v);
}

static gfloat
grid_height (const gfloat *h,
             guint         n,
             gfloat        x,
             gfloat        z)
{
	const guint  ix = (guint) CLAMP (x, 0.0f, (gfloat) (n - 2)), iz = (guint) CLAMP (z, 0.0f, (gfloat) (n - 2));
	const gfloat fx = CLAMP (x - (gfloat) ix, 0.0f, 1.0f), fz = CLAMP (z - (gfloat) iz, 0.0f, 1.0f);
	const gfloat *a = h + (gsize) iz * n + ix, *b = a + n;

	return (a[0] + (a[1] - a[0]) * fx) * (1.0f - fz) + (b[0] + (b[1] - b[0]) * fx) * fz;
}

/* keep in step with landHeight() in lrg-landscape-component.c */
gboolean
_lrg_land_height (const LandData *land,
                  gfloat          x,
                  gfloat          z,
                  gfloat         *out_height)
{
	const gfloat half = 0.5f * LAND_NEAR_CELL * (LAND_NEAR_N - 1);
	const gfloat far = MAX (fabsf (x), fabsf (z));
	gfloat       h;

	*out_height = 0.0f;
	if (!(far <= land->half))
		return FALSE;
	h = grid_height (land->heights, land->n, (x + land->half) / land->cell, (z + land->half) / land->cell);
	if (land->fine != NULL && far < half)
	{
		const gfloat f = grid_height (land->fine, LAND_NEAR_N, (x + half) / LAND_NEAR_CELL, (z + half) / LAND_NEAR_CELL);

		h += (f - h) * (1.0f - groom_smooth (half - 16.0f, half - 1.0f, far));
	}
	*out_height = h;
	return TRUE;
}

/* Lowers @above to what can be reached from each place at a slope of @most, and lifts @below. */
static void
reach_down (const Chain *c,
            gfloat       most,
            gfloat      *above,
            gfloat      *below)
{
	guint k;

	for (k = 1; k < 2 * c->n - 1; k++)
	{
		const guint  to = k < c->n ? k : 2 * c->n - 2 - k, from = k < c->n ? to - 1 : to + 1;
		const gfloat rise = most * hypotf (c->x[to] - c->x[from], c->z[to] - c->z[from]);

		above[to] = MAX (above[to], above[from] - rise);
		below[to] = MIN (below[to], below[from] + rise);
	}
}

/* Makes a line nowhere steeper than @most: halfway between the lowest such line above it and the
 * highest below it, so that as much is cut as is filled.  Within @calm of the middle it stays on
 * the ground, and rises from there. */
static void
ease_slope (Making *m,
            Chain  *c,
            gfloat  most)
{
	const gint         window = 5;
	g_autofree gfloat *above = g_memdup2 (c->y, c->n * sizeof (gfloat));
	g_autofree gfloat *below = g_memdup2 (c->y, c->n * sizeof (gfloat));
	g_autofree gfloat *low = g_new (gfloat, c->n);
	g_autofree gfloat *high = g_new (gfloat, c->n);
	guint              k;

	for (k = 0; k < c->n; k++)
	{
		const gboolean held = hypotf (c->x[k], c->z[k]) < m->self->calm;
		const gfloat   raw = hill_at (m, c->x[k], c->z[k]);

		low[k] = held ? raw : -1e6f;
		high[k] = held ? raw : 1e6f;
	}
	reach_down (c, most, above, below);
	reach_down (c, most, low, high);
	for (k = 0; k < c->n; k++)
		above[k] = CLAMP (0.5f * (above[k] + below[k]), low[k], MAX (low[k], high[k]));
	/* no kink where it begins to rise */
	for (k = 0; k < c->n; k++)
	{
		gfloat total = 0.0f;
		gint   j;

		for (j = -window; j <= window; j++)
			total += above[CLAMP ((gint) k + j, 0, (gint) c->n - 1)];
		c->y[k] = total / (gfloat) (2 * window + 1);
	}
}

/* The lines' own heights: the ground they cross, evened out. */
static void
level_chains (Making *m)
{
	guint i, k, pass;

	for (i = 0; i < m->lines->len; i++)
	{
		const LrgLandscapeLine *line = (const LrgLandscapeLine *) g_ptr_array_index (m->lines, i);
		Chain                  *c = &g_array_index (m->chains, Chain, i);
		const gint              window = line->kind == LRG_LANDSCAPE_LINE_ROAD ? 28 : 5;
		g_autofree gfloat      *sum = NULL;

		if (c->n == 0)
			continue;
		for (k = 0; k < c->n; k++)
			c->y[k] = hill_at (m, c->x[k], c->z[k]);
		sum = g_new (gfloat, c->n);
		for (pass = 0; pass < 3; pass++)
		{
			for (k = 0; k < c->n; k++)
			{
				gfloat total = 0.0f;
				gint   j;

				for (j = -window; j <= window; j++)
					total += c->y[CLAMP ((gint) k + j, 0, (gint) c->n - 1)];
				sum[k] = total / (gfloat) (2 * window + 1);
			}
			memcpy (c->y, sum, c->n * sizeof (gfloat));
		}
		if (line->kind == LRG_LANDSCAPE_LINE_ROAD && line->max_slope > 0.0f)
		{
			ease_slope (m, c, line->max_slope);
			continue;
		}
		/* what is flat already stays at its height */
		for (k = 0; k < c->n; k++)
		{
			const gfloat raw = hill_at (m, c->x[k], c->z[k]);

			c->y[k] = raw + (c->y[k] - raw) * groom_smooth (m->self->calm, m->self->calm + 80.0f, hypotf (c->x[k], c->z[k]));
		}
	}
}

static void
grid_init (Grid   *g,
           guint   n,
           gfloat  cell)
{
	const gsize count = (gsize) n * n;
	gsize       i;

	g->n = n;
	g->cell = cell;
	g->start = -0.5f * cell * (gfloat) (n - 1);
	g->h = g_new (gfloat, count);
	g->near = g_new (gfloat, count);
	g->road = g_new (gfloat, count * 2);
	g->stream = g_new (gfloat, count);
	g->path = g_new (gfloat, count);
	g->yard = g_new (gfloat, count);
	for (i = 0; i < count; i++)
	{
		g->near[i] = g->stream[i] = g->path[i] = g->yard[i] = 1000.0f;
		g->road[i * 2] = 1000.0f;
		g->road[i * 2 + 1] = 0.0f;
	}
}

static void
grid_clear (Grid *g)
{
	g_free (g->h);
	g_free (g->near);
	g_free (g->road);
	g_free (g->stream);
	g_free (g->path);
	g_free (g->yard);
	memset (g, 0, sizeof *g);
}

/* Hills, then streams, paths, roads and yards, each over what was there. */
static void
fill_grid (Making *m,
           guint   n,
           gfloat  cell)
{
	static const gint order[4] = { LRG_LANDSCAPE_LINE_STREAM, LRG_LANDSCAPE_LINE_PATH, LRG_LANDSCAPE_LINE_ROAD,
	                               LRG_LANDSCAPE_LINE_YARD };
	guint k, i;

	grid_init (&m->grid, n, cell);
	lrg_parallel_rows (n, hill_row, m);
	for (k = 0; k < G_N_ELEMENTS (order); k++)
		for (i = 0; i < m->lines->len; i++)
		{
			const LrgLandscapeLine *line = (const LrgLandscapeLine *) g_ptr_array_index (m->lines, i);
			const GArray           *points = (const GArray *) g_ptr_array_index (m->points, i);

			if (line->kind != order[k])
				continue;
			if (line->kind == LRG_LANDSCAPE_LINE_YARD)
				apply_yard (&m->grid, line, points, hill_at (m, ((const gfloat *) (gconstpointer) points->data)[0],
				                                             ((const gfloat *) (gconstpointer) points->data)[1]));
			else
				apply_chain (&m->grid, line, &g_array_index (m->chains, Chain, i));
		}
}

static guint8
byte_of (gfloat value)
{
	return (guint8) (CLAMP (value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* What the ground looks like: normals, materials, colours, grass. */
static void
paint_row (guint    row,
           gpointer user_data)
{
	const Making       *m = (const Making *) user_data;
	const LrgLandscape *l = m->self;
	const Grid         *g = &m->grid;
	LandData           *land = m->land;
	const guint         n = g->n;
	const gfloat        z = g->start + (gfloat) row * g->cell;
	const gfloat        s = MAX (l->field_size, 1.0f);
	guint               i;

	for (i = 0; i < n; i++)
	{
		const gsize   at = (gsize) row * n + i;
		const gfloat  x = g->start + (gfloat) i * g->cell;
		const gfloat *h = g->h;
		const gfloat  dx = h[(gsize) row * n + MIN (i + 1, n - 1)] - h[(gsize) row * n + (i > 0 ? i - 1 : 0)];
		const gfloat  dz = h[(gsize) MIN (row + 1, n - 1) * n + i] - h[(gsize) (row > 0 ? row - 1 : 0) * n + i];
		const GroomV3 normal = gv_unit_or (gv (-dx, 2.0f * g->cell, -dz), gv (0.0f, 1.0f, 0.0f));
		const gfloat  wood = wood_at (m, x, z);
		const gfloat  broad = noise (x, z, 95.0f, 4, m->seed + 41U);
		const gfloat  patch = noise (x, z, 17.0f, 3, m->seed + 42U);
		gfloat        hay = 0.0f, earth = 0.0f, gravel = 0.0f, rock, tall = 0.55f;
		gfloat        tint[3] = { 1.0f, 1.0f, 1.0f };
		guint         c;

		if (l->field_size > 0.0f)
		{
			gfloat  uv[2], kind, tone;
			guint32 key;

			land_to_field (m, x, z, uv);
			key = lrg_hash_2d (m->seed + 51U, (gint64) floorf (uv[0] / s), (gint64) floorf (uv[1] / (1.3f * s)));
			kind = groom_rnd (key, 1);
			tone = groom_rnd2 (key, 2);
			/* nothing is ploughed or cut around the origin */
			if (fabsf (floorf (uv[0] / s) - floorf (m->home[0] / s)) <= 1.0f &&
			    fabsf (floorf (uv[1] / (1.3f * s)) - floorf (m->home[1] / (1.3f * s))) <= 1.0f)
				kind *= 0.66f;
			if (kind > 0.90f)
				earth = 0.9f, tall = 0.0f;
			else if (kind > 0.68f)
				hay = 0.95f, tall = 0.22f;
			else if (kind > 0.45f)
				hay = 0.35f + 0.3f * patch, tall = 1.0f;
			tint[0] *= 1.0f + 0.16f * tone + 0.07f * groom_rnd2 (key, 3);
			tint[1] *= 1.0f + 0.11f * tone;
			tint[2] *= 1.0f + 0.08f * tone - 0.10f * groom_rnd2 (key, 3);
		}
		/* drier on top, greener in the hollows */
		tint[0] *= 1.0f + 0.16f * broad + 0.10f * patch;
		tint[1] *= 1.0f + 0.05f * broad + 0.08f * patch;
		tint[2] *= 1.0f - 0.10f * broad + 0.05f * patch;
		tall *= 0.75f + 0.8f * patch + 0.3f * broad;
		/* the floor of a wood is brown and dark */
		earth += (0.8f - earth) * wood;
		hay *= 1.0f - wood;
		tall *= 1.0f - 0.8f * wood;
		for (c = 0; c < 3; c++)
			tint[c] *= 1.0f - 0.45f * wood;
		rock = groom_smooth (0.80f, 0.66f, normal.y + 0.04f * patch);
		/* wet and lush by the water */
		if (fabsf (g->stream[at]) < 9.0f)
		{
			const gfloat wet = groom_smooth (9.0f, 2.0f, fabsf (g->stream[at]));

			hay *= 1.0f - wet;
			tall += (1.15f - tall) * wet * 0.8f;
			tint[0] *= 1.0f - 0.18f * wet;
		}
		gravel = groom_smooth (0.9f, -0.5f, g->yard[at] + 0.6f * patch);
		tall *= groom_smooth (0.0f, 1.0f, g->yard[at]);
		if (gravel > 0.0f)
			hay *= 1.0f - gravel, earth *= 1.0f - gravel, rock *= 1.0f - gravel;
		c = 0;
		land->splat[at * 4 + c++] = byte_of (CLAMP (hay, 0.0f, 1.0f) * (1.0f - rock) * (1.0f - earth));
		land->splat[at * 4 + c++] = byte_of (earth * (1.0f - rock));
		land->splat[at * 4 + c++] = byte_of (gravel);
		land->splat[at * 4 + c++] = byte_of (rock);
		for (c = 0; c < 3; c++)
			land->tint[at * 4 + c] = byte_of (0.5f * tint[c]);
		land->tint[at * 4 + 3] = byte_of (0.5f + 0.5f * g->path[at] / LAND_LINE_REACH);
		land->map[at * 4] = byte_of (normal.x * 0.5f + 0.5f);
		land->map[at * 4 + 1] = byte_of (normal.z * 0.5f + 0.5f);
		land->map[at * 4 + 2] = byte_of (0.5f + 0.5f * g->stream[at] / LAND_LINE_REACH);
		land->map[at * 4 + 3] = byte_of (0.7f * tall);
	}
}

/* ==========================================================================
 * What stands on it
 * ========================================================================== */

/* Distance from the edge of the nearest line. */
static gfloat
clear_at (const Making *m,
          gfloat        x,
          gfloat        z)
{
	const Grid *g = &m->grid;

	return grid_height (g->near, g->n, (x - g->start) / g->cell, (z - g->start) / g->cell);
}

static void
put_plant (const Making *m,
           GArray      **piles,
           guint         plant,
           gfloat        x,
           gfloat        z,
           gfloat        heading,
           guint32       key)
{
	const LrgLandscapePlant *p = (const LrgLandscapePlant *) g_ptr_array_index (m->plants, plant);
	LandInstance             one;

	if (!_lrg_land_height (m->land, x, z, &one.y) || MAX (fabsf (x), fabsf (z)) > m->land->half - 2.0f * m->land->cell)
		return;
	one.x = x;
	one.z = z;
	one.scale = p->scale_min + (MAX (p->scale_max, p->scale_min) - p->scale_min) * groom_rnd (key, 71);
	one.turn[0] = cosf (heading);
	one.turn[1] = sinf (heading);
	one.fade = 1.0f;
	/* the variant is taken modulo their number when the tree is known */
	one.code = (gfloat) (lrg_hash_mix (key ^ 0x7a7U) % 12U) + 0.99f * groom_rnd (key, 72);
	if (p->follow_slope)
	{
		/* a piece as long as the way to the next one, on the lower end */
		const gfloat r = 0.45f * p->spacing;
		gfloat       a = one.y, b = one.y;

		_lrg_land_height (m->land, x + r * one.turn[0], z - r * one.turn[1], &a);
		_lrg_land_height (m->land, x - r * one.turn[0], z + r * one.turn[1], &b);
		one.y = MIN (one.y, 0.5f * (one.y + MIN (a, b)));
	}
	else
		one.y -= 0.03f;
	g_array_append_val (piles[plant], one);
}

/* A plant of @place by its share, or -1. */
static gint
choose (const Making *m,
        gint          place,
        gfloat        chance)
{
	gfloat total = 0.0f;
	gint   last = -1;
	guint  i;

	for (i = 0; i < m->plants->len; i++)
		if (((const LrgLandscapePlant *) g_ptr_array_index (m->plants, i))->place == place)
			total += ((const LrgLandscapePlant *) g_ptr_array_index (m->plants, i))->share;
	chance *= total;
	for (i = 0; i < m->plants->len; i++)
	{
		const LrgLandscapePlant *p = (const LrgLandscapePlant *) g_ptr_array_index (m->plants, i);

		if (p->place != place || p->share <= 0.0f)
			continue;
		last = (gint) i;
		chance -= p->share;
		if (chance < 0.0f)
			break;
	}
	return last;
}

static gfloat
least_spacing (const Making *m,
               gint          place)
{
	gfloat least = 0.0f;
	guint  i;

	for (i = 0; i < m->plants->len; i++)
	{
		const LrgLandscapePlant *p = (const LrgLandscapePlant *) g_ptr_array_index (m->plants, i);

		if (p->place == place && p->share > 0.0f)
			least = least > 0.0f ? MIN (least, p->spacing) : p->spacing;
	}
	return least;
}

/* Plants over the whole land on a shaken grid: in woods, or in the open. */
static void
scatter (Making  *m,
         GArray **piles,
         gint     place)
{
	const gfloat half = m->land->half;
	/* a grid of 2048 by 2048 places at most */
	const gfloat spacing = MAX (least_spacing (m, place), MAX (1.5f, half / 1024.0f));
	gint         n = (gint) (2.0f * half / spacing);
	gint         ix, iz;

	if (least_spacing (m, place) <= 0.0f)
		return;
	for (iz = 0; iz < n; iz++)
		for (ix = 0; ix < n; ix++)
		{
			const guint32 key = lrg_hash_2d (m->seed + 61U + (guint32) place, ix, iz);
			const gfloat  x = ((gfloat) ix + 0.5f + 0.42f * groom_rnd2 (key, 1)) * spacing - half;
			const gfloat  z = ((gfloat) iz + 0.5f + 0.42f * groom_rnd2 (key, 2)) * spacing - half;
			const gfloat  wood = wood_at (m, x, z);
			gint          plant;

			(void) may_try (m);
			if (hypotf (x, z) < m->self->clearing || clear_at (m, x, z) < 2.5f)
				continue;
			if (place == LRG_LANDSCAPE_PLACE_WOODS ? wood < 0.35f + 0.3f * groom_rnd (key, 3) : wood > 0.3f)
				continue;
			plant = choose (m, place, groom_rnd (key, 4));
			if (plant < 0)
				continue;
			/* rarer ones leave more places empty */
			{
				const LrgLandscapePlant *p = (const LrgLandscapePlant *) g_ptr_array_index (m->plants, (guint) plant);
				const gfloat             keep = spacing / p->spacing;

				if (groom_rnd (key, 5) > keep * keep)
					continue;
			}
			put_plant (m, piles, (guint) plant, x, z, groom_rnd (key, 6) * 2.0f * PI_F, key);
		}
}

/* One side of a field: a hedge, a wall or nothing, with trees in it. */
static void
plant_side (Making   *m,
            GArray  **piles,
            gfloat    u0,
            gfloat    v0,
            gfloat    u1,
            gfloat    v1,
            guint32   key)
{
	const gint   kind = groom_rnd (key, 1) < 0.8f ? choose (m, LRG_LANDSCAPE_PLACE_BOUNDARY, groom_rnd (key, 2)) : -1;
	const gfloat length = hypotf (u1 - u0, v1 - v0);
	const gfloat step = kind >= 0 ? ((const LrgLandscapePlant *) g_ptr_array_index (m->plants, (guint) kind))->spacing : 4.0f;
	const guint  n = (guint) (length / step);
	gfloat       next = 25.0f * groom_rnd (key, 3);
	gfloat       at[2];
	guint        i;

	/* all of it is outside */
	field_to_land (m, 0.5f * (u0 + u1), 0.5f * (v0 + v1), at);
	if (MAX (fabsf (at[0]), fabsf (at[1])) > m->land->half + 1.5f * length)
		return;
	for (i = 0; i < n && may_try (m); i++)
	{
		const guint32 one = lrg_hash_mix (key ^ (i * 0x9e3779b9U + 7U));
		const gfloat  t = ((gfloat) i + 0.5f) / (gfloat) n;
		gfloat        a[2], b[2], x, z, heading;

		field_to_land (m, u0 + (u1 - u0) * (t - 0.5f / (gfloat) n), v0 + (v1 - v0) * (t - 0.5f / (gfloat) n), a);
		field_to_land (m, u0 + (u1 - u0) * (t + 0.5f / (gfloat) n), v0 + (v1 - v0) * (t + 0.5f / (gfloat) n), b);
		x = 0.5f * (a[0] + b[0]);
		z = 0.5f * (a[1] + b[1]);
		heading = atan2f (-(b[1] - a[1]), b[0] - a[0]);
		if (hypotf (x, z) < m->self->clearing || clear_at (m, x, z) < 1.4f || wood_at (m, x, z) > 0.6f)
			continue;
		/* a gate in the middle */
		if (kind >= 0 && fabsf (t - 0.5f) * length > 2.6f)
			put_plant (m, piles, (guint) kind, x, z, heading + (groom_rnd (one, 1) < 0.5f ? PI_F : 0.0f), one);
		if (t * length > next)
		{
			const gint tree = choose (m, LRG_LANDSCAPE_PLACE_HEDGEROW, groom_rnd (one, 2));

			if (tree < 0)
				continue;
			next += ((const LrgLandscapePlant *) g_ptr_array_index (m->plants, (guint) tree))->spacing * (0.4f + 1.4f * groom_rnd (one, 3));
			if (clear_at (m, x, z) > 5.0f)
				put_plant (m, piles, (guint) tree, x + 0.8f * groom_rnd2 (one, 4), z + 0.8f * groom_rnd2 (one, 5),
				           groom_rnd (one, 6) * 2.0f * PI_F, one);
		}
	}
}

static void
plant_boundaries (Making  *m,
                  GArray **piles)
{
	const gfloat s = m->self->field_size, t = 1.3f * s;
	const gint   n = (gint) ceilf (1.5f * m->land->half / MAX (s, 1.0f));
	gint         i, k;

	if (s <= 0.0f)
		return;
	for (k = -n; k <= n; k++)
		for (i = -n; i <= n; i++)
		{
			plant_side (m, piles, (gfloat) i * s, (gfloat) k * t, (gfloat) (i + 1) * s, (gfloat) k * t,
			            lrg_hash_2d (m->seed + 81U, i, k));
			plant_side (m, piles, (gfloat) i * s, (gfloat) k * t, (gfloat) i * s, (gfloat) (k + 1) * t,
			            lrg_hash_2d (m->seed + 82U, i, k));
		}
}

/* Rows along lines, and single ones. */
static void
plant_named (Making  *m,
             GArray **piles)
{
	guint i, k, j;

	for (i = 0; i < m->lines->len; i++)
	{
		const LrgLandscapeLine *line = (const LrgLandscapeLine *) g_ptr_array_index (m->lines, i);
		const Chain            *c = &g_array_index (m->chains, Chain, i);
		gfloat                  next = 0.5f * line->spacing;

		if (line->kind != LRG_LANDSCAPE_LINE_ROW)
			continue;
		for (k = 0; k < m->plants->len; k++)
			if (g_strcmp0 (((const LrgLandscapePlant *) g_ptr_array_index (m->plants, k))->name, line->plant) == 0)
				break;
		if (k == m->plants->len)
			continue;
		for (j = 0; j + 1 < c->n; j++)
			for (; next < c->way[j + 1] && may_try (m); next += line->spacing)
			{
				const gfloat  t = (next - c->way[j]) / MAX (c->way[j + 1] - c->way[j], 1e-6f);
				const gfloat  dx = c->x[j + 1] - c->x[j], dz = c->z[j + 1] - c->z[j];
				const guint32 key = lrg_hash_mix (m->seed ^ (i * 0x9e3779b9U + (guint32) (next / line->spacing) * 0x85ebca6bU));

				put_plant (m, piles, k, c->x[j] + t * dx, c->z[j] + t * dz,
				           atan2f (-dz, dx) + (groom_rnd (key, 9) < 0.5f ? PI_F : 0.0f), key);
			}
	}
	for (k = 0; k < m->plants->len; k++)
	{
		const LrgLandscapePlant *p = (const LrgLandscapePlant *) g_ptr_array_index (m->plants, k);
		const gchar             *problem = NULL;
		g_autoptr(GArray)        points = read_points (p->points, &problem);

		for (j = 0; points != NULL && j < points->len; j++)
		{
			const gfloat *at = (const gfloat *) (gconstpointer) points->data + (gsize) j * 2;
			const guint32 key = lrg_hash_mix (m->seed ^ (k * 0x9e3779b9U + j * 0x85ebca6bU + 99U));

			put_plant (m, piles, k, at[0], at[1], groom_rnd (key, 8) * 2.0f * PI_F, key);
		}
	}
}

static guint
square_of (const LandData *land,
           gfloat          x,
           gfloat          z)
{
	const guint ix = (guint) CLAMP ((x + land->half) / LAND_SQUARE, 0.0f, (gfloat) (land->squares - 1));
	const guint iz = (guint) CLAMP ((z + land->half) / LAND_SQUARE, 0.0f, (gfloat) (land->squares - 1));

	return iz * land->squares + ix;
}

/* Sorts a pile into the squares of the land. */
static void
sort_pile (LandData  *land,
           LandPlant *plant,
           GArray    *pile)
{
	const guint         n_squares = land->squares * land->squares;
	const LandInstance *from = (const LandInstance *) (gconstpointer) pile->data;
	g_autofree guint32 *next = NULL;
	guint               i;

	plant->n = pile->len;
	plant->instances = g_new (LandInstance, MAX (pile->len, 1));
	plant->first = g_new0 (guint32, n_squares + 1);
	plant->low = plant->high = pile->len > 0 ? from[0].y : 0.0f;
	for (i = 0; i < pile->len; i++)
	{
		plant->first[square_of (land, from[i].x, from[i].z) + 1]++;
		plant->low = MIN (plant->low, from[i].y);
		plant->high = MAX (plant->high, from[i].y);
	}
	for (i = 0; i < n_squares; i++)
		plant->first[i + 1] += plant->first[i];
	next = g_memdup2 (plant->first, n_squares * sizeof (guint32));
	for (i = 0; i < pile->len; i++)
		plant->instances[next[square_of (land, from[i].x, from[i].z)]++] = from[i];
}

/* No other land of the process has it. */
static guint
next_serial (void)
{
	static gint last = 0;   /* atomic */

	return (guint) g_atomic_int_add (&last, 1) + 1u;
}

LandData *
_lrg_land_data_ref (LandData *land)
{
	g_atomic_int_inc (&land->ref_count);
	return land;
}

void
_lrg_land_data_unref (LandData *land)
{
	guint i;

	if (land == NULL || !g_atomic_int_dec_and_test (&land->ref_count))
		return;
	for (i = 0; i < land->n_plants; i++)
	{
		g_free (land->plants[i].instances);
		g_free (land->plants[i].first);
	}
	g_free (land->plants);
	g_free (land->heights);
	g_free (land->fine);
	g_free (land->map);
	g_free (land->splat);
	g_free (land->tint);
	g_free (land->road);
	g_free (land);
}

static void
making_init (Making       *m,
             LrgLandscape *self)
{
	LandData *land = g_new0 (LandData, 1);
	guint     i;

	memset (m, 0, sizeof *m);
	m->self = self;
	m->land = land;
	m->seed = lrg_hash_mix (self->seed * 0x9e3779b9U + 17U);
	m->turn[0] = cosf (0.3f + 0.9f * groom_rnd (m->seed, 1));
	m->turn[1] = sinf (0.3f + 0.9f * groom_rnd (m->seed, 1));
	land->ref_count = 1;
	land->serial = next_serial ();
	land->n = self->cells / 64u * 64u;
	land->cell = self->cell_size;
	land->half = 0.5f * land->cell * (gfloat) (land->n - 1);
	land->squares = MAX ((guint) ceilf (2.0f * land->half / LAND_SQUARE), 1);
	m->lines = _lrg_groom_snapshot (self->lines);
	m->plants = _lrg_groom_snapshot (self->plants);
	m->points = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	m->chains = g_array_new (FALSE, TRUE, sizeof (Chain));
	for (i = 0; i < m->lines->len; i++)
	{
		const LrgLandscapeLine *line = (const LrgLandscapeLine *) g_ptr_array_index (m->lines, i);
		const gchar            *problem = NULL;
		GArray                 *points = read_points (line->points, &problem);
		Chain                   chain;

		memset (&chain, 0, sizeof chain);
		if (points == NULL)
			points = g_array_new (FALSE, TRUE, 2 * sizeof (gfloat));
		if (points->len < 2)
			g_array_set_size (points, 2);
		if (line->kind != LRG_LANDSCAPE_LINE_YARD)
			chain = chain_new (points, line->kind == LRG_LANDSCAPE_LINE_ROW ? 1.0f : line->kind == LRG_LANDSCAPE_LINE_ROAD ? 2.0f : 4.0f);
		g_ptr_array_add (m->points, points);
		g_array_append_val (m->chains, chain);
		if (line->kind == LRG_LANDSCAPE_LINE_ROAD)
		{
			land->road_width = MAX (land->road_width, line->width);
			land->shoulder = MAX (land->shoulder, line->shoulder);
		}
		else if (line->kind == LRG_LANDSCAPE_LINE_STREAM)
			land->stream_width = MAX (land->stream_width, line->width);
		else if (line->kind == LRG_LANDSCAPE_LINE_PATH)
			land->path_width = MAX (land->path_width, line->width);
	}
	level_chains (m);
	if (self->field_size > 0.0f)
		land_to_field (m, 0.0f, 0.0f, m->home);
}

static void
making_clear (Making *m)
{
	guint i;

	for (i = 0; i < m->chains->len; i++)
		chain_clear (&g_array_index (m->chains, Chain, i));
	g_array_unref (m->chains);
	g_ptr_array_unref (m->points);
	g_ptr_array_unref (m->lines);
	g_ptr_array_unref (m->plants);
}

LandData *
_lrg_landscape_make (LrgLandscape *self)
{
	Making    m;
	LandData *land;
	GArray  **piles;
	gsize     count, i;
	guint     k;

	making_init (&m, self);
	land = m.land;
	/* the finer middle first, on its own */
	fill_grid (&m, LAND_NEAR_N, LAND_NEAR_CELL);
	land->fine = g_steal_pointer (&m.grid.h);
	grid_clear (&m.grid);

	fill_grid (&m, land->n, land->cell);
	count = (gsize) land->n * land->n;
	land->heights = g_memdup2 (m.grid.h, count * sizeof (gfloat));
	land->map = g_new (guint8, count * 4);
	land->splat = g_new (guint8, count * 4);
	land->tint = g_new (guint8, count * 4);
	lrg_parallel_rows (land->n, paint_row, &m);
	land->road = g_steal_pointer (&m.grid.road);
	land->low = G_MAXFLOAT;
	land->high = -G_MAXFLOAT;
	for (i = 0; i < count; i++)
	{
		land->low = MIN (land->low, land->heights[i]);
		land->high = MAX (land->high, land->heights[i]);
	}
	/* a sharp hill or a ditch is only in the finer middle */
	for (i = 0; i < (gsize) LAND_NEAR_N * LAND_NEAR_N; i++)
	{
		land->low = MIN (land->low, land->fine[i]);
		land->high = MAX (land->high, land->fine[i]);
	}

	land->n_plants = m.plants->len;
	land->plants = g_new0 (LandPlant, MAX (land->n_plants, 1));
	piles = g_new0 (GArray *, land->n_plants + 1);
	for (k = 0; k < land->n_plants; k++)
		piles[k] = g_array_new (FALSE, FALSE, sizeof (LandInstance));
	scatter (&m, piles, LRG_LANDSCAPE_PLACE_WOODS);
	scatter (&m, piles, LRG_LANDSCAPE_PLACE_FIELDS);
	plant_boundaries (&m, piles);
	plant_named (&m, piles);
	for (k = 0; k < land->n_plants; k++)
	{
		sort_pile (land, &land->plants[k], piles[k]);
		g_array_unref (piles[k]);
	}
	g_free (piles);
	grid_clear (&m.grid);
	making_clear (&m);
	return land;
}

/* One of the two grids of heights, on its own. */
static gfloat *
make_grid (LrgLandscape *self,
           gboolean      middle,
           guint        *out_samples,
           gfloat       *out_spacing)
{
	Making  m;
	gfloat *heights;

	making_init (&m, self);
	*out_samples = middle ? LAND_NEAR_N : m.land->n;
	*out_spacing = middle ? LAND_NEAR_CELL : m.land->cell;
	fill_grid (&m, *out_samples, *out_spacing);
	heights = g_steal_pointer (&m.grid.h);
	grid_clear (&m.grid);
	_lrg_land_data_unref (m.land);
	making_clear (&m);
	return heights;
}

gfloat *
lrg_landscape_make_heights (LrgLandscape *self,
                            guint        *out_samples,
                            gfloat       *out_spacing)
{
	g_return_val_if_fail (LRG_IS_LANDSCAPE (self), NULL);
	g_return_val_if_fail (out_samples != NULL && out_spacing != NULL, NULL);

	return make_grid (self, FALSE, out_samples, out_spacing);
}

gfloat *
lrg_landscape_make_middle_heights (LrgLandscape *self,
                                   guint        *out_samples,
                                   gfloat       *out_spacing)
{
	g_return_val_if_fail (LRG_IS_LANDSCAPE (self), NULL);
	g_return_val_if_fail (out_samples != NULL && out_spacing != NULL, NULL);

	return make_grid (self, TRUE, out_samples, out_spacing);
}

/* ==========================================================================
 * The asset cache
 * ========================================================================== */

static GBytes *
land_to_bytes (const LandData *land)
{
	g_autoptr(LrgMeshData) empty = lrg_mesh_data_new ();
	g_autoptr(GPtrArray)   names = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GArray)      lists = g_array_new (FALSE, FALSE, sizeof (LrgMeshNumbers));
	const gsize            count = (gsize) land->n * land->n;
	const gfloat           numbers[9] = { (gfloat) land->n, land->cell, land->low, land->high, land->road_width, land->shoulder,
	                                      land->stream_width, land->path_width, (gfloat) land->n_plants };
	LrgMeshNumbers         fixed[7] = {
		{ "numbers", (const guint32 *) (gconstpointer) numbers, G_N_ELEMENTS (numbers) },
		{ "heights", (const guint32 *) (gconstpointer) land->heights, count },
		{ "fine", (const guint32 *) (gconstpointer) land->fine, (gsize) LAND_NEAR_N * LAND_NEAR_N },
		{ "map", (const guint32 *) (gconstpointer) land->map, count },
		{ "splat", (const guint32 *) (gconstpointer) land->splat, count },
		{ "tint", (const guint32 *) (gconstpointer) land->tint, count },
		{ "road", (const guint32 *) (gconstpointer) land->road, count * 2 }
	};
	guint                  i;

	g_array_append_vals (lists, fixed, G_N_ELEMENTS (fixed));
	for (i = 0; i < land->n_plants; i++)
	{
		LrgMeshNumbers list;

		list.name = g_strdup_printf ("plants.%u", i);
		list.numbers = (const guint32 *) (gconstpointer) land->plants[i].instances;
		list.n = (gsize) land->plants[i].n * (sizeof (LandInstance) / 4);
		g_ptr_array_add (names, (gpointer) list.name);
		g_array_append_val (lists, list);
	}
	return _lrg_mesh_data_encode_plain (empty, (const LrgMeshNumbers *) (gconstpointer) lists->data, lists->len);
}

static gpointer
take_list (GHashTable  *lists,
           const gchar *name,
           gsize        n,
           gboolean     floats)
{
	const GArray *list = (const GArray *) g_hash_table_lookup (lists, name);
	gsize         i;

	if (list == NULL || list->len != n)
		return NULL;
	for (i = 0; floats && i < n; i++)
		if (!isfinite (g_array_index (list, gfloat, i)))
			return NULL;
	/* an empty list is one too: a plant that grows nowhere */
	return n > 0 ? g_memdup2 (list->data, n * 4) : g_malloc0 (4);
}

/* NULL for bytes that are not the land of @self. */
static LandData *
land_from_bytes (LrgLandscape *self,
                 GBytes       *bytes)
{
	g_autoptr(GHashTable)  lists = NULL;
	g_autoptr(LrgMeshData) empty = _lrg_mesh_data_decode (bytes, NULL, &lists, NULL);
	g_autoptr(LandData)    land = NULL;
	g_autofree gfloat     *numbers = empty != NULL ? (gfloat *) take_list (lists, "numbers", 9, TRUE) : NULL;
	const guint            n_plants = g_list_model_get_n_items (G_LIST_MODEL (self->plants));
	gsize                  count;
	guint                  i;

	if (numbers == NULL || numbers[0] != (gfloat) (self->cells / 64u * 64u) || numbers[1] != self->cell_size ||
	    numbers[8] != (gfloat) n_plants)
		return NULL;
	land = g_new0 (LandData, 1);
	land->ref_count = 1;
	land->serial = next_serial ();
	land->n = self->cells / 64u * 64u;
	land->cell = self->cell_size;
	land->half = 0.5f * land->cell * (gfloat) (land->n - 1);
	land->squares = MAX ((guint) ceilf (2.0f * land->half / LAND_SQUARE), 1);
	land->low = numbers[2];
	land->high = numbers[3];
	land->road_width = numbers[4];
	land->shoulder = numbers[5];
	land->stream_width = numbers[6];
	land->path_width = numbers[7];
	count = (gsize) land->n * land->n;
	land->heights = (gfloat *) take_list (lists, "heights", count, TRUE);
	land->fine = (gfloat *) take_list (lists, "fine", (gsize) LAND_NEAR_N * LAND_NEAR_N, TRUE);
	land->map = (guint8 *) take_list (lists, "map", count, FALSE);
	land->splat = (guint8 *) take_list (lists, "splat", count, FALSE);
	land->tint = (guint8 *) take_list (lists, "tint", count, FALSE);
	land->road = (gfloat *) take_list (lists, "road", count * 2, TRUE);
	if (land->heights == NULL || land->fine == NULL || land->map == NULL || land->splat == NULL || land->tint == NULL ||
	    land->road == NULL)
		return NULL;
	land->plants = g_new0 (LandPlant, MAX (n_plants, 1));
	land->n_plants = n_plants;
	for (i = 0; i < n_plants; i++)
	{
		g_autofree gchar  *name = g_strdup_printf ("plants.%u", i);
		const GArray      *list = (const GArray *) g_hash_table_lookup (lists, name);
		g_autofree gfloat *values = list != NULL && list->len % (sizeof (LandInstance) / 4) == 0
			? (gfloat *) take_list (lists, name, list->len, TRUE) : NULL;
		g_autoptr(GArray)  pile = NULL;
		guint              k;

		if (values == NULL)
			return NULL;
		/* the scale and the number of an individual index and divide */
		for (k = 0; k < list->len; k += sizeof (LandInstance) / 4)
		{
			const LandInstance *one = (const LandInstance *) (gconstpointer) (values + k);

			if (one->scale <= 0.0f || one->scale > 1000.0f || one->code < 0.0f || one->code >= 1000.0f)
				return NULL;
		}
		pile = g_array_new (FALSE, FALSE, sizeof (LandInstance));
		g_array_append_vals (pile, values, list->len / (guint) (sizeof (LandInstance) / 4));
		sort_pile (land, &land->plants[i], pile);
	}
	return (LandData *) g_steal_pointer (&land);
}

LandData *
_lrg_landscape_load (const gchar   *path,
                     LrgLandscape **out_document,
                     GError       **error)
{
	LrgAssetCache            *cache = lrg_asset_cache_get_default ();
	g_autoptr(GBytes)         text = NULL;
	g_autoptr(LrgLandscape)   self = load_file (path, &text, error);
	g_autoptr(LrgAssetKey)    key = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	LandData                 *land = NULL;
	gconstpointer             contents;
	gsize                     length = 0;

	if (self == NULL)
		return NULL;
	/* what the plants look like does not matter here, so only the document
	 * itself counts */
	key = lrg_asset_key_new ("landscape", LAND_VERSION);
	contents = g_bytes_get_data (text, &length);
	lrg_asset_key_add_data (key, contents, length);
	bytes = lrg_asset_cache_load (cache, key);
	if (bytes != NULL)
		land = land_from_bytes (self, bytes);
	if (land == NULL)
	{
		g_autoptr(GBytes) made = NULL;

		land = _lrg_landscape_make (self);
		made = land_to_bytes (land);
		(void) lrg_asset_cache_store (cache, key, made);
	}
	if (out_document != NULL)
		*out_document = (LrgLandscape *) g_steal_pointer (&self);
	return land;
}
