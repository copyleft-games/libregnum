/* lrg-procedural-texture-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgProceduralTexture share: the node table, the
 * compiled program and its evaluator.  Not installed.
 *
 * lrg-procedural-texture.c       node table, graph, YAML, compiler
 * lrg-procedural-texture-eval.c  the node kernels
 * lrg-procedural-texture-bake.c  images, materials, meshes
 * lrg-procedural-presets.c       the built-in graphs
 */

#pragma once

#include "lrg-procedural-texture.h"

G_BEGIN_DECLS

#define LRG_PT_MAX_IN     (10)
#define LRG_PT_MAX_OUT    (7)
#define LRG_PT_MAX_PARAMS (7)

typedef enum
{
	/* inputs */
	LRG_PT_UV, LRG_PT_POSITION, LRG_PT_NORMAL, LRG_PT_VIEW_DIR, LRG_PT_TIME,
	LRG_PT_VERTEX_COLOR, LRG_PT_PARAMETER, LRG_PT_CONSTANT,
	LRG_PT_LAYER, LRG_PT_CURVATURE, LRG_PT_RANDOM,
	/* maths */
	LRG_PT_ADD, LRG_PT_SUB, LRG_PT_MUL, LRG_PT_DIV, LRG_PT_LERP, LRG_PT_DOT,
	LRG_PT_CROSS, LRG_PT_NORMALIZE, LRG_PT_POW, LRG_PT_CLAMP, LRG_PT_SATURATE,
	LRG_PT_ONE_MINUS, LRG_PT_FRESNEL, LRG_PT_STEP, LRG_PT_SMOOTHSTEP,
	LRG_PT_SIN, LRG_PT_COS, LRG_PT_ABS, LRG_PT_FRACT, LRG_PT_FLOOR,
	LRG_PT_MIN, LRG_PT_MAX, LRG_PT_SPLIT, LRG_PT_COMBINE, LRG_PT_SWIZZLE,
	LRG_PT_REMAP, LRG_PT_TRANSFORM,
	/* colour */
	LRG_PT_RAMP, LRG_PT_BLEND, LRG_PT_HSV_ADJUST, LRG_PT_TO_LINEAR, LRG_PT_TO_DISPLAY,
	/* procedural */
	LRG_PT_NOISE, LRG_PT_NOISE_VALUE, LRG_PT_NOISE_SIMPLEX, LRG_PT_FBM,
	LRG_PT_RIDGED, LRG_PT_CELLULAR, LRG_PT_WARP, LRG_PT_GRADIENT, LRG_PT_CHECKER,
	LRG_PT_STRIPES, LRG_PT_BRICKS, LRG_PT_WEAVE, LRG_PT_WOOD, LRG_PT_MARBLE,
	/* outputs */
	LRG_PT_PBR_OUTPUT, LRG_PT_UNLIT_OUTPUT
} LrgPtOp;

/* the inputs of pbr_output, by index */
enum
{
	LRG_PT_OUT_ALBEDO, LRG_PT_OUT_NORMAL, LRG_PT_OUT_METALLIC, LRG_PT_OUT_ROUGHNESS,
	LRG_PT_OUT_AO, LRG_PT_OUT_EMISSION, LRG_PT_OUT_ALPHA, LRG_PT_OUT_ALPHA_CLIP,
	LRG_PT_OUT_HEIGHT
};

/* what an unlinked input reads */
typedef enum
{
	LRG_PT_SRC_CONSTANT,
	LRG_PT_SRC_REGISTER,
	LRG_PT_SRC_UV,
	LRG_PT_SRC_POSITION,
	LRG_PT_SRC_NORMAL,
	LRG_PT_SRC_VIEW
} LrgPtSource;

/*
 * A value and how much each component changes across one pixel (0: the
 * footprint is unknown, or the component is constant).
 */
typedef struct
{
	gfloat v[4];
	gfloat d[4];
} LrgPtReg;

typedef struct
{
	guint8 source;     /* LrgPtSource */
	guint8 offset;     /* first component of the register */
	guint8 src_width;  /* components there; 1 splats */
	guint8 width;      /* components the node reads */
	guint  reg;
	gfloat k[4];
} LrgPtInput;

typedef struct
{
	guint  n;
	guint  interpolation;                                  /* 0 linear, 1 smooth, 2 constant */
	gfloat position[LRG_PROCEDURAL_TEXTURE_MAX_STOPS];
	gfloat color[LRG_PROCEDURAL_TEXTURE_MAX_STOPS][4];
	gfloat integral[LRG_PROCEDURAL_TEXTURE_MAX_STOPS][4];  /* from the first stop to this one */
} LrgPtRamp;

typedef struct
{
	LrgPtOp     op;
	guint       width;       /* of the dynamic ports */
	guint       n_in;
	LrgPtInput  in[LRG_PT_MAX_IN];
	gfloat      p[LRG_PT_MAX_PARAMS];  /* first number of each parameter, or the index of its choice */
	gfloat      value[4];    /* parameter, constant */
	guint32     seed;
	GQuark      layer;
	guint8      swizzle[4];
	LrgPtRamp  *ramp;
	gboolean    for_height;  /* the height depends on it */
} LrgPtInst;

/* an immutable compiled graph; instruction i writes register i */
typedef struct
{
	guint      n;
	LrgPtInst *inst;         /* the output node is the last one */
	gboolean   uses_curvature;
	gboolean   uses_height;
	gboolean   uses_normal;
	gboolean   uses_emission;
	GPtrArray *layers;       /* names */
} LrgPtProgram;

/* the compiled graph, or %NULL with @error */
const LrgPtProgram * _lrg_procedural_texture_get_program (LrgProceduralTexture  *self,
                                                          GError               **error);

void   _lrg_pt_program_evaluate (const LrgPtProgram       *program,
                                 const LrgProceduralPoint *point,
                                 LrgProceduralSample      *out);
gfloat _lrg_pt_program_height   (const LrgPtProgram       *program,
                                 const LrgProceduralPoint *point);
void   _lrg_pt_ramp_prepare     (LrgPtRamp                *ramp);

/* the YAML of a preset */
const gchar * _lrg_procedural_preset_get_data (LrgProceduralPreset preset);

G_END_DECLS
