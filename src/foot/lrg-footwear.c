/* lrg-footwear.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A sole is a height map: an outline, an arch and what is cut into it.  How much of it lies
 * how high is counted once, in thin layers, when the shoe is made; what it sinks into and
 * what it holds with are sums over those layers.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-footwear-private.h"
#include "lrg-footwear.h"

#define GRID       (0.0013)         /* m between the places that are counted; no part of any usual pitch */
#define DEEPEST    (1.0)            /* m that anything sinks */
#define DRAINS     (0.8)            /* of the film goes when all of it fits in the grooves; a guess */
#define FILM       (0.2e-3)         /* m of water that wet a floor by half; a guess */
#define BITES      (0.7)            /* friction of points in ice; a guess */
#define BITES_FROM (0.003)          /* m of points that hold as well as longer ones; a guess */
#define SHALLOW   (0.0006)  /* m: teeth of that depth bite half as well as deep ones; a guess */
#define ON_SOIL    (2.0 / 3.0)      /* a smooth sole slides on soil by this part of its angle, as steel does */
#define LAYERS     (64u)

/* The sole without its tread: how much of it lies how high, by the arch. */
typedef struct
{
	gdouble area;       /* m2 */
	gdouble height;     /* m over the lowest */
} Layer;

struct _LrgFootwear
{
	GObject         parent_instance;
	gchar          *name;
	LrgFootwearSpec spec;
	Layer           layers[LAYERS];
	guint           n_layers;
	gdouble         area;       /* of the whole outline */
	gdouble         lugs;       /* the part of it that is not cut away, as it really is */
};

G_DEFINE_FINAL_TYPE (LrgFootwear, lrg_footwear, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-footwear-error-quark, lrg_footwear_error)

GType
lrg_footwear_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FOOTWEAR_KIND_BARE, "LRG_FOOTWEAR_KIND_BARE", "bare" },
			{ LRG_FOOTWEAR_KIND_TENNIS, "LRG_FOOTWEAR_KIND_TENNIS", "tennis" },
			{ LRG_FOOTWEAR_KIND_BOOT, "LRG_FOOTWEAR_KIND_BOOT", "boot" },
			{ LRG_FOOTWEAR_KIND_DRESS, "LRG_FOOTWEAR_KIND_DRESS", "dress" },
			{ LRG_FOOTWEAR_KIND_RUBBER, "LRG_FOOTWEAR_KIND_RUBBER", "rubber" },
			{ LRG_FOOTWEAR_KIND_SNOWSHOE, "LRG_FOOTWEAR_KIND_SNOWSHOE", "snowshoe" },
			{ LRG_FOOTWEAR_KIND_CRAMPON, "LRG_FOOTWEAR_KIND_CRAMPON", "crampon" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFootwearKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_footwear_tread_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FOOTWEAR_TREAD_SMOOTH, "LRG_FOOTWEAR_TREAD_SMOOTH", "smooth" },
			{ LRG_FOOTWEAR_TREAD_HERRINGBONE, "LRG_FOOTWEAR_TREAD_HERRINGBONE", "herringbone" },
			{ LRG_FOOTWEAR_TREAD_LUGS, "LRG_FOOTWEAR_TREAD_LUGS", "lugs" },
			{ LRG_FOOTWEAR_TREAD_BARS, "LRG_FOOTWEAR_TREAD_BARS", "bars" },
			{ LRG_FOOTWEAR_TREAD_TOES, "LRG_FOOTWEAR_TREAD_TOES", "toes" },
			{ LRG_FOOTWEAR_TREAD_FRAME, "LRG_FOOTWEAR_TREAD_FRAME", "frame" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFootwearTread", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

void
lrg_footwear_spec_init (LrgFootwearSpec *spec,
                        LrgFootwearKind  kind)
{
	/* Sizes and weights as such things are sold for a foot of 27 cm (EU 42 to 43); hardness
	 * of soles by what makers name, 50 to 70 Shore A; grip, stiffness: guesses. */
	static const LrgFootwearSpec known[] = {
		/* length width heel waist arch tread depth lugs pitch hardness grip spikes stiffness mass height proof */
		{ 0.27, 0.098, 0.062, 0.055, 0.008, LRG_FOOTWEAR_TREAD_TOES, 0.0, 1.0, 0.0, 20.0, 0.9, 0.0, 0.05, 0.0, 0.0, 0.0 },
		{ 0.295, 0.105, 0.078, 0.080, 0.0, LRG_FOOTWEAR_TREAD_HERRINGBONE, 0.0025, 0.65, 0.008, 55.0, 1.0, 0.0, 0.2, 0.35, 0.06, 0.1 },
		{ 0.31, 0.112, 0.085, 0.078, 0.008, LRG_FOOTWEAR_TREAD_LUGS, 0.006, 0.55, 0.022, 65.0, 0.95, 0.0, 0.6, 0.80, 0.16, 0.8 },
		{ 0.305, 0.100, 0.074, 0.062, 0.018, LRG_FOOTWEAR_TREAD_SMOOTH, 0.0, 1.0, 0.0, 90.0, 0.6, 0.0, 0.5, 0.50, 0.06, 0.2 },
		{ 0.305, 0.110, 0.084, 0.080, 0.006, LRG_FOOTWEAR_TREAD_BARS, 0.004, 0.50, 0.014, 60.0, 1.0, 0.0, 0.3, 1.00, 0.35, 1.0 },
		{ 0.64, 0.210, 0.080, 0.200, 0.0, LRG_FOOTWEAR_TREAD_FRAME, 0.010, 0.35, 0.120, 95.0, 0.5, 0.012, 0.95, 1.90, 0.16, 0.8 },
		{ 0.31, 0.112, 0.085, 0.078, 0.008, LRG_FOOTWEAR_TREAD_LUGS, 0.006, 0.55, 0.022, 65.0, 0.95, 0.030, 0.9, 1.30, 0.18, 0.9 },
	};

	g_return_if_fail (spec != NULL);
	*spec = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

/* The numbers of a spec by name, and between what they have to be. */
static const struct { const gchar *name; gsize offset; gdouble least; gdouble most; } numbers[] = {
	{ "length", G_STRUCT_OFFSET (LrgFootwearSpec, length), 0.05, 2.0 },
	{ "width", G_STRUCT_OFFSET (LrgFootwearSpec, width), 0.02, 1.0 },
	{ "heel-width", G_STRUCT_OFFSET (LrgFootwearSpec, heel_width), 0.02, 1.0 },
	{ "waist", G_STRUCT_OFFSET (LrgFootwearSpec, waist), 0.01, 1.0 },
	{ "arch", G_STRUCT_OFFSET (LrgFootwearSpec, arch), 0.0, 0.1 },
	{ "depth", G_STRUCT_OFFSET (LrgFootwearSpec, depth), 0.0, 0.05 },
	{ "lugs", G_STRUCT_OFFSET (LrgFootwearSpec, lugs), 0.05, 1.0 },
	{ "pitch", G_STRUCT_OFFSET (LrgFootwearSpec, pitch), 0.0, 0.2 },
	{ "hardness", G_STRUCT_OFFSET (LrgFootwearSpec, hardness), 1.0, 100.0 },
	{ "grip", G_STRUCT_OFFSET (LrgFootwearSpec, grip), 0.0, 5.0 },
	{ "spikes", G_STRUCT_OFFSET (LrgFootwearSpec, spikes), 0.0, 0.1 },
	{ "stiffness", G_STRUCT_OFFSET (LrgFootwearSpec, stiffness), 0.0, 1.0 },
	{ "mass", G_STRUCT_OFFSET (LrgFootwearSpec, mass), 0.0, 20.0 },
	{ "height", G_STRUCT_OFFSET (LrgFootwearSpec, height), 0.0, 1.0 },
	{ "proof", G_STRUCT_OFFSET (LrgFootwearSpec, proof), 0.0, 1.0 }
};

/* whether anything is cut into it */
static gboolean
is_cut (const LrgFootwearSpec *spec)
{
	return spec->tread != LRG_FOOTWEAR_TREAD_SMOOTH && spec->tread != LRG_FOOTWEAR_TREAD_TOES;
}

gboolean
lrg_footwear_spec_check (const LrgFootwearSpec  *spec,
                         GError                **error)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, numbers[i].offset);

		if (value >= numbers[i].least && value <= numbers[i].most)
			continue;
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_SPEC, "%s of a shoe is %g, not within %g and %g", numbers[i].name, value, numbers[i].least,
		             numbers[i].most);
		return FALSE;
	}
	if ((gint) spec->tread < LRG_FOOTWEAR_TREAD_SMOOTH || (gint) spec->tread > LRG_FOOTWEAR_TREAD_FRAME)
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_SPEC, "there is no tread %d", (gint) spec->tread);
		return FALSE;
	}
	if (spec->heel_width > spec->length || spec->width > spec->length)
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_SPEC, "a shoe of %g m cannot be %g m wide", spec->length, MAX (spec->heel_width, spec->width));
		return FALSE;
	}
	if (is_cut (spec) && !(spec->pitch >= 0.001))
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_SPEC, "a tread needs a pitch of 1 mm at least, not %g m", spec->pitch);
		return FALSE;
	}
	return TRUE;
}

/* from 0 to 1 without a corner */
static gdouble
ease (gdouble x)
{
	x = CLAMP (x, 0.0, 1.0);
	return x * x * (3.0 - 2.0 * x);
}

/* The outline at @u, 0 at the back of the heel and 1 at the toe: how wide it is, and how far
 * its middle lies from the middle line.  Heel and toe are round. */
static gdouble
find_width (const LrgFootwearSpec *spec,
            gdouble                u,
            gdouble               *out_middle)
{
	const gdouble heel = 0.5 * spec->heel_width / spec->length;
	const gdouble toe = 0.45 * spec->width / spec->length;
	gdouble       wide;

	*out_middle = 0.0;
	if (u <= 0.0 || u >= 1.0)
		return 0.0;
	/* a snowshoe is the same left and right: a tail, straight sides and a round nose */
	if (spec->tread == LRG_FOOTWEAR_TREAD_FRAME)
	{
		wide = spec->heel_width + (spec->width - spec->heel_width) * ease (u / 0.45);
		return wide * sqrt (MAX (1.0 - lrg_det_square (MAX (u - 0.75, 0.0) / 0.25), 0.0)) * sqrt (MIN (u / 0.03, 1.0));
	}
	if (u < 0.42)
		wide = spec->heel_width + (spec->waist - spec->heel_width) * ease ((u - 0.15) / 0.27);
	else
		wide = spec->waist + (spec->width - spec->waist) * ease ((u - 0.42) / 0.28);
	if (u < heel)
		wide *= sqrt (MAX (1.0 - lrg_det_square (1.0 - u / heel), 0.0));
	else if (u > 1.0 - 1.6 * toe)
		wide *= sqrt (MAX (1.0 - lrg_det_square ((u - 1.0 + 1.6 * toe) / (1.6 * toe)), 0.0));
	/* feet are bent inwards */
	*out_middle = 0.2 * spec->width * u * (1.0 - u) - 0.04 * spec->width * ease ((u - 0.7) / 0.3);
	return wide;
}

static gdouble
part_of (gdouble x)
{
	return x - floor (x);
}

/* whether there is a lug */
static gboolean
is_lug (const LrgFootwearSpec *spec,
        gdouble                along,
        gdouble                aside)
{
	switch (spec->tread)
	{
	case LRG_FOOTWEAR_TREAD_HERRINGBONE:
		/* to and fro over four pitches */
		return part_of ((along + fabs (part_of (aside / (4.0 * spec->pitch)) - 0.5) * 4.0 * spec->pitch) / spec->pitch) < spec->lugs;
	case LRG_FOOTWEAR_TREAD_LUGS:
	{
		const gdouble side = sqrt (spec->lugs);
		const gdouble row = floor (along / spec->pitch);

		return part_of (along / spec->pitch) < side && part_of (aside / spec->pitch + (part_of (0.5 * row) > 0.25 ? 0.5 : 0.0)) < side;
	}
	case LRG_FOOTWEAR_TREAD_BARS:
		return part_of (along / spec->pitch) < spec->lugs;
	case LRG_FOOTWEAR_TREAD_FRAME:
	{
		/* the tube round it, and bars across: a fifth of the lugs are bars */
		const gdouble tube = 0.5 * spec->lugs * 0.62 * spec->width * spec->length / (spec->width + spec->length);
		const gdouble u = along / spec->length + 0.5;
		gdouble       middle;
		const gdouble half = 0.5 * find_width (spec, u, &middle);

		return fabs (aside) > half - tube || u < tube / spec->length || u > 1.0 - tube / spec->length || part_of (along / spec->pitch) < 0.25 * spec->lugs;
	}
	case LRG_FOOTWEAR_TREAD_SMOOTH:
	case LRG_FOOTWEAR_TREAD_TOES:
	default:
		return TRUE;
	}
}

/* Five toes before the ball: the middle of each and its half sizes, by the length and the
 * width of the foot.  The big one is inside. */
static gboolean
is_toe (const LrgFootwearSpec *spec,
        gdouble                u,
        gdouble                aside)
{
	static const gdouble toes[][4] = {
		{ 0.920, -0.325, 0.072, 0.145 }, { 0.945, -0.065, 0.050, 0.088 }, { 0.920, 0.110, 0.045, 0.078 }, { 0.885, 0.265, 0.042, 0.074 }, { 0.840, 0.400, 0.040, 0.075 }
	};
	const gdouble v = aside / spec->width;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (toes); i++)
		if (lrg_det_square ((u - toes[i][0]) / toes[i][2]) + lrg_det_square ((v - toes[i][1]) / toes[i][3]) < 1.0)
			return TRUE;
	return FALSE;
}

/* The sole without what is cut into it: whether there is any at @u and @aside, and how high
 * it is there. */
static gboolean
find_shape (const LrgFootwearSpec *spec,
            gdouble                u,
            gdouble                aside,
            gdouble               *out_height)
{
	gdouble       middle;
	const gdouble half = 0.5 * find_width (spec, u, &middle);
	gdouble       off = aside - middle;

	*out_height = 0.0;
	if (spec->tread == LRG_FOOTWEAR_TREAD_TOES)
	{
		/* the ball ends in a bow, further back on the outside */
		const gdouble front = 0.825 - 0.10 * aside / spec->width - 0.35 * lrg_det_square (aside / spec->width);

		if (is_toe (spec, u, aside))
			return TRUE;
		if (u > front || fabs (off) >= half * sqrt (1.0 - 0.75 * lrg_det_square (MAX (u - front + 0.12, 0.0) / 0.12)))
			return FALSE;
		/* the outer edge of the foot lies on the ground */
		*out_height = spec->arch * ease ((u - 0.27) / 0.10) * (1.0 - ease ((u - 0.52) / 0.12)) * ease ((0.25 * half - off) / (0.5 * half));
		return TRUE;
	}
	if (fabs (off) >= half)
		return FALSE;
	*out_height = spec->arch * ease ((u - 0.27) / 0.08) * (1.0 - ease ((u - 0.50) / 0.10));
	return TRUE;
}

/* what is left of the depth of the grooves */
static gdouble
find_depth (const LrgFootwearSpec *spec,
            const LrgSoleState    *state)
{
	gdouble depth = is_cut (spec) ? spec->depth : 0.0;

	if (state != NULL)
	{
		depth = MAX (depth - (state->worn > 0.0 ? state->worn : 0.0), 0.0);
		depth *= 1.0 - (state->packed > 0.0 ? MIN (state->packed, 1.0) : 0.0);
	}
	return depth;
}

/* ==========================================================================
 * Making one
 * ========================================================================== */

/* counts how much of the sole lies how high, and how much of it is lug */
static void
count_layers (LrgFootwear *self)
{
	const LrgFootwearSpec *spec = &self->spec;
	const gdouble          each = spec->arch / (LAYERS - 1u);
	const guint            n = (guint) MAX (ceil (spec->length / GRID), 1.0);
	const guint            m = (guint) MAX (ceil (1.2 * MAX (spec->width, spec->heel_width) / GRID), 1.0);
	const gdouble          place = spec->length / n * GRID;
	gdouble                lugs = 0.0;
	guint                  i, k;

	self->n_layers = spec->arch > 0.0 ? LAYERS : 1u;
	for (i = 0; i < self->n_layers; i++)
		self->layers[i].height = i * each;
	for (i = 0; i < n; i++)
		for (k = 0; k < m; k++)
		{
			const gdouble u = (i + 0.5) / n;
			const gdouble aside = (k + 0.5 - 0.5 * m) * GRID;
			gdouble       height;
			guint         layer;

			if (!find_shape (spec, u, aside, &height))
				continue;
			layer = spec->arch > 0.0 ? (guint) (height / each + 0.5) : 0u;
			self->layers[MIN (layer, LAYERS - 1u)].area += place;
			self->area += place;
			if (is_lug (spec, (u - 0.5) * spec->length, aside))
				lugs += place;
		}
	self->lugs = is_cut (spec) && self->area > 0.0 ? lugs / self->area : 1.0;
}

LrgFootwear *
lrg_footwear_new (const LrgFootwearSpec  *spec,
                  GError                **error)
{
	LrgFootwear *self;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_footwear_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_FOOTWEAR, NULL);
	self->spec = *spec;
	count_layers (self);
	return self;
}

/* one key of a file into @spec */
static gboolean
read_key (LrgFootwearSpec *spec,
          TerrainReader   *rd,
          const gchar     *key,
          const gchar     *path,
          YamlNode        *node)
{
	gfloat number;
	gint   value;
	guint  i;

	if (g_str_equal (key, "tread"))
	{
		if (!_lrg_terrain_rd_enum (rd, node, path, LRG_TYPE_FOOTWEAR_TREAD, &value))
			return FALSE;
		spec->tread = (LrgFootwearTread) value;
		return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		if (!g_str_equal (key, numbers[i].name))
			continue;
		if (!_lrg_terrain_rd_number (rd, node, path, numbers[i].least, numbers[i].most, &number))
			return FALSE;
		G_STRUCT_MEMBER (gdouble, spec, numbers[i].offset) = (gdouble) number;
		return TRUE;
	}
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

LrgFootwear *
lrg_footwear_new_from_data (const gchar  *data,
                            gssize        length,
                            const gchar  *source,
                            GError      **error)
{
	g_autoptr(YamlParser)  parser = yaml_parser_new ();
	g_autoptr(GError)      wrong = NULL;
	g_autoptr(LrgFootwear) self = NULL;
	const gchar           *name = NULL;
	LrgFootwearSpec        spec;
	TerrainReader          rd;
	YamlMapping           *map;
	gint                   kind = LRG_FOOTWEAR_KIND_TENNIS;
	guint                  i;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_FOOTWEAR_ERROR;
	rd.code = LRG_FOOTWEAR_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &wrong))
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE, "%s: %s", rd.source, wrong->message);
		return NULL;
	}
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "", &map))
		return NULL;
	/* what it is like comes first, wherever it stands */
	if (yaml_mapping_has_member (map, "like") &&
	    !_lrg_terrain_rd_enum (&rd, yaml_mapping_get_member (map, "like"), "/like", LRG_TYPE_FOOTWEAR_KIND, &kind))
		return NULL;
	lrg_footwear_spec_init (&spec, (LrgFootwearKind) kind);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *node = yaml_mapping_get_value (map, i);
		g_autofree gchar *path = g_strconcat ("/", key, NULL);

		if (g_str_equal (key, "like"))
			continue;
		if (g_str_equal (key, "name"))
		{
			if (!_lrg_terrain_rd_string (&rd, node, path, &name))
				return NULL;
		}
		else if (!read_key (&spec, &rd, key, path, node))
			return NULL;
	}
	self = lrg_footwear_new (&spec, &wrong);
	if (self == NULL)
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE, "%s: %s", rd.source, wrong->message);
		return NULL;
	}
	self->name = g_strdup (name);
	return g_steal_pointer (&self);
}

LrgFootwear *
lrg_footwear_new_from_file (const gchar  *path,
                            GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_footwear_new_from_data (data, (gssize) length, path, error);
}

/* ==========================================================================
 * What it does
 * ========================================================================== */

const gchar *
lrg_footwear_get_name (LrgFootwear *self)
{
	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), NULL);
	return self->name;
}

void
lrg_footwear_get_spec (LrgFootwear     *self,
                       LrgFootwearSpec *out)
{
	g_return_if_fail (LRG_IS_FOOTWEAR (self));
	g_return_if_fail (out != NULL);
	*out = self->spec;
}

gboolean
lrg_footwear_get_profile (LrgFootwear        *self,
                          const LrgSoleState *state,
                          gdouble             along,
                          gdouble             aside,
                          gdouble            *out_height)
{
	gdouble u;
	gdouble height;

	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), FALSE);
	g_return_val_if_fail (out_height != NULL, FALSE);

	*out_height = 0.0;
	u = along / self->spec.length + 0.5;
	if (!(u > 0.0 && u < 1.0) || !(fabs (aside) <= self->spec.length))
		return FALSE;
	if (!find_shape (&self->spec, u, aside, &height))
		return FALSE;
	*out_height = height + (is_lug (&self->spec, along, aside) ? 0.0 : find_depth (&self->spec, state));
	return TRUE;
}

/* how much of a sole is lug: all of it once the grooves are gone */
static gdouble
find_lugs (LrgFootwear *self,
           gdouble      depth)
{
	return depth > 1e-9 ? self->lugs : 1.0;
}

gdouble
lrg_footwear_get_area (LrgFootwear        *self,
                       const LrgSoleState *state,
                       gdouble             sunk)
{
	gdouble depth;
	gdouble lugs;
	gdouble area = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), 0.0);

	sunk = sunk > 0.0 ? sunk : 0.0;
	depth = find_depth (&self->spec, state);
	lugs = find_lugs (self, depth);
	for (i = 0; i < self->n_layers; i++)
		if (self->layers[i].height <= sunk + 1e-9)
			area += self->layers[i].area * (self->layers[i].height + depth <= sunk + 1e-9 ? 1.0 : lugs);
	return area;
}

gdouble
lrg_footwear_get_film (LrgFootwear        *self,
                       const LrgSoleState *state,
                       gdouble             water)
{
	gdouble depth;
	gdouble room;

	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), 0.0);

	if (!(water > 0.0))
		return 0.0;
	depth = find_depth (&self->spec, state);
	/* as deep as all grooves would be over the whole sole */
	room = depth * (1.0 - find_lugs (self, depth));
	return water / (water + FILM) * (1.0 - DRAINS * MIN (room / water, 1.0));
}

gdouble
lrg_footwear_get_friction (LrgFootwear *self,
                           gdouble      rubber,
                           gboolean     ice)
{
	gdouble friction;

	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), 0.0);

	friction = (rubber > 0.0 ? rubber : 0.0) * self->spec.grip;
	if (ice)
		friction = MAX (friction, BITES * MIN (self->spec.spikes / BITES_FROM, 1.0));
	return friction;
}

/* What soil bears of the sole when its lowest part is @sunk below the ground, N; @slope: gets
 * how much more that is for each metre further. */
static gdouble
find_bearing (LrgFootwear         *self,
              gdouble              depth,
              const LrgGroundSoil *soil,
              gdouble              sunk,
              gdouble             *slope)
{
	const gdouble stiffness = soil->k_c / self->spec.width + soil->k_phi;
	const gdouble lugs = find_lugs (self, depth);
	gdouble       sum = 0.0;
	gdouble       more = 0.0;
	guint         i;

	for (i = 0; i < self->n_layers; i++)
	{
		const gdouble lug = sunk - self->layers[i].height;
		const gdouble groove = lug - depth;

		if (!(self->layers[i].area > 0.0))
			continue;
		if (lug > 0.0)
		{
			const gdouble bears = self->layers[i].area * lugs * lrg_det_pow (lug, soil->n);

			sum += bears;
			more += bears / lug;
		}
		if (groove > 0.0 && lugs < 1.0)
		{
			const gdouble bears = self->layers[i].area * (1.0 - lugs) * lrg_det_pow (groove, soil->n);

			sum += bears;
			more += bears / groove;
		}
	}
	*slope = stiffness * soil->n * more;
	return stiffness * sum;
}

gdouble
lrg_footwear_sink (LrgFootwear         *self,
                   const LrgSoleState  *state,
                   const LrgGroundSoil *soil,
                   gdouble              load)
{
	gdouble depth;
	gdouble lugs;
	gdouble area = 0.0;
	gdouble stiffness;
	gdouble low = 0.0;
	gdouble high = DEEPEST;
	gdouble sunk;
	guint   i;

	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), 0.0);
	g_return_val_if_fail (soil != NULL, 0.0);

	if (!(load > 0.0))
		return 0.0;
	depth = find_depth (&self->spec, state);
	lugs = find_lugs (self, depth);
	stiffness = soil->k_c / self->spec.width + soil->k_phi;
	for (i = 0; i < self->n_layers; i++)
		area += self->layers[i].area;
	if (!(area > 0.0) || !(stiffness > 0.0))
		return DEEPEST;
	/* To begin with, as far as a plate goes: one of the lugs alone, or of the whole sole once
	 * they are in, whichever is less. */
	sunk = MIN (lrg_det_pow (load / (stiffness * area * lugs), 1.0 / soil->n),
	            depth + lrg_det_pow (load / (stiffness * area), 1.0 / soil->n));
	if (!(sunk < DEEPEST))
		sunk = 0.5 * DEEPEST;
	/* From there along the slope (Newton), which has it after three or four looks.  It bears
	 * more the deeper it is, so each look is an end that it does not go over; where the slope
	 * leads out of them, as it may where the lugs go in, half of what is between is next. */
	for (i = 0; i < 80u && high - low > 1e-9; i++)
	{
		gdouble       slope;
		const gdouble off = find_bearing (self, depth, soil, sunk, &slope) - load;
		gdouble       next = slope > 0.0 ? sunk - off / slope : -1.0;

		if (off < 0.0)
			low = sunk;
		else
			high = sunk;
		if (!(next >= low && next <= high))
			next = 0.5 * (low + high);
		else if (fabs (next - sunk) < 1e-9)
			return next;
		sunk = next;
	}
	return sunk < DEEPEST - 1e-8 ? sunk : DEEPEST;
}

gdouble
lrg_footwear_get_hold (LrgFootwear         *self,
                       const LrgSoleState  *state,
                       const LrgGroundSoil *soil,
                       gdouble              load,
                       gdouble              slip)
{
	g_return_val_if_fail (LRG_IS_FOOTWEAR (self), 0.0);
	g_return_val_if_fail (soil != NULL, 0.0);

	return load > 0.0 ? _lrg_footwear_get_hold_at (self, state, soil, load, slip, lrg_footwear_sink (self, state, soil, load)) : 0.0;
}

gdouble
_lrg_footwear_get_hold_at (LrgFootwear         *self,
                           const LrgSoleState  *state,
                           const LrgGroundSoil *soil,
                           gdouble              load,
                           gdouble              slip,
                           gdouble              sunk)
{
	gdouble depth;
	gdouble teeth;
	gdouble in = 0.0;
	gdouble within;
	gdouble over;

	if (!(load > 0.0) || !(slip > 0.0))
		return 0.0;
	depth = find_depth (&self->spec, state);
	/* points are teeth too */
	teeth = MAX (depth, self->spec.spikes);
	if (teeth > 1e-9)
		in = MIN ((self->spec.spikes > depth ? sunk + self->spec.spikes : sunk) / teeth, 1.0) * teeth / (teeth + SHALLOW);
	/* the soil breaks within itself, over all that is in it */
	within = soil->cohesion * lrg_footwear_get_area (self, state, sunk) + load * lrg_det_tan (soil->angle);
	/* or the sole slides over it */
	over = load * lrg_det_tan (ON_SOIL * soil->angle);
	return (in * within + (1.0 - in) * MIN (over, within)) * -lrg_det_expm1 (-MIN (slip / soil->shear, 700.0));
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_footwear_finalize (GObject *object)
{
	LrgFootwear *self = LRG_FOOTWEAR (object);

	g_free (self->name);
	G_OBJECT_CLASS (lrg_footwear_parent_class)->finalize (object);
}

static void
lrg_footwear_class_init (LrgFootwearClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_footwear_finalize;
}

static void
lrg_footwear_init (LrgFootwear *self)
{
	(void) self;
}
