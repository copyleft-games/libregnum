/* lrg-procedural-texture.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgProceduralTexture: the node table, the graph, its YAML form and the
 * compiler.
 *
 * The node table lists each type's inputs (with the value an unlinked one
 * reads), outputs (parts of the node's one register) and parameters.  The
 * types shared with LrgShaderGraph are written exactly as they are there.
 *
 * Compiling walks back from the output node depth first, so only nodes
 * that matter become instructions, resolves the width of the dynamic
 * ports as the shader graph does, and turns links into register numbers.
 * The program is immutable; changing the graph drops it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "lrg-procedural-texture-private.h"
#include "../core/lrg-data-loader.h"
#include "../graphics/lrg-hash-noise-private.h"

G_DEFINE_QUARK (lrg-procedural-texture-error-quark, lrg_procedural_texture_error)

#define DEFINE_ENUM(TypeName, function, ...)                                              \
GType                                                                                     \
function (void)                                                                           \
{                                                                                         \
	static gsize type_id = 0;                                                         \
	static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } };            \
                                                                                          \
	if (g_once_init_enter (&type_id))                                                 \
	{                                                                                 \
		GType id = g_enum_register_static (g_intern_static_string (#TypeName), values); \
                                                                                          \
		g_once_init_leave (&type_id, id);                                         \
	}                                                                                 \
	return (GType) type_id;                                                           \
}

#define VALUE(name, nick) { name, #name, nick }

DEFINE_ENUM (LrgProceduralTextureError, lrg_procedural_texture_error_get_type,
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, "parse"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_IO, "io"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE, "unknown-node"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT, "unknown-port"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_DUPLICATE_ID, "duplicate-id"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_CYCLE, "cycle"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_TYPE_MISMATCH, "type-mismatch"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_MISSING_INPUT, "missing-input"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT, "no-output"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_MULTIPLE_OUTPUTS, "multiple-outputs"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, "invalid-param"),
             VALUE (LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT, "limit"))

DEFINE_ENUM (LrgProceduralChannel, lrg_procedural_channel_get_type,
             VALUE (LRG_PROCEDURAL_CHANNEL_COLOR, "color"),
             VALUE (LRG_PROCEDURAL_CHANNEL_NORMAL, "normal"),
             VALUE (LRG_PROCEDURAL_CHANNEL_ROUGHNESS, "roughness"),
             VALUE (LRG_PROCEDURAL_CHANNEL_METALLIC, "metallic"),
             VALUE (LRG_PROCEDURAL_CHANNEL_OCCLUSION, "occlusion"),
             VALUE (LRG_PROCEDURAL_CHANNEL_HEIGHT, "height"),
             VALUE (LRG_PROCEDURAL_CHANNEL_EMISSION, "emission"),
             VALUE (LRG_PROCEDURAL_CHANNEL_ORM, "orm"))

DEFINE_ENUM (LrgProceduralPreset, lrg_procedural_preset_get_type,
             VALUE (LRG_PROCEDURAL_PRESET_FELT, "felt"),
             VALUE (LRG_PROCEDURAL_PRESET_RIBBON, "ribbon"),
             VALUE (LRG_PROCEDURAL_PRESET_BILL, "bill"),
             VALUE (LRG_PROCEDURAL_PRESET_FEATHER, "feather"),
             VALUE (LRG_PROCEDURAL_PRESET_SKIN, "skin"),
             VALUE (LRG_PROCEDURAL_PRESET_METAL, "metal"),
             VALUE (LRG_PROCEDURAL_PRESET_STONE, "stone"),
             VALUE (LRG_PROCEDURAL_PRESET_WOOD, "wood"))

/* ==========================================================================
 * Node table
 * ========================================================================== */

/* port widths; a dynamic port takes the widest source of its node */
#define DYN (0)
#define F   (1)
#define V2  (2)
#define V3  (3)
#define V4  (4)

typedef struct
{
	const gchar *name;
	guint        width;
	/* unlinked: NULL = required, numbers, or @uv @position @normal @view */
	const gchar *fallback;
} PortDef;

typedef struct
{
	const gchar *name;
	guint        offset;
	guint        width;
} OutDef;

typedef enum
{
	PARAM_NONE,
	PARAM_NUMBER,
	PARAM_NUMBERS,
	PARAM_CHOICE,  /* preset is the list, the first one the default */
	PARAM_TEXT,
	PARAM_STOPS
} ParamKind;

typedef struct
{
	const gchar *name;
	ParamKind    kind;
	const gchar *preset;
} ParamDef;

typedef struct
{
	const gchar *type;
	LrgPtOp      op;
	PortDef      inputs[LRG_PT_MAX_IN];
	OutDef       outputs[LRG_PT_MAX_OUT];
	ParamDef     params[LRG_PT_MAX_PARAMS];
} NodeDef;

#define NO_PORT  { { NULL, 0, NULL } }
#define NO_OUT   { { NULL, 0, 0 } }
#define NO_PARAM { { NULL, PARAM_NONE, NULL } }
#define OUT_DYN  { { "out", 0, DYN } }
#define SEED     { "seed", PARAM_NUMBER, "0" }

#define UNARY(t, op) \
	{ t, op, { { "in", DYN, "0" } }, OUT_DYN, NO_PARAM }
#define BINARY(t, op, a, b) \
	{ t, op, { { "a", DYN, a }, { "b", DYN, b } }, OUT_DYN, NO_PARAM }

static const NodeDef node_defs[] = {
	/* inputs */
	{ "uv", LRG_PT_UV, NO_PORT, { { "uv", 0, V2 } }, NO_PARAM },
	{ "position", LRG_PT_POSITION, NO_PORT, { { "position", 0, V3 } }, NO_PARAM },
	{ "normal", LRG_PT_NORMAL, NO_PORT, { { "normal", 0, V3 } }, NO_PARAM },
	{ "view_dir", LRG_PT_VIEW_DIR, NO_PORT, { { "view_dir", 0, V3 } }, NO_PARAM },
	{ "time", LRG_PT_TIME, NO_PORT, { { "time", 0, F } }, NO_PARAM },
	{ "vertex_color", LRG_PT_VERTEX_COLOR, NO_PORT,
	  { { "color", 0, V4 }, { "rgb", 0, V3 }, { "alpha", 3, F } }, NO_PARAM },
	{ "parameter", LRG_PT_PARAMETER, NO_PORT, { { "value", 0, DYN } },
	  { { "name", PARAM_TEXT, NULL }, { "type", PARAM_CHOICE, "float|vec2|vec3|vec4|color|sampler2D" },
	    { "default", PARAM_NUMBERS, NULL }, { "range", PARAM_NUMBERS, NULL },
	    { "hint", PARAM_TEXT, NULL }, { "texture", PARAM_TEXT, NULL } } },
	{ "constant", LRG_PT_CONSTANT, NO_PORT, { { "value", 0, DYN } },
	  { { "value", PARAM_NUMBERS, NULL } } },
	{ "layer", LRG_PT_LAYER, { { "default", DYN, "0" } },
	  { { "value", 0, F }, { "xy", 0, V2 }, { "xyz", 0, V3 }, { "xyzw", 0, V4 } },
	  { { "name", PARAM_TEXT, NULL } } },
	{ "curvature", LRG_PT_CURVATURE, { { "scale", F, "1" } },
	  { { "curvature", 0, F }, { "convex", 1, F }, { "concave", 2, F } }, NO_PARAM },
	{ "random", LRG_PT_RANDOM, NO_PORT, { { "out", 0, F } }, { SEED } },

	/* maths */
	BINARY ("add", LRG_PT_ADD, "0", "0"),
	BINARY ("sub", LRG_PT_SUB, "0", "0"),
	BINARY ("mul", LRG_PT_MUL, "1", "1"),
	BINARY ("div", LRG_PT_DIV, "0", "1"),
	{ "lerp", LRG_PT_LERP, { { "a", DYN, "0" }, { "b", DYN, "1" }, { "t", DYN, "0.5" } }, OUT_DYN, NO_PARAM },
	{ "dot", LRG_PT_DOT, { { "a", DYN, "0" }, { "b", DYN, "0" } }, { { "out", 0, F } }, NO_PARAM },
	{ "cross", LRG_PT_CROSS, { { "a", V3, "0" }, { "b", V3, "0" } }, { { "out", 0, V3 } }, NO_PARAM },
	UNARY ("normalize", LRG_PT_NORMALIZE),
	BINARY ("pow", LRG_PT_POW, "0", "1"),
	{ "clamp", LRG_PT_CLAMP, { { "in", DYN, "0" }, { "min", DYN, "0" }, { "max", DYN, "1" } }, OUT_DYN, NO_PARAM },
	UNARY ("saturate", LRG_PT_SATURATE),
	UNARY ("one_minus", LRG_PT_ONE_MINUS),
	{ "fresnel", LRG_PT_FRESNEL,
	  { { "normal", V3, "@normal" }, { "view_dir", V3, "@view" }, { "power", F, "5" } },
	  { { "out", 0, F } }, NO_PARAM },
	BINARY ("step", LRG_PT_STEP, "0.5", "0"),
	{ "smoothstep", LRG_PT_SMOOTHSTEP,
	  { { "edge0", DYN, "0" }, { "edge1", DYN, "1" }, { "x", DYN, "0" } }, OUT_DYN, NO_PARAM },
	UNARY ("sin", LRG_PT_SIN),
	UNARY ("cos", LRG_PT_COS),
	UNARY ("abs", LRG_PT_ABS),
	UNARY ("fract", LRG_PT_FRACT),
	UNARY ("floor", LRG_PT_FLOOR),
	BINARY ("min", LRG_PT_MIN, "0", "0"),
	BINARY ("max", LRG_PT_MAX, "0", "0"),
	{ "split", LRG_PT_SPLIT, { { "in", DYN, "0" } },
	  { { "x", 0, F }, { "y", 1, F }, { "z", 2, F }, { "w", 3, F } }, NO_PARAM },
	{ "combine", LRG_PT_COMBINE,
	  { { "x", F, "0" }, { "y", F, "0" }, { "z", F, "0" }, { "w", F, "1" } },
	  { { "xyzw", 0, V4 }, { "xyz", 0, V3 }, { "xy", 0, V2 } }, NO_PARAM },
	{ "swizzle", LRG_PT_SWIZZLE, { { "in", DYN, NULL } }, OUT_DYN, { { "mask", PARAM_TEXT, NULL } } },
	{ "remap", LRG_PT_REMAP,
	  { { "in", DYN, "0" }, { "in_min", DYN, "0" }, { "in_max", DYN, "1" },
	    { "out_min", DYN, "0" }, { "out_max", DYN, "1" } },
	  OUT_DYN, { { "clamp", PARAM_NUMBER, "1" } } },
	{ "transform", LRG_PT_TRANSFORM,
	  { { "position", V3, "@position" }, { "scale", V3, "1" }, { "rotate", V3, "0" }, { "offset", V3, "0" } },
	  { { "out", 0, V3 } }, NO_PARAM },

	/* colour */
	{ "ramp", LRG_PT_RAMP, { { "t", F, "0" } },
	  { { "color", 0, V4 }, { "rgb", 0, V3 }, { "alpha", 3, F }, { "r", 0, F } },
	  { { "interpolation", PARAM_CHOICE, "linear|smooth|constant" }, { "stops", PARAM_STOPS, NULL } } },
	{ "blend", LRG_PT_BLEND, { { "a", DYN, "0" }, { "b", DYN, "0" }, { "t", F, "1" } }, OUT_DYN,
	  { { "mode", PARAM_CHOICE,
	      "mix|multiply|screen|overlay|soft_light|add|subtract|darken|lighten|difference" } } },
	{ "hsv_adjust", LRG_PT_HSV_ADJUST,
	  { { "color", V3, "1" }, { "hue", F, "0" }, { "saturation", F, "1" }, { "value", F, "1" } },
	  { { "out", 0, V3 } }, NO_PARAM },
	{ "to_linear", LRG_PT_TO_LINEAR, { { "in", V3, "0" } }, { { "out", 0, V3 } }, NO_PARAM },
	{ "to_display", LRG_PT_TO_DISPLAY, { { "in", V3, "0" } }, { { "out", 0, V3 } }, NO_PARAM },

	/* procedural */
	{ "noise", LRG_PT_NOISE, { { "uv", V2, "@uv" }, { "scale", F, "10" } }, { { "out", 0, F } }, NO_PARAM },
	{ "noise_value", LRG_PT_NOISE_VALUE, { { "position", V3, "@position" }, { "scale", F, "10" } },
	  { { "out", 0, F }, { "signed", 1, F } }, { SEED } },
	{ "noise_simplex", LRG_PT_NOISE_SIMPLEX, { { "position", V3, "@position" }, { "scale", F, "10" } },
	  { { "out", 0, F }, { "signed", 1, F } }, { SEED } },
	{ "fbm", LRG_PT_FBM, { { "position", V3, "@position" }, { "scale", F, "4" } },
	  { { "out", 0, F }, { "signed", 1, F } },
	  { { "octaves", PARAM_NUMBER, "6" }, { "lacunarity", PARAM_NUMBER, "2" },
	    { "gain", PARAM_NUMBER, "0.5" }, SEED } },
	{ "ridged", LRG_PT_RIDGED, { { "position", V3, "@position" }, { "scale", F, "4" } },
	  { { "out", 0, F } },
	  { { "octaves", PARAM_NUMBER, "6" }, { "lacunarity", PARAM_NUMBER, "2" },
	    { "gain", PARAM_NUMBER, "0.5" }, SEED } },
	{ "cellular", LRG_PT_CELLULAR,
	  { { "position", V3, "@position" }, { "scale", F, "8" }, { "jitter", F, "1" } },
	  { { "f1", 0, F }, { "f2", 1, F }, { "edge", 2, F }, { "id", 3, F } }, { SEED } },
	{ "warp", LRG_PT_WARP,
	  { { "position", V3, "@position" }, { "amount", F, "0.1" }, { "scale", F, "3" } },
	  { { "out", 0, V3 } }, { { "octaves", PARAM_NUMBER, "3" }, SEED } },
	{ "gradient", LRG_PT_GRADIENT,
	  { { "position", V3, "@position" }, { "from", V3, "0" }, { "to", V3, "0 1 0" } },
	  { { "out", 0, F }, { "raw", 1, F } }, { { "kind", PARAM_CHOICE, "linear|spherical|cylindrical|angular" } } },
	{ "checker", LRG_PT_CHECKER, { { "uv", V2, "@uv" }, { "scale", F, "8" } }, { { "out", 0, F } }, NO_PARAM },
	{ "stripes", LRG_PT_STRIPES,
	  { { "in", F, "@uv" }, { "scale", F, "10" }, { "width", F, "0.5" }, { "phase", F, "0" } },
	  { { "out", 0, F }, { "height", 1, F }, { "id", 2, F } }, { SEED } },
	{ "bricks", LRG_PT_BRICKS,
	  { { "uv", V2, "@uv" }, { "columns", F, "4" }, { "rows", F, "8" }, { "mortar", F, "0.08" },
	    { "bevel", F, "0.08" } },
	  { { "out", 0, F }, { "height", 1, F }, { "id", 2, F } },
	  { { "offset", PARAM_NUMBER, "0.5" }, SEED } },
	{ "weave", LRG_PT_WEAVE,
	  { { "uv", V2, "@uv" }, { "columns", F, "20" }, { "rows", F, "20" }, { "width", F, "0.85" } },
	  { { "out", 0, F }, { "height", 1, F }, { "id", 2, F }, { "direction", 3, F } },
	  { { "pattern", PARAM_CHOICE, "plain|twill|satin|basket" }, SEED } },
	{ "wood", LRG_PT_WOOD,
	  { { "position", V3, "@position" }, { "scale", F, "10" }, { "distortion", F, "1" } },
	  { { "out", 0, F }, { "fiber", 1, F }, { "id", 2, F } },
	  { { "axis", PARAM_CHOICE, "x|y|z" }, SEED } },
	{ "marble", LRG_PT_MARBLE,
	  { { "position", V3, "@position" }, { "scale", F, "2" }, { "distortion", F, "2" }, { "sharpness", F, "3" } },
	  { { "out", 0, F }, { "turbulence", 1, F } }, { SEED } },

	/* outputs */
	{ "pbr_output", LRG_PT_PBR_OUTPUT,
	  { { "albedo", V3, "1" }, { "normal", V3, "@normal" }, { "metallic", F, "0" },
	    { "roughness", F, "0.5" }, { "ao", F, "1" }, { "emission", V3, "0" }, { "alpha", F, "1" },
	    { "alpha_clip", F, "0" }, { "height", F, "0" } },
	  NO_OUT, { { "blend", PARAM_CHOICE, "opaque|cutout|alpha|additive|multiply" },
	            { "cull", PARAM_CHOICE, "back|front|none" } } },
	{ "unlit_output", LRG_PT_UNLIT_OUTPUT,
	  { { "color", V3, "1" }, { "alpha", F, "1" }, { "alpha_clip", F, "0" } },
	  NO_OUT, { { "blend", PARAM_CHOICE, "opaque|cutout|alpha|additive|multiply" },
	            { "cull", PARAM_CHOICE, "back|front|none" } } },
};

static const NodeDef *
find_def (const gchar *type)
{
	guint i;

	for (i = 0; type != NULL && i < G_N_ELEMENTS (node_defs); i++)
		if (g_str_equal (node_defs[i].type, type))
			return &node_defs[i];
	return NULL;
}

static gint
find_input (const NodeDef *def,
            const gchar   *port)
{
	gint i;

	for (i = 0; i < LRG_PT_MAX_IN && def->inputs[i].name != NULL; i++)
		if (g_strcmp0 (def->inputs[i].name, port) == 0)
			return i;
	return -1;
}

static gint
find_output (const NodeDef *def,
             const gchar   *port)
{
	gint i;

	for (i = 0; i < LRG_PT_MAX_OUT && def->outputs[i].name != NULL; i++)
		if (g_strcmp0 (def->outputs[i].name, port) == 0)
			return i;
	return -1;
}

static gint
find_param (const NodeDef *def,
            const gchar   *name)
{
	gint i;

	for (i = 0; i < LRG_PT_MAX_PARAMS && def->params[i].name != NULL; i++)
		if (g_strcmp0 (def->params[i].name, name) == 0)
			return i;
	return -1;
}

static gboolean
is_output (const NodeDef *def)
{
	return def->op == LRG_PT_PBR_OUTPUT || def->op == LRG_PT_UNLIT_OUTPUT;
}

/* index of @value in "a|b|c", -1 when it is not there */
static gint
choice_index (const gchar *choices,
              const gchar *value)
{
	g_auto(GStrv) list = g_strsplit (choices, "|", -1);
	gint i;

	for (i = 0; list[i] != NULL; i++)
		if (g_strcmp0 (list[i], value) == 0)
			return i;
	return -1;
}

GStrv
lrg_procedural_texture_list_node_types (void)
{
	GStrv result = g_new0 (gchar *, G_N_ELEMENTS (node_defs) + 1);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (node_defs); i++)
		result[i] = g_strdup (node_defs[i].type);
	return result;
}

GStrv
lrg_procedural_texture_node_type_get_inputs (const gchar *type)
{
	const NodeDef *def = find_def (type);
	GStrv result;
	guint i;

	if (def == NULL)
		return NULL;
	result = g_new0 (gchar *, LRG_PT_MAX_IN + 1);
	for (i = 0; i < LRG_PT_MAX_IN && def->inputs[i].name != NULL; i++)
		result[i] = g_strdup (def->inputs[i].name);
	return result;
}

GStrv
lrg_procedural_texture_node_type_get_outputs (const gchar *type)
{
	const NodeDef *def = find_def (type);
	GStrv result;
	guint i;

	if (def == NULL)
		return NULL;
	result = g_new0 (gchar *, LRG_PT_MAX_OUT + 1);
	for (i = 0; i < LRG_PT_MAX_OUT && def->outputs[i].name != NULL; i++)
		result[i] = g_strdup (def->outputs[i].name);
	return result;
}

GStrv
lrg_procedural_texture_node_type_get_params (const gchar *type)
{
	const NodeDef *def = find_def (type);
	GStrv result;
	guint i;

	if (def == NULL)
		return NULL;
	result = g_new0 (gchar *, LRG_PT_MAX_PARAMS + 1);
	for (i = 0; i < LRG_PT_MAX_PARAMS && def->params[i].name != NULL; i++)
		result[i] = g_strdup (def->params[i].name);
	return result;
}

/* ==========================================================================
 * Point and sample
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgProceduralPoint, lrg_procedural_point,
                     lrg_procedural_point_copy, lrg_procedural_point_free)
G_DEFINE_BOXED_TYPE (LrgProceduralSample, lrg_procedural_sample,
                     lrg_procedural_sample_copy, lrg_procedural_sample_free)

void
lrg_procedural_point_init (LrgProceduralPoint *self)
{
	guint c;

	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof (*self));
	self->normal[1] = 1.0f;
	for (c = 0; c < 4; c++)
		self->color[c] = 1.0f;
}

LrgProceduralPoint *
lrg_procedural_point_new (void)
{
	LrgProceduralPoint *self = g_new (LrgProceduralPoint, 1);

	lrg_procedural_point_init (self);
	return self;
}

LrgProceduralPoint *
lrg_procedural_point_copy (const LrgProceduralPoint *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return g_memdup2 (self, sizeof (*self));
}

void
lrg_procedural_point_free (LrgProceduralPoint *self)
{
	g_free (self);
}

gboolean
lrg_procedural_point_set_layer (LrgProceduralPoint *self,
                                const gchar        *name,
                                const gfloat       *values,
                                guint               n_components)
{
	GQuark quark;
	guint i;

	g_return_val_if_fail (self != NULL && name != NULL && values != NULL, FALSE);
	g_return_val_if_fail (n_components >= 1 && n_components <= 4, FALSE);

	quark = g_quark_from_string (name);
	for (i = 0; i < self->n_layers; i++)
		if (self->layers[i].name == quark)
			break;
	if (i >= LRG_PROCEDURAL_POINT_MAX_LAYERS)
		return FALSE;
	memset (&self->layers[i], 0, sizeof (self->layers[i]));
	self->layers[i].name = quark;
	self->layers[i].n_components = n_components;
	memcpy (self->layers[i].values, values, n_components * sizeof (gfloat));
	self->n_layers = MAX (self->n_layers, i + 1);
	return TRUE;
}

LrgProceduralSample *
lrg_procedural_sample_copy (const LrgProceduralSample *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return g_memdup2 (self, sizeof (*self));
}

void
lrg_procedural_sample_free (LrgProceduralSample *self)
{
	g_free (self);
}

/* ==========================================================================
 * Graph
 * ========================================================================== */

typedef struct
{
	gfloat v[4];
	guint  n;
} Numbers;

typedef struct
{
	Numbers  numbers;
	gchar   *text;
} Param;

typedef struct
{
	gchar         *id;
	const NodeDef *def;
	gboolean       placed;
	gfloat         x;
	gfloat         y;
	Param          params[LRG_PT_MAX_PARAMS];
	LrgPtRamp     *ramp;                         /* as given; NULL: black to white */
	Numbers        inputs[LRG_PT_MAX_IN];
	gchar         *link_node[LRG_PT_MAX_IN];
	guint          link_out[LRG_PT_MAX_IN];
} Node;

struct _LrgProceduralTexture
{
	GObject       parent_instance;

	gchar        *name;
	guint         seed;
	gfloat        height_scale;
	gfloat        plane_size;
	gboolean      tileable;
	guint         samples;
	GPtrArray    *nodes;     /* Node, in insertion order */
	YamlMapping  *extra;     /* unknown members of the document */
	guint         next_id;

	GMutex        lock;      /* guards the compilation */
	LrgPtProgram *program;   /* atomic */
};

G_DEFINE_FINAL_TYPE (LrgProceduralTexture, lrg_procedural_texture, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_NAME,
	PROP_SEED,
	PROP_HEIGHT_SCALE,
	PROP_PLANE_SIZE,
	PROP_TILEABLE,
	PROP_SAMPLES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
node_free (gpointer data)
{
	Node *node = (Node *) data;
	guint i;

	for (i = 0; i < LRG_PT_MAX_PARAMS; i++)
		g_free (node->params[i].text);
	for (i = 0; i < LRG_PT_MAX_IN; i++)
		g_free (node->link_node[i]);
	g_free (node->ramp);
	g_free (node->id);
	g_free (node);
}

static void
program_free (LrgPtProgram *program)
{
	guint i;

	for (i = 0; i < program->n; i++)
		g_free (program->inst[i].ramp);
	g_free (program->inst);
	g_clear_pointer (&program->layers, g_ptr_array_unref);
	g_free (program);
}

/* every change of the graph passes here */
static void
changed (LrgProceduralTexture *self)
{
	LrgPtProgram *program = g_atomic_pointer_exchange (&self->program, NULL);

	if (program != NULL)
		program_free (program);
}

static Node *
find_node (LrgProceduralTexture *self,
           const gchar          *id)
{
	guint i;

	for (i = 0; id != NULL && i < self->nodes->len; i++)
	{
		Node *node = g_ptr_array_index (self->nodes, i);

		if (g_str_equal (node->id, id))
			return node;
	}
	return NULL;
}

static gboolean
valid_id (const gchar *id)
{
	const gchar *c;

	if (!g_ascii_isalpha (id[0]) && id[0] != '_')
		return FALSE;
	for (c = id; *c != '\0'; c++)
		if (!g_ascii_isalnum (*c) && *c != '_')
			return FALSE;
	return TRUE;
}

const gchar *
lrg_procedural_texture_add_node (LrgProceduralTexture  *self,
                                 const gchar           *type,
                                 const gchar           *id,
                                 GError               **error)
{
	const NodeDef *def;
	Node *node;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	def = find_def (type);
	if (def == NULL)
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE,
		             "unknown node type '%s'%s", type != NULL ? type : "(null)",
		             g_strcmp0 (type, "texture_sample") == 0 ?
		             " (images cannot be sampled on the CPU graph)" : "");
		return NULL;
	}
	if (self->nodes->len >= LRG_PROCEDURAL_TEXTURE_MAX_NODES)
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT,
		             "a graph holds at most %d nodes", LRG_PROCEDURAL_TEXTURE_MAX_NODES);
		return NULL;
	}
	if (id != NULL && !valid_id (id))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM,
		             "'%s' is not a node id (letters, digits and _)", id);
		return NULL;
	}
	if (id != NULL && find_node (self, id) != NULL)
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_DUPLICATE_ID,
		             "node id '%s' is already used", id);
		return NULL;
	}

	node = g_new0 (Node, 1);
	node->def = def;
	node->id = g_strdup (id);
	while (node->id == NULL)
	{
		g_autofree gchar *candidate = g_strdup_printf ("%s%u", type, ++self->next_id);

		if (find_node (self, candidate) == NULL)
			node->id = g_steal_pointer (&candidate);
	}
	g_ptr_array_add (self->nodes, node);
	changed (self);
	return node->id;
}

gboolean
lrg_procedural_texture_remove_node (LrgProceduralTexture *self,
                                    const gchar          *id)
{
	g_autofree gchar *name = NULL;
	Node *node;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	node = find_node (self, id);
	if (node == NULL)
		return FALSE;
	/* @id may be the node's own string */
	name = g_strdup (id);
	g_ptr_array_remove (self->nodes, node);
	for (i = 0; i < self->nodes->len; i++)
	{
		Node *other = g_ptr_array_index (self->nodes, i);

		for (k = 0; k < LRG_PT_MAX_IN; k++)
			if (g_strcmp0 (other->link_node[k], name) == 0)
				g_clear_pointer (&other->link_node[k], g_free);
	}
	changed (self);
	return TRUE;
}

GStrv
lrg_procedural_texture_get_node_ids (LrgProceduralTexture *self)
{
	GStrv result;
	guint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	result = g_new0 (gchar *, self->nodes->len + 1);
	for (i = 0; i < self->nodes->len; i++)
		result[i] = g_strdup (((Node *) g_ptr_array_index (self->nodes, i))->id);
	return result;
}

const gchar *
lrg_procedural_texture_get_node_type (LrgProceduralTexture *self,
                                      const gchar          *id)
{
	Node *node;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	node = find_node (self, id);
	return node != NULL ? node->def->type : NULL;
}

gboolean
lrg_procedural_texture_connect (LrgProceduralTexture  *self,
                                const gchar           *from_node,
                                const gchar           *from_port,
                                const gchar           *to_node,
                                const gchar           *to_port,
                                GError               **error)
{
	Node *from;
	Node *to;
	gint out;
	gint in;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	from = find_node (self, from_node);
	to = find_node (self, to_node);
	if (from == NULL || to == NULL)
	{
		const gchar *missing = from == NULL ? from_node : to_node;

		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE,
		             "no node '%s'", missing != NULL ? missing : "(null)");
		return FALSE;
	}
	out = find_output (from->def, from_port);
	in = find_input (to->def, to_port);
	if (out < 0 || in < 0)
	{
		const gchar *missing = out < 0 ? from_port : to_port;

		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT,
		             "node '%s' (%s) has no %s '%s'", out < 0 ? from->id : to->id,
		             out < 0 ? from->def->type : to->def->type, out < 0 ? "output" : "input",
		             missing != NULL ? missing : "(null)");
		return FALSE;
	}
	g_free (to->link_node[in]);
	to->link_node[in] = g_strdup (from->id);
	to->link_out[in] = (guint) out;
	changed (self);
	return TRUE;
}

gboolean
lrg_procedural_texture_disconnect (LrgProceduralTexture *self,
                                   const gchar          *to_node,
                                   const gchar          *to_port)
{
	Node *node;
	gint in;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	node = find_node (self, to_node);
	in = node != NULL ? find_input (node->def, to_port) : -1;
	if (node == NULL || in < 0 || node->link_node[in] == NULL)
		return FALSE;
	g_clear_pointer (&node->link_node[in], g_free);
	changed (self);
	return TRUE;
}

/* anything else could not be written to a file and read again */
static gboolean
all_finite (const gfloat *values,
            guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!isfinite (values[i]))
			return FALSE;
	return TRUE;
}

static void
set_numbers (Numbers      *out,
             const gfloat *values,
             guint         n)
{
	memset (out, 0, sizeof (*out));
	if (values == NULL)
		return;
	memcpy (out->v, values, n * sizeof (gfloat));
	out->n = n;
}

gboolean
lrg_procedural_texture_set_input_value (LrgProceduralTexture *self,
                                        const gchar          *id,
                                        const gchar          *port,
                                        const gfloat         *values,
                                        guint                 n_values)
{
	Node *node;
	gint in;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (n_values <= 4 && (values != NULL || n_values == 0), FALSE);

	node = find_node (self, id);
	in = node != NULL ? find_input (node->def, port) : -1;
	if (node == NULL || in < 0 || !all_finite (values, n_values))
		return FALSE;
	set_numbers (&node->inputs[in], values, n_values);
	changed (self);
	return TRUE;
}

gboolean
lrg_procedural_texture_set_node_param (LrgProceduralTexture *self,
                                       const gchar          *id,
                                       const gchar          *key,
                                       const gchar          *value)
{
	const ParamDef *def;
	Node *node;
	gint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	node = find_node (self, id);
	i = node != NULL ? find_param (node->def, key) : -1;
	if (node == NULL || i < 0)
		return FALSE;
	def = &node->def->params[i];
	if (def->kind != PARAM_TEXT && def->kind != PARAM_CHOICE)
		return FALSE;
	if (def->kind == PARAM_CHOICE && value != NULL && choice_index (def->preset, value) < 0)
		return FALSE;
	/* @value may be the string being replaced */
	{
		/* an empty text is none, as in a file */
		gchar *copy = value != NULL && value[0] != '\0' ? g_strdup (value) : NULL;

		g_free (node->params[i].text);
		node->params[i].text = copy;
	}
	changed (self);
	return TRUE;
}

gboolean
lrg_procedural_texture_set_node_values (LrgProceduralTexture *self,
                                        const gchar          *id,
                                        const gchar          *key,
                                        const gfloat         *values,
                                        guint                 n_values)
{
	const ParamDef *def;
	Node *node;
	gint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (n_values <= 4 && (values != NULL || n_values == 0), FALSE);

	node = find_node (self, id);
	i = node != NULL ? find_param (node->def, key) : -1;
	if (node == NULL || i < 0 || !all_finite (values, n_values))
		return FALSE;
	def = &node->def->params[i];
	if (def->kind != PARAM_NUMBERS && !(def->kind == PARAM_NUMBER && n_values <= 1))
		return FALSE;
	set_numbers (&node->params[i].numbers, values, n_values);
	changed (self);
	return TRUE;
}

gboolean
lrg_procedural_texture_set_ramp (LrgProceduralTexture *self,
                                 const gchar          *id,
                                 const gfloat         *positions,
                                 const gfloat         *colors,
                                 guint                 n_stops)
{
	Node *node;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (positions != NULL && colors != NULL, FALSE);

	node = find_node (self, id);
	if (node == NULL || node->def->op != LRG_PT_RAMP || n_stops == 0 ||
	    n_stops > LRG_PROCEDURAL_TEXTURE_MAX_STOPS)
		return FALSE;
	if (!all_finite (positions, n_stops) || !all_finite (colors, 4 * n_stops))
		return FALSE;
	g_free (node->ramp);
	node->ramp = g_new0 (LrgPtRamp, 1);
	node->ramp->n = n_stops;
	memcpy (node->ramp->position, positions, n_stops * sizeof (gfloat));
	memcpy (node->ramp->color, colors, 4u * n_stops * sizeof (gfloat));
	changed (self);
	return TRUE;
}

/* --- parameters ---------------------------------------------------------- */

/* the parameters of a `parameter` node, by index in the table */
enum { P_NAME, P_TYPE, P_DEFAULT };

/* 0 for a type that has no numbers */
static guint
parameter_width (const Node *node)
{
	const gchar *type = node->params[P_TYPE].text;

	if (type == NULL || g_str_equal (type, "float"))
		return 1;
	if (g_str_equal (type, "vec2"))
		return 2;
	if (g_str_equal (type, "vec3"))
		return 3;
	if (g_str_equal (type, "vec4") || g_str_equal (type, "color"))
		return 4;
	return 0;
}

static Node *
find_parameter (LrgProceduralTexture *self,
                const gchar          *name,
                guint                 from)
{
	guint i;

	for (i = from; i < self->nodes->len; i++)
	{
		Node *node = g_ptr_array_index (self->nodes, i);

		if (node->def->op == LRG_PT_PARAMETER && g_strcmp0 (node->params[P_NAME].text, name) == 0)
			return node;
	}
	return NULL;
}

/* a colour may leave its alpha out */
static void
parameter_value (const Node *node,
                 gfloat     *out)
{
	const Numbers *value = &node->params[P_DEFAULT].numbers;
	guint width = parameter_width (node);
	guint c;

	memset (out, 0, 4 * sizeof (gfloat));
	for (c = 0; c < width; c++)
		out[c] = value->n == 1 ? value->v[0] : c < value->n ? value->v[c] : (width == 4 && c == 3 ? 1.0f : 0.0f);
	if (value->n == 0 && width == 4)
		for (c = 0; c < 4; c++)
			out[c] = 1.0f;
}

GStrv
lrg_procedural_texture_list_parameters (LrgProceduralTexture *self)
{
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	names = g_ptr_array_new ();
	for (i = 0; i < self->nodes->len; i++)
	{
		Node *node = g_ptr_array_index (self->nodes, i);

		if (node->def->op == LRG_PT_PARAMETER && node->params[P_NAME].text != NULL &&
		    find_parameter (self, node->params[P_NAME].text, 0) == node)
			g_ptr_array_add (names, g_strdup (node->params[P_NAME].text));
	}
	g_ptr_array_add (names, NULL);
	return (GStrv) g_ptr_array_steal (names, NULL);
}

guint
lrg_procedural_texture_get_parameter (LrgProceduralTexture *self,
                                      const gchar          *name,
                                      gfloat               *out_values)
{
	Node *node;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), 0);
	g_return_val_if_fail (name != NULL && out_values != NULL, 0);

	memset (out_values, 0, 4 * sizeof (gfloat));
	node = find_parameter (self, name, 0);
	if (node == NULL)
		return 0;
	parameter_value (node, out_values);
	return parameter_width (node);
}

gboolean
lrg_procedural_texture_set_parameter (LrgProceduralTexture *self,
                                      const gchar          *name,
                                      const gfloat         *values,
                                      guint                 n_values)
{
	Node *node;
	guint width;
	guint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (name != NULL && values != NULL, FALSE);

	node = find_parameter (self, name, 0);
	if (node == NULL)
		return FALSE;
	width = parameter_width (node);
	if (n_values == 0 || (n_values != width &&
	    !(n_values == 3 && g_strcmp0 (node->params[P_TYPE].text, "color") == 0)) ||
	    !all_finite (values, n_values))
		return FALSE;
	/* the same name may stand on several nodes */
	for (i = 0; i < self->nodes->len; i++)
	{
		node = g_ptr_array_index (self->nodes, i);
		if (node->def->op == LRG_PT_PARAMETER && g_strcmp0 (node->params[P_NAME].text, name) == 0)
			set_numbers (&node->params[P_DEFAULT].numbers, values, n_values);
	}
	changed (self);
	return TRUE;
}

/* ==========================================================================
 * Compiler
 * ========================================================================== */

typedef struct
{
	LrgProceduralTexture *self;
	GHashTable           *index;    /* Node -> instruction + 1; 0 while it is being visited */
	GArray               *inst;
	GPtrArray            *layers;
} Compiler;

static gboolean
fail (GError                    **error,
      LrgProceduralTextureError   code,
      const Node                 *node,
      const gchar                *port,
      const gchar                *message)
{
	if (port != NULL)
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, code, "node '%s': input '%s': %s",
		             node->id, port, message);
	else
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, code, "node '%s': %s", node->id, message);
	return FALSE;
}

/* the width of an output once its node is compiled */
static guint
output_width (Compiler   *compiler,
              const Node *node,
              guint       out)
{
	const OutDef *def = &node->def->outputs[out];
	guint index;

	if (def->width != DYN)
		return def->width;
	index = GPOINTER_TO_UINT (g_hash_table_lookup (compiler->index, node));
	return g_array_index (compiler->inst, LrgPtInst, index - 1).width;
}

static gboolean
compile_params (Compiler    *compiler,
                const Node  *node,
                LrgPtInst   *inst,
                GError     **error)
{
	const NodeDef *def = node->def;
	guint i;

	inst->seed = lrg_hash_mix (compiler->self->seed);
	for (i = 0; i < LRG_PT_MAX_PARAMS && def->params[i].name != NULL; i++)
	{
		const ParamDef *param = &def->params[i];
		const Param *given = &node->params[i];

		if (param->kind == PARAM_NUMBER)
		{
			inst->p[i] = given->numbers.n > 0 ? given->numbers.v[0] :
			             (gfloat) g_ascii_strtod (param->preset, NULL);
			if (!isfinite (inst->p[i]))
				return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL,
				             "a parameter is not a finite number");
			if (g_str_equal (param->name, "seed"))
				inst->seed = lrg_hash_mix (inst->seed ^ (guint32) (gint64) CLAMP (inst->p[i], -2e9f, 4e9f));
			else if (g_str_equal (param->name, "octaves"))
				inst->p[i] = CLAMP (floorf (inst->p[i]), 1.0f, 16.0f);
		}
		else if (param->kind == PARAM_CHOICE)
			inst->p[i] = given->text != NULL ? (gfloat) choice_index (param->preset, given->text) :
			             g_str_equal (param->name, "axis") ? 1.0f : 0.0f;
	}

	switch (def->op)
	{
	case LRG_PT_PARAMETER:
		inst->width = parameter_width (node);
		if (node->params[P_NAME].text == NULL)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL, "it has no name");
		if (inst->width == 0)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL,
			             "a texture cannot be a parameter here");
		if (node->params[P_DEFAULT].numbers.n > inst->width ||
		    (node->params[P_DEFAULT].numbers.n > 1 && node->params[P_DEFAULT].numbers.n < inst->width &&
		     !(inst->width == 4 && node->params[P_DEFAULT].numbers.n == 3)))
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL,
			             "`default` does not fit the type");
		parameter_value (node, inst->value);
		break;
	case LRG_PT_CONSTANT:
		inst->width = node->params[0].numbers.n;
		if (inst->width == 0)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL, "it has no value");
		memcpy (inst->value, node->params[0].numbers.v, sizeof (inst->value));
		break;
	case LRG_PT_LAYER:
		if (node->params[0].text == NULL)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL, "it has no name");
		inst->layer = g_quark_from_string (node->params[0].text);
		for (i = 0; i < compiler->layers->len; i++)
			if (g_str_equal (g_ptr_array_index (compiler->layers, i), node->params[0].text))
				break;
		if (i == compiler->layers->len)
		{
			if (i == LRG_PROCEDURAL_POINT_MAX_LAYERS)
				return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT, node, NULL,
				             "the graph reads too many layers");
			g_ptr_array_add (compiler->layers, g_strdup (node->params[0].text));
		}
		break;
	case LRG_PT_RAMP:
		inst->ramp = g_new0 (LrgPtRamp, 1);
		if (node->ramp != NULL)
			*inst->ramp = *node->ramp;
		else
		{
			inst->ramp->n = 2;
			inst->ramp->position[1] = 1.0f;
			inst->ramp->color[0][3] = 1.0f;
			for (i = 0; i < 4; i++)
				inst->ramp->color[1][i] = 1.0f;
		}
		inst->ramp->interpolation = (guint) inst->p[0];
		_lrg_pt_ramp_prepare (inst->ramp);
		break;
	default:
		break;
	}
	return TRUE;
}

/* "0", "0 1 0" */
static guint
parse_fallback (const gchar *text,
                gfloat      *out)
{
	guint n = 0;

	while (n < 4 && *text != '\0')
	{
		gchar *end = NULL;

		out[n++] = (gfloat) g_ascii_strtod (text, &end);
		text = end;
		while (*text == ' ')
			text++;
	}
	return n;
}

static gboolean
compile_node (Compiler    *compiler,
              Node        *node,
              GError     **error)
{
	const NodeDef *def = node->def;
	LrgPtInst inst;
	guint width = 1;
	guint i;
	guint n;

	if (g_hash_table_contains (compiler->index, node))
	{
		if (g_hash_table_lookup (compiler->index, node) != NULL)
			return TRUE;
		return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_CYCLE, node, NULL, "it is part of a cycle");
	}
	g_hash_table_insert (compiler->index, node, NULL);

	memset (&inst, 0, sizeof (inst));
	inst.op = def->op;

	/* sources first, so their widths are known */
	for (i = 0; i < LRG_PT_MAX_IN && def->inputs[i].name != NULL; i++)
	{
		const PortDef *port = &def->inputs[i];
		LrgPtInput *in = &inst.in[i];

		if (node->link_node[i] != NULL)
		{
			Node *from = find_node (compiler->self, node->link_node[i]);

			if (from == NULL)
				return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE, node, port->name,
				             "its source is gone");
			if (!compile_node (compiler, from, error))
				return FALSE;
			in->source = LRG_PT_SRC_REGISTER;
			in->reg = GPOINTER_TO_UINT (g_hash_table_lookup (compiler->index, from)) - 1;
			in->offset = (guint8) from->def->outputs[node->link_out[i]].offset;
			in->src_width = (guint8) output_width (compiler, from, node->link_out[i]);
		}
		else if (node->inputs[i].n > 0)
		{
			in->src_width = (guint8) node->inputs[i].n;
			memcpy (in->k, node->inputs[i].v, sizeof (in->k));
		}
		else if (port->fallback == NULL)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_MISSING_INPUT, node, port->name,
			             "it must be linked");
		else if (port->fallback[0] == '@')
		{
			in->source = port->fallback[1] == 'u' ? LRG_PT_SRC_UV :
			             port->fallback[1] == 'p' ? LRG_PT_SRC_POSITION :
			             port->fallback[1] == 'n' ? LRG_PT_SRC_NORMAL : LRG_PT_SRC_VIEW;
			in->src_width = in->source == LRG_PT_SRC_UV ? 2 : 3;
		}
		else
			in->src_width = (guint8) parse_fallback (port->fallback, in->k);
		if (port->width == DYN)
			width = MAX (width, in->src_width);
	}
	inst.n_in = i;
	inst.width = width;

	for (i = 0; i < inst.n_in; i++)
	{
		guint want = def->inputs[i].width != DYN ? def->inputs[i].width : width;
		guint have = inst.in[i].src_width;

		if (have != 1 && have < want)
		{
			g_autofree gchar *message = g_strdup_printf ("type mismatch (vec%u -> vec%u)", have, want);

			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_TYPE_MISMATCH, node, def->inputs[i].name,
			             message);
		}
		inst.in[i].width = (guint8) want;
	}

	switch (def->op)
	{
	case LRG_PT_SPLIT:
		/* a float fills x only, like the vec4 it becomes in GLSL */
		inst.in[0].width = inst.in[0].src_width;
		break;
	case LRG_PT_LAYER:
		/* a layer is read with as many components as it has */
		inst.width = 4;
		inst.in[0].width = inst.in[0].src_width == 1 ? 4 : inst.in[0].src_width;
		break;
	case LRG_PT_SWIZZLE:
	{
		const gchar *mask = node->params[0].text;

		n = mask != NULL ? (guint) strlen (mask) : 0;
		if (n < 1 || n > 4)
			return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL,
			             "`mask` needs 1 to 4 letters");
		for (i = 0; i < n; i++)
		{
			const gchar *set = strchr ("rgba", mask[0]) != NULL ? "rgba" : "xyzw";
			const gchar *at = strchr (set, mask[i]);

			if (at == NULL || ((guint) (at - set) >= inst.in[0].src_width && inst.in[0].src_width > 1))
				return fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, node, NULL,
				             "`mask` names a component its input does not have");
			inst.swizzle[i] = (guint8) (at - set);
		}
		if (inst.in[0].src_width == 1)
			inst.in[0].width = 4;
		inst.width = n;
		break;
	}
	default:
		break;
	}

	if (!compile_params (compiler, node, &inst, error))
	{
		g_free (inst.ramp);
		return FALSE;
	}
	g_array_append_val (compiler->inst, inst);
	g_hash_table_insert (compiler->index, node, GUINT_TO_POINTER (compiler->inst->len));
	return TRUE;
}

static LrgPtProgram *
compile (LrgProceduralTexture  *self,
         GError               **error)
{
	Compiler compiler;
	Node *output = NULL;
	LrgPtProgram *program = NULL;
	gboolean ok;
	guint i;
	guint k;

	for (i = 0; i < self->nodes->len; i++)
	{
		Node *node = g_ptr_array_index (self->nodes, i);

		if (!is_output (node->def))
			continue;
		if (output != NULL)
		{
			fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_MULTIPLE_OUTPUTS, node, NULL,
			      "a graph has only one output node");
			return NULL;
		}
		output = node;
	}
	if (output == NULL)
	{
		g_set_error_literal (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT,
		                     "the graph has no output node (pbr_output or unlit_output)");
		return NULL;
	}

	compiler.self = self;
	compiler.index = g_hash_table_new (NULL, NULL);
	compiler.inst = g_array_new (FALSE, FALSE, sizeof (LrgPtInst));
	compiler.layers = g_ptr_array_new_with_free_func (g_free);
	ok = compile_node (&compiler, output, error);

	program = g_new0 (LrgPtProgram, 1);
	program->n = compiler.inst->len;
	program->inst = (LrgPtInst *) g_array_free (compiler.inst, FALSE);
	program->layers = compiler.layers;
	g_hash_table_unref (compiler.index);
	if (!ok)
	{
		program_free (program);
		return NULL;
	}

	if (output->def->op == LRG_PT_PBR_OUTPUT)
	{
		LrgPtInst *last = &program->inst[program->n - 1];

		program->uses_height = last->in[LRG_PT_OUT_HEIGHT].source == LRG_PT_SRC_REGISTER;
		program->uses_normal = last->in[LRG_PT_OUT_NORMAL].source != LRG_PT_SRC_NORMAL;
		program->uses_emission = last->in[LRG_PT_OUT_EMISSION].source != LRG_PT_SRC_CONSTANT ||
		                         last->in[LRG_PT_OUT_EMISSION].k[0] != 0.0f ||
		                         last->in[LRG_PT_OUT_EMISSION].k[1] != 0.0f ||
		                         last->in[LRG_PT_OUT_EMISSION].k[2] != 0.0f;
		if (program->uses_height)
			program->inst[last->in[LRG_PT_OUT_HEIGHT].reg].for_height = TRUE;
	}
	else
		program->uses_emission = TRUE;
	/* sources stand before their users, so one pass backwards marks them */
	for (i = program->n; i-- > 0;)
	{
		LrgPtInst *inst = &program->inst[i];

		if (inst->op == LRG_PT_CURVATURE)
			program->uses_curvature = TRUE;
		if (inst->for_height)
			for (k = 0; k < inst->n_in; k++)
				if (inst->in[k].source == LRG_PT_SRC_REGISTER)
					program->inst[inst->in[k].reg].for_height = TRUE;
	}
	return program;
}

const LrgPtProgram *
_lrg_procedural_texture_get_program (LrgProceduralTexture  *self,
                                     GError               **error)
{
	LrgPtProgram *program = g_atomic_pointer_get (&self->program);

	if (program != NULL)
		return program;
	g_mutex_lock (&self->lock);
	program = g_atomic_pointer_get (&self->program);
	if (program == NULL)
	{
		program = compile (self, error);
		g_atomic_pointer_set (&self->program, program);
	}
	g_mutex_unlock (&self->lock);
	return program;
}

gboolean
lrg_procedural_texture_prepare (LrgProceduralTexture  *self,
                                GError               **error)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return _lrg_procedural_texture_get_program (self, error) != NULL;
}

gboolean
lrg_procedural_texture_uses_curvature (LrgProceduralTexture *self)
{
	const LrgPtProgram *program;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	program = _lrg_procedural_texture_get_program (self, NULL);
	return program != NULL && program->uses_curvature;
}

gboolean
lrg_procedural_texture_uses_height (LrgProceduralTexture *self)
{
	const LrgPtProgram *program;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	program = _lrg_procedural_texture_get_program (self, NULL);
	return program != NULL && program->uses_height;
}

GStrv
lrg_procedural_texture_list_layers (LrgProceduralTexture *self)
{
	const LrgPtProgram *program;
	GStrv result;
	guint i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	program = _lrg_procedural_texture_get_program (self, NULL);
	if (program == NULL)
		return g_new0 (gchar *, 1);
	result = g_new0 (gchar *, program->layers->len + 1);
	for (i = 0; i < program->layers->len; i++)
		result[i] = g_strdup (g_ptr_array_index (program->layers, i));
	return result;
}

gboolean
lrg_procedural_texture_evaluate (LrgProceduralTexture      *self,
                                 const LrgProceduralPoint  *point,
                                 LrgProceduralSample       *out_sample,
                                 GError                   **error)
{
	const LrgPtProgram *program;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (point != NULL && out_sample != NULL, FALSE);

	program = _lrg_procedural_texture_get_program (self, error);
	if (program == NULL)
	{
		memset (out_sample, 0, sizeof (*out_sample));
		return FALSE;
	}
	_lrg_pt_program_evaluate (program, point, out_sample);
	return TRUE;
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

static gboolean
parse_fail (GError                    **error,
            LrgProceduralTextureError   code,
            const gchar                *source,
            const gchar                *where,
            const gchar                *message)
{
	g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, code, "%s: %s: %s", source, where, message);
	return FALSE;
}

static const gchar *
yaml_text (YamlNode *node)
{
	const gchar *text;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
		return NULL;
	text = yaml_node_get_scalar (node);
	return text != NULL && text[0] != '\0' ? text : NULL;
}

static gboolean
yaml_number (YamlNode *node,
             gfloat   *out)
{
	const gchar *text = yaml_text (node);
	gchar *end = NULL;
	gdouble value;

	if (text == NULL)
		return FALSE;
	value = g_ascii_strtod (text, &end);
	if (end == text || *end != '\0' || !isfinite (value))
		return FALSE;
	/* finite as a double may still be too much for a float */
	*out = (gfloat) value;
	return isfinite (*out);
}

/* "#rrggbb" or "#rrggbbaa" */
static gboolean
hex_color (const gchar *text,
           Numbers     *out)
{
	gsize length;
	guint i;

	if (text == NULL || text[0] != '#')
		return FALSE;
	length = strlen (text + 1);
	if (length != 6 && length != 8)
		return FALSE;
	for (i = 1; text[i] != '\0'; i++)
		if (!g_ascii_isxdigit (text[i]))
			return FALSE;
	memset (out, 0, sizeof (*out));
	out->n = (guint) length / 2;
	for (i = 0; i < out->n; i++)
		out->v[i] = (16 * g_ascii_xdigit_value (text[1 + 2 * i]) +
		             g_ascii_xdigit_value (text[2 + 2 * i])) / 255.0f;
	return TRUE;
}

/* a number, a list of 1 to 4 numbers, or a colour */
static gboolean
yaml_numbers (YamlNode *node,
              Numbers  *out)
{
	YamlSequence *seq;
	guint i;
	guint n;

	memset (out, 0, sizeof (*out));
	if (yaml_number (node, &out->v[0]))
	{
		out->n = 1;
		return TRUE;
	}
	if (hex_color (yaml_text (node), out))
		return TRUE;
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return FALSE;
	seq = yaml_node_get_sequence (node);
	n = yaml_sequence_get_length (seq);
	if (n < 1 || n > 4)
		return FALSE;
	for (i = 0; i < n; i++)
		if (!yaml_number (yaml_sequence_get_element (seq, i), &out->v[i]))
			return FALSE;
	out->n = n;
	return TRUE;
}

static gboolean
yaml_boolean (YamlNode *node,
              gboolean *out)
{
	const gchar *text = yaml_text (node);

	if (text == NULL)
		return FALSE;
	*out = g_ascii_strcasecmp (text, "true") == 0 || g_ascii_strcasecmp (text, "yes") == 0 ||
	       g_str_equal (text, "1");
	return *out || g_ascii_strcasecmp (text, "false") == 0 || g_ascii_strcasecmp (text, "no") == 0 ||
	       g_str_equal (text, "0");
}

static gboolean
parse_stops (Node         *node,
             YamlNode     *value,
             const gchar  *source,
             const gchar  *where,
             GError      **error)
{
	YamlSequence *seq;
	guint i;

	if (value == NULL || yaml_node_get_node_type (value) != YAML_NODE_SEQUENCE)
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where, "`stops` is not a list");
	seq = yaml_node_get_sequence (value);
	if (yaml_sequence_get_length (seq) < 1 ||
	    yaml_sequence_get_length (seq) > LRG_PROCEDURAL_TEXTURE_MAX_STOPS)
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT, source, where,
		                   "a ramp has 1 to 32 stops");
	g_free (node->ramp);
	node->ramp = g_new0 (LrgPtRamp, 1);
	node->ramp->n = yaml_sequence_get_length (seq);
	for (i = 0; i < node->ramp->n; i++)
	{
		YamlNode *item = yaml_sequence_get_element (seq, i);
		YamlMapping *map;
		Numbers color;

		if (yaml_node_get_node_type (item) != YAML_NODE_MAPPING)
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "a stop is not a mapping with `at` and `color`");
		map = yaml_node_get_mapping (item);
		if (!yaml_number (yaml_mapping_get_member (map, "at"), &node->ramp->position[i]) ||
		    !yaml_numbers (yaml_mapping_get_member (map, "color"), &color) || color.n == 2)
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "a stop needs a number `at` and a `color` of 1, 3 or 4 numbers or \"#rrggbb\"");
		if (color.n == 1)
			color.v[1] = color.v[2] = color.v[0];
		if (color.n != 4)
			color.v[3] = 1.0f;
		memcpy (node->ramp->color[i], color.v, sizeof (color.v));
	}
	return TRUE;
}

static gboolean
parse_params (Node         *node,
              YamlMapping  *map,
              const gchar  *source,
              const gchar  *where,
              GError      **error)
{
	guint i;

	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);
		YamlNode *value = yaml_mapping_get_value (map, i);
		gint p = find_param (node->def, key);
		const ParamDef *def;
		g_autofree gchar *message = NULL;
		gboolean ok = FALSE;
		gboolean flag;

		if (p < 0)
		{
			message = g_strdup_printf ("a %s node has no parameter '%s'", node->def->type, key);
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, source, where, message);
		}
		def = &node->def->params[p];
		switch (def->kind)
		{
		case PARAM_STOPS:
			if (!parse_stops (node, value, source, where, error))
				return FALSE;
			ok = TRUE;
			break;
		case PARAM_NUMBER:
			ok = yaml_numbers (value, &node->params[p].numbers) && node->params[p].numbers.n == 1;
			if (!ok && yaml_boolean (value, &flag))
			{
				node->params[p].numbers.v[0] = flag ? 1.0f : 0.0f;
				node->params[p].numbers.n = 1;
				ok = TRUE;
			}
			break;
		case PARAM_NUMBERS:
			ok = yaml_numbers (value, &node->params[p].numbers);
			break;
		case PARAM_CHOICE:
		case PARAM_TEXT:
			ok = yaml_text (value) != NULL &&
			     (def->kind == PARAM_TEXT || choice_index (def->preset, yaml_text (value)) >= 0);
			if (ok)
			{
				g_free (node->params[p].text);
				node->params[p].text = g_strdup (yaml_text (value));
			}
			break;
		case PARAM_NONE:
		default:
			break;
		}
		if (!ok)
		{
			message = g_strdup_printf ("invalid value of parameter '%s'%s%s", key,
			                           def->kind == PARAM_CHOICE ? ", one of " : "",
			                           def->kind == PARAM_CHOICE ? def->preset : "");
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM, source, where, message);
		}
	}
	return TRUE;
}

/* "node.port" */
static gboolean
split_endpoint (const gchar  *text,
                gchar       **out_node,
                gchar       **out_port)
{
	const gchar *dot = text != NULL ? strrchr (text, '.') : NULL;

	if (dot == NULL || dot == text || dot[1] == '\0')
		return FALSE;
	*out_node = g_strndup (text, (gsize) (dot - text));
	*out_port = g_strdup (dot + 1);
	return TRUE;
}

/* a node without its links: they may name nodes further down */
static gboolean
parse_node (LrgProceduralTexture  *self,
            YamlNode              *entry,
            const gchar           *source,
            const gchar           *where,
            GError               **error)
{
	g_autoptr(GError) local = NULL;
	YamlMapping *map;
	YamlNode *value;
	const gchar *id;
	Node *node;
	guint i;

	if (yaml_node_get_node_type (entry) != YAML_NODE_MAPPING)
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where, "a node is not a mapping");
	map = yaml_node_get_mapping (entry);
	id = yaml_text (yaml_mapping_get_member (map, "id"));
	if (id == NULL || yaml_text (yaml_mapping_get_member (map, "type")) == NULL)
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
		                   "a node needs an `id` and a `type`");
	if (lrg_procedural_texture_add_node (self, yaml_text (yaml_mapping_get_member (map, "type")), id,
	                                     &local) == NULL)
		return parse_fail (error, (LrgProceduralTextureError) local->code, source, where, local->message);
	node = find_node (self, id);

	value = yaml_mapping_get_member (map, "position");
	if (value != NULL)
	{
		Numbers at;

		if (!yaml_numbers (value, &at) || at.n != 2)
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "`position` is not [x, y]");
		node->placed = TRUE;
		node->x = at.v[0];
		node->y = at.v[1];
	}
	value = yaml_mapping_get_member (map, "params");
	if (value != NULL && yaml_node_get_node_type (value) != YAML_NODE_NULL)
	{
		if (yaml_node_get_node_type (value) != YAML_NODE_MAPPING)
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "`params` is not a mapping");
		if (!parse_params (node, yaml_node_get_mapping (value), source, where, error))
			return FALSE;
	}
	value = yaml_mapping_get_member (map, "inputs");
	if (value != NULL && yaml_node_get_node_type (value) != YAML_NODE_NULL)
	{
		YamlMapping *inputs;

		if (yaml_node_get_node_type (value) != YAML_NODE_MAPPING)
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "`inputs` is not a mapping");
		inputs = yaml_node_get_mapping (value);
		for (i = 0; i < yaml_mapping_get_size (inputs); i++)
		{
			const gchar *key = yaml_mapping_get_key (inputs, i);
			gint in = find_input (node->def, key);
			g_autofree gchar *from_node = NULL;
			g_autofree gchar *from_port = NULL;
			g_autofree gchar *message = NULL;

			if (in < 0)
			{
				message = g_strdup_printf ("a %s node has no input '%s'", node->def->type, key);
				return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT, source, where, message);
			}
			if (!yaml_numbers (yaml_mapping_get_value (inputs, i), &node->inputs[in]) &&
			    !split_endpoint (yaml_text (yaml_mapping_get_value (inputs, i)), &from_node, &from_port))
			{
				message = g_strdup_printf ("input '%s' is neither numbers, a \"#rrggbb\" colour nor "
				                           "`node.output`", key);
				return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where, message);
			}
		}
	}
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);

		if (g_strcmp0 (key, "id") != 0 && g_strcmp0 (key, "type") != 0 && g_strcmp0 (key, "position") != 0 &&
		    g_strcmp0 (key, "params") != 0 && g_strcmp0 (key, "inputs") != 0)
		{
			g_autofree gchar *message = g_strdup_printf ("a node has no member '%s'", key);

			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where, message);
		}
	}
	return TRUE;
}

static gboolean
parse_link (LrgProceduralTexture  *self,
            const gchar           *from,
            const gchar           *to_node,
            const gchar           *to_port,
            const gchar           *source,
            const gchar           *where,
            GError               **error)
{
	g_autofree gchar *from_node = NULL;
	g_autofree gchar *from_port = NULL;
	g_autoptr(GError) local = NULL;

	if (!split_endpoint (from, &from_node, &from_port))
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
		                   "a link needs `node.output`");
	if (!lrg_procedural_texture_connect (self, from_node, from_port, to_node, to_port, &local))
		return parse_fail (error, (LrgProceduralTextureError) local->code, source, where, local->message);
	return TRUE;
}

/* the links written in place of input values */
static gboolean
parse_inline_links (LrgProceduralTexture  *self,
                    YamlMapping           *map,
                    const gchar           *source,
                    const gchar           *where,
                    GError               **error)
{
	YamlNode *value = yaml_mapping_get_member (map, "inputs");
	const gchar *id = yaml_text (yaml_mapping_get_member (map, "id"));
	YamlMapping *inputs;
	guint i;

	if (value == NULL || yaml_node_get_node_type (value) != YAML_NODE_MAPPING)
		return TRUE;
	inputs = yaml_node_get_mapping (value);
	for (i = 0; i < yaml_mapping_get_size (inputs); i++)
	{
		Numbers ignored;

		if (yaml_numbers (yaml_mapping_get_value (inputs, i), &ignored))
			continue;
		if (!parse_link (self, yaml_text (yaml_mapping_get_value (inputs, i)), id,
		                 yaml_mapping_get_key (inputs, i), source, where, error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
parse_root (LrgProceduralTexture  *self,
            YamlNode              *root,
            const gchar           *source,
            GError               **error)
{
	YamlMapping *map;
	YamlSequence *nodes = NULL;
	YamlSequence *links = NULL;
	guint i;

	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, "/", "not a mapping");
	map = yaml_node_get_mapping (root);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);
		YamlNode *value = yaml_mapping_get_value (map, i);
		gfloat number = 0.0f;
		gboolean ok = TRUE;

		if (g_str_equal (key, "version"))
			ok = yaml_number (value, &number) && number == 1.0f;
		else if (g_str_equal (key, "name"))
		{
			/* an empty name is a name */
			ok = yaml_node_get_node_type (value) == YAML_NODE_SCALAR;
			if (ok)
			{
				const gchar *text = yaml_node_get_scalar (value);

				lrg_procedural_texture_set_name (self, text != NULL ? text : "");
			}
		}
		else if (g_str_equal (key, "seed"))
		{
			gchar *end = NULL;
			const gchar *text = yaml_text (value);
			guint64 seed = text != NULL ? g_ascii_strtoull (text, &end, 10) : 0;

			ok = text != NULL && end != text && *end == '\0' && text[0] != '-' && seed <= G_MAXUINT32;
			self->seed = (guint) seed;
		}
		else if (g_str_equal (key, "height_scale"))
			ok = yaml_number (value, &self->height_scale);
		else if (g_str_equal (key, "plane_size"))
			ok = yaml_number (value, &self->plane_size) && self->plane_size > 0.0f;
		else if (g_str_equal (key, "tileable"))
			ok = yaml_boolean (value, &self->tileable);
		else if (g_str_equal (key, "samples"))
		{
			ok = yaml_number (value, &number) && number >= 1.0f && number <= 8.0f;
			self->samples = (guint) number;
		}
		else if (g_str_equal (key, "nodes") || g_str_equal (key, "links"))
		{
			if (yaml_node_get_node_type (value) == YAML_NODE_SEQUENCE)
				*(key[0] == 'n' ? &nodes : &links) = yaml_node_get_sequence (value);
			else
				ok = yaml_node_get_node_type (value) == YAML_NODE_NULL;
		}
		else
		{
			if (self->extra == NULL)
				self->extra = yaml_mapping_new ();
			yaml_mapping_set_member (self->extra, key, value);
		}
		if (!ok)
		{
			g_autofree gchar *where = g_strconcat ("/", key, NULL);

			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where, "invalid value");
		}
	}

	for (i = 0; nodes != NULL && i < yaml_sequence_get_length (nodes); i++)
	{
		g_autofree gchar *where = g_strdup_printf ("/nodes/%u", i);

		if (!parse_node (self, yaml_sequence_get_element (nodes, i), source, where, error))
			return FALSE;
	}
	for (i = 0; nodes != NULL && i < yaml_sequence_get_length (nodes); i++)
	{
		g_autofree gchar *where = g_strdup_printf ("/nodes/%u", i);

		if (!parse_inline_links (self, yaml_node_get_mapping (yaml_sequence_get_element (nodes, i)),
		                         source, where, error))
			return FALSE;
	}
	for (i = 0; links != NULL && i < yaml_sequence_get_length (links); i++)
	{
		g_autofree gchar *where = g_strdup_printf ("/links/%u", i);
		g_autofree gchar *to_node = NULL;
		g_autofree gchar *to_port = NULL;
		YamlNode *entry = yaml_sequence_get_element (links, i);

		if (yaml_node_get_node_type (entry) != YAML_NODE_MAPPING ||
		    !split_endpoint (yaml_text (yaml_mapping_get_member (yaml_node_get_mapping (entry), "to")),
		                     &to_node, &to_port))
			return parse_fail (error, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, source, where,
			                   "a link needs `from: node.output` and `to: node.input`");
		if (!parse_link (self, yaml_text (yaml_mapping_get_member (yaml_node_get_mapping (entry), "from")),
		                 to_node, to_port, source, where, error))
			return FALSE;
	}
	return TRUE;
}

LrgProceduralTexture *
lrg_procedural_texture_new_from_data (const gchar  *data,
                                      gssize        length,
                                      GError      **error)
{
	g_autoptr(LrgProceduralTexture) self = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, "%s",
		             local != NULL ? local->message : "malformed YAML");
		return NULL;
	}
	self = lrg_procedural_texture_new ();
	if (!parse_root (self, yaml_parser_get_root (parser), "(data)", error))
		return NULL;
	return g_steal_pointer (&self);
}

LrgProceduralTexture *
lrg_procedural_texture_new_from_file (const gchar  *path,
                                      GError      **error)
{
	g_autoptr(LrgProceduralTexture) self = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *data = NULL;
	gsize length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, &local))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO, "%s",
		             local->message);
		return NULL;
	}
	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, (gssize) length, &local))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE, "%s: %s",
		             path, local != NULL ? local->message : "malformed YAML");
		return NULL;
	}
	self = lrg_procedural_texture_new ();
	if (!parse_root (self, yaml_parser_get_root (parser), path, error))
		return NULL;
	return g_steal_pointer (&self);
}

static YamlNode *
numbers_to_yaml (const gfloat *v,
                 guint         n)
{
	g_autoptr(YamlSequence) seq = NULL;
	guint i;

	if (n == 1)
		return lrg_data_yaml_float (v[0]);
	seq = yaml_sequence_new ();
	for (i = 0; i < n; i++)
	{
		g_autoptr(YamlNode) item = lrg_data_yaml_float (v[i]);

		yaml_sequence_add_element (seq, item);
	}
	return yaml_node_new_sequence (seq);
}

/* takes @node */
static void
put (YamlMapping *map,
     const gchar *key,
     YamlNode    *node)
{
	yaml_mapping_set_member (map, key, node);
	yaml_node_unref (node);
}

static YamlNode *
node_to_yaml (const Node *node)
{
	g_autoptr(YamlMapping) map = yaml_mapping_new ();
	g_autoptr(YamlMapping) params = yaml_mapping_new ();
	g_autoptr(YamlMapping) inputs = yaml_mapping_new ();
	guint i;

	put (map, "id", lrg_data_yaml_string (node->id));
	put (map, "type", lrg_data_yaml_string (node->def->type));
	if (node->placed)
	{
		gfloat at[2];

		at[0] = node->x;
		at[1] = node->y;
		put (map, "position", numbers_to_yaml (at, 2));
	}
	for (i = 0; i < LRG_PT_MAX_PARAMS && node->def->params[i].name != NULL; i++)
	{
		if (node->params[i].text != NULL)
			put (params, node->def->params[i].name, lrg_data_yaml_string (node->params[i].text));
		else if (node->params[i].numbers.n > 0)
			put (params, node->def->params[i].name,
			     numbers_to_yaml (node->params[i].numbers.v, node->params[i].numbers.n));
		else if (node->def->params[i].kind == PARAM_STOPS && node->ramp != NULL)
		{
			g_autoptr(YamlSequence) stops = yaml_sequence_new ();
			guint s;

			for (s = 0; s < node->ramp->n; s++)
			{
				g_autoptr(YamlMapping) stop = yaml_mapping_new ();
				g_autoptr(YamlNode) item = NULL;

				put (stop, "at", lrg_data_yaml_float (node->ramp->position[s]));
				put (stop, "color", numbers_to_yaml (node->ramp->color[s],
				                                     node->ramp->color[s][3] == 1.0f ? 3 : 4));
				item = yaml_node_new_mapping (stop);
				yaml_sequence_add_element (stops, item);
			}
			put (params, node->def->params[i].name, yaml_node_new_sequence (stops));
		}
	}
	if (yaml_mapping_get_size (params) > 0)
		put (map, "params", yaml_node_new_mapping (params));
	for (i = 0; i < LRG_PT_MAX_IN && node->def->inputs[i].name != NULL; i++)
		if (node->inputs[i].n > 0)
			put (inputs, node->def->inputs[i].name, numbers_to_yaml (node->inputs[i].v, node->inputs[i].n));
	if (yaml_mapping_get_size (inputs) > 0)
		put (map, "inputs", yaml_node_new_mapping (inputs));
	return yaml_node_new_mapping (map);
}

static YamlNode *
texture_to_yaml (LrgProceduralTexture *self)
{
	g_autoptr(YamlMapping) root = yaml_mapping_new ();
	g_autoptr(YamlSequence) nodes = yaml_sequence_new ();
	g_autoptr(YamlSequence) links = yaml_sequence_new ();
	guint i;
	guint k;

	put (root, "version", lrg_data_yaml_int (1));
	put (root, "name", lrg_data_yaml_string (self->name));
	if (self->seed != 0)
		put (root, "seed", lrg_data_yaml_int (self->seed));
	put (root, "height_scale", lrg_data_yaml_float (self->height_scale));
	if (self->plane_size != 1.0f)
		put (root, "plane_size", lrg_data_yaml_float (self->plane_size));
	if (self->tileable)
		put (root, "tileable", lrg_data_yaml_boolean (TRUE));
	if (self->samples != 1)
		put (root, "samples", lrg_data_yaml_int (self->samples));
	for (i = 0; i < self->nodes->len; i++)
	{
		const Node *node = g_ptr_array_index (self->nodes, i);
		g_autoptr(YamlNode) item = node_to_yaml (node);

		yaml_sequence_add_element (nodes, item);
		for (k = 0; k < LRG_PT_MAX_IN; k++)
		{
			g_autoptr(YamlMapping) link = NULL;
			g_autoptr(YamlNode) value = NULL;
			g_autofree gchar *from = NULL;
			g_autofree gchar *to = NULL;
			Node *source;

			source = find_node (self, node->link_node[k]);
			if (source == NULL)
				continue;
			from = g_strdup_printf ("%s.%s", source->id, source->def->outputs[node->link_out[k]].name);
			to = g_strdup_printf ("%s.%s", node->id, node->def->inputs[k].name);
			link = yaml_mapping_new ();
			put (link, "from", lrg_data_yaml_string (from));
			put (link, "to", lrg_data_yaml_string (to));
			value = yaml_node_new_mapping (link);
			yaml_sequence_add_element (links, value);
		}
	}
	if (yaml_sequence_get_length (nodes) > 0)
		put (root, "nodes", yaml_node_new_sequence (nodes));
	if (yaml_sequence_get_length (links) > 0)
		put (root, "links", yaml_node_new_sequence (links));
	if (self->extra != NULL)
		for (i = 0; i < yaml_mapping_get_size (self->extra); i++)
			yaml_mapping_set_member (root, yaml_mapping_get_key (self->extra, i),
			                         yaml_mapping_get_value (self->extra, i));
	return yaml_node_new_mapping (root);
}

gchar *
lrg_procedural_texture_to_data (LrgProceduralTexture *self)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	root = texture_to_yaml (self);
	return lrg_data_yaml_to_data (root, NULL, NULL);
}

gboolean
lrg_procedural_texture_save_to_file (LrgProceduralTexture  *self,
                                     const gchar           *path,
                                     GError               **error)
{
	g_autoptr(YamlNode) root = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = texture_to_yaml (self);
	if (lrg_data_yaml_to_file (root, path, &local))
		return TRUE;
	g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO, "%s: %s", path,
	             local != NULL ? local->message : "cannot be written");
	return FALSE;
}

LrgProceduralTexture *
lrg_procedural_texture_new_preset (LrgProceduralPreset preset)
{
	const gchar *data = _lrg_procedural_preset_get_data (preset);
	g_autoptr(GError) error = NULL;
	LrgProceduralTexture *self;

	g_return_val_if_fail (data != NULL, NULL);

	self = lrg_procedural_texture_new_from_data (data, -1, &error);
	if (self == NULL)
		g_error ("built-in procedural texture %d: %s", (gint) preset, error->message);
	return self;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

const gchar *
lrg_procedural_texture_get_name (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);

	return self->name;
}

void
lrg_procedural_texture_set_name (LrgProceduralTexture *self,
                                 const gchar          *name)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));

	if (g_set_str (&self->name, name != NULL ? name : "untitled"))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_NAME]);
}

guint
lrg_procedural_texture_get_seed (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), 0);

	return self->seed;
}

void
lrg_procedural_texture_set_seed (LrgProceduralTexture *self,
                                 guint                 seed)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));

	if (self->seed == seed)
		return;
	self->seed = seed;
	changed (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SEED]);
}

gfloat
lrg_procedural_texture_get_height_scale (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), 0.0f);

	return self->height_scale;
}

void
lrg_procedural_texture_set_height_scale (LrgProceduralTexture *self,
                                         gfloat                height_scale)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));
	g_return_if_fail (isfinite (height_scale));

	if (self->height_scale == height_scale)
		return;
	self->height_scale = height_scale;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HEIGHT_SCALE]);
}

gfloat
lrg_procedural_texture_get_plane_size (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), 0.0f);

	return self->plane_size;
}

void
lrg_procedural_texture_set_plane_size (LrgProceduralTexture *self,
                                       gfloat                plane_size)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));
	g_return_if_fail (isfinite (plane_size) && plane_size > 0.0f);

	if (self->plane_size == plane_size)
		return;
	self->plane_size = plane_size;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PLANE_SIZE]);
}

gboolean
lrg_procedural_texture_get_tileable (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);

	return self->tileable;
}

void
lrg_procedural_texture_set_tileable (LrgProceduralTexture *self,
                                     gboolean              tileable)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));

	tileable = !!tileable;
	if (self->tileable == tileable)
		return;
	self->tileable = tileable;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TILEABLE]);
}

guint
lrg_procedural_texture_get_samples (LrgProceduralTexture *self)
{
	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), 1);

	return self->samples;
}

void
lrg_procedural_texture_set_samples (LrgProceduralTexture *self,
                                    guint                 samples)
{
	g_return_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self));

	samples = CLAMP (samples, 1, 8);
	if (self->samples == samples)
		return;
	self->samples = samples;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SAMPLES]);
}

static void
lrg_procedural_texture_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgProceduralTexture *self = LRG_PROCEDURAL_TEXTURE (object);

	switch (prop_id)
	{
	case PROP_NAME:
		g_value_set_string (value, self->name);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_HEIGHT_SCALE:
		g_value_set_float (value, self->height_scale);
		break;
	case PROP_PLANE_SIZE:
		g_value_set_float (value, self->plane_size);
		break;
	case PROP_TILEABLE:
		g_value_set_boolean (value, self->tileable);
		break;
	case PROP_SAMPLES:
		g_value_set_uint (value, self->samples);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_procedural_texture_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgProceduralTexture *self = LRG_PROCEDURAL_TEXTURE (object);

	switch (prop_id)
	{
	case PROP_NAME:
		lrg_procedural_texture_set_name (self, g_value_get_string (value));
		break;
	case PROP_SEED:
		lrg_procedural_texture_set_seed (self, g_value_get_uint (value));
		break;
	case PROP_HEIGHT_SCALE:
		lrg_procedural_texture_set_height_scale (self, g_value_get_float (value));
		break;
	case PROP_PLANE_SIZE:
		lrg_procedural_texture_set_plane_size (self, g_value_get_float (value));
		break;
	case PROP_TILEABLE:
		lrg_procedural_texture_set_tileable (self, g_value_get_boolean (value));
		break;
	case PROP_SAMPLES:
		lrg_procedural_texture_set_samples (self, g_value_get_uint (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_procedural_texture_finalize (GObject *object)
{
	LrgProceduralTexture *self = LRG_PROCEDURAL_TEXTURE (object);

	changed (self);
	g_ptr_array_unref (self->nodes);
	g_clear_pointer (&self->extra, yaml_mapping_unref);
	g_free (self->name);
	g_mutex_clear (&self->lock);

	G_OBJECT_CLASS (lrg_procedural_texture_parent_class)->finalize (object);
}

static void
lrg_procedural_texture_class_init (LrgProceduralTextureClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_procedural_texture_get_property;
	object_class->set_property = lrg_procedural_texture_set_property;
	object_class->finalize = lrg_procedural_texture_finalize;

	/**
	 * LrgProceduralTexture:name:
	 *
	 * The name, also the start of the file names of its maps.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NAME] = g_param_spec_string ("name", "Name", "Name of the texture", "untitled", flags);
	/**
	 * LrgProceduralTexture:seed:
	 *
	 * Mixed into the seed of every node.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", "Seed", "Seed mixed into every node",
	                                           0, G_MAXUINT32, 0, flags);
	/**
	 * LrgProceduralTexture:height-scale:
	 *
	 * The distance a height of 1 stands for.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HEIGHT_SCALE] = g_param_spec_float ("height-scale", "Height scale",
	                                                    "Distance of a height of 1",
	                                                    -G_MAXFLOAT, G_MAXFLOAT, 0.01f, flags);
	/**
	 * LrgProceduralTexture:plane-size:
	 *
	 * Edge length of the square an image covers.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PLANE_SIZE] = g_param_spec_float ("plane-size", "Plane size",
	                                                  "Edge length of the square an image covers",
	                                                  G_MINFLOAT, G_MAXFLOAT, 1.0f, flags);
	/**
	 * LrgProceduralTexture:tileable:
	 *
	 * Whether images repeat without a seam.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TILEABLE] = g_param_spec_boolean ("tileable", "Tileable",
	                                                  "Whether images repeat without a seam", FALSE, flags);
	/**
	 * LrgProceduralTexture:samples:
	 *
	 * Samples per pixel along each axis of an image.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SAMPLES] = g_param_spec_uint ("samples", "Samples",
	                                              "Samples per pixel along each axis", 1, 8, 1, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_procedural_texture_init (LrgProceduralTexture *self)
{
	self->name = g_strdup ("untitled");
	self->height_scale = 0.01f;
	self->plane_size = 1.0f;
	self->samples = 1;
	self->nodes = g_ptr_array_new_with_free_func (node_free);
	g_mutex_init (&self->lock);
}

LrgProceduralTexture *
lrg_procedural_texture_new (void)
{
	return (LrgProceduralTexture *) g_object_new (LRG_TYPE_PROCEDURAL_TEXTURE, NULL);
}
