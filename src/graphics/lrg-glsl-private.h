/* lrg-glsl-private.h - the GLSL dialect of the built-in shaders
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every shader the engine compiles from source starts with
 * LRG_GLSL_HEADER instead of a literal "#version" line, so one source
 * serves both GL flavours raylib can run on:
 *
 *   desktop (OpenGL 3.3)  "#version 330"
 *   Android (OpenGL ES 3) "#version 300 es" plus default precisions; ES
 *                         fragment shaders have no default float
 *                         precision, and samplers other than sampler2D
 *                         and samplerCube have none in either stage
 *
 * GLSL ES 3.00 is GLSL 3.30 minus a few conveniences, so the shaders are
 * written in the common subset: no implicit int-to-float conversions,
 * no double, no geometry stages.  Where a shader must differ, it tests
 * the GL_ES macro every ES compiler predefines.  The rules are in
 * docs/guides/rendering-pipeline.org, "ES compatibility", and
 * docs/modules/graphics/shaders.org.
 *
 * The two header texts are defined here once.  LRG_GLSL_HEADER picks
 * the build's own (the shader literals and build-aux/check-glsl.sh
 * see it), and the public lrg_glsl_get_header() returns one of the
 * same two strings at run time.  Every built-in shader is loaded
 * through lrg_glsl_load_shader() or lrg_glsl_shader_new_from_memory(),
 * which pass both stages through lrg_glsl_prepare_source(): the
 * literal's own "#version" line is replaced by the run-time header, so
 * lrg_glsl_set_dialect() reaches the built-ins too.
 *
 * LRG_GLSL_ES forces the ES header on desktop at compile time (the
 * shader tests use it to validate the ES text without a phone).
 *
 * Internal header; not installed.
 */

#pragma once

#include <glib.h>
#include <raylib.h>

#include "lrg-glsl.h"

/* the desktop header: GLSL 3.30 */
#define LRG_GLSL_HEADER_DESKTOP "#version 330\n"
#define LRG_GLSL_HEADER_DESKTOP_LINES (1)

/* the OpenGL ES 3 header: GLSL ES 3.00 and every default precision the
 * shaders rely on */
#define LRG_GLSL_HEADER_ES \
	"#version 300 es\n" \
	"precision highp float;\n" \
	"precision highp int;\n" \
	"precision highp sampler2D;\n" \
	"precision highp samplerCube;\n" \
	"precision highp sampler3D;\n" \
	"precision highp sampler2DShadow;\n" \
	"precision highp sampler2DArray;\n"
#define LRG_GLSL_HEADER_ES_LINES (8)

#if defined(LRG_PLATFORM_ANDROID) || defined(LRG_GLSL_ES)

#define LRG_GLSL_HEADER LRG_GLSL_HEADER_ES
/* how many lines LRG_GLSL_HEADER is (compile errors map back past it) */
#define LRG_GLSL_HEADER_LINES LRG_GLSL_HEADER_ES_LINES
/* the dialect a build uses until lrg_glsl_set_dialect() says otherwise */
#define LRG_GLSL_BUILD_IS_ES (1)

#else

#define LRG_GLSL_HEADER LRG_GLSL_HEADER_DESKTOP
#define LRG_GLSL_HEADER_LINES LRG_GLSL_HEADER_DESKTOP_LINES
#define LRG_GLSL_BUILD_IS_ES (0)

#endif

/* The depth that stands for texel @p of an image of @size, drawn from a
 * larger depth buffer.  The middle of such a texel is where four depths
 * meet when the image has half the resolution: texture() takes any of them
 * there, another one on another card and in another pass.  A pass that
 * marches to a surface and the one that weighs its result by the depth of
 * that surface have to mean the same one, so both ask here. */
#define LRG_GLSL_COARSE_DEPTH \
	"float lrg_coarse_depth(sampler2D map, ivec2 p, ivec2 size) {\n" \
	"    ivec2 full = textureSize(map, 0);\n" \
	"    return texelFetch(map, clamp((2 * p + 1) * full / (2 * size), ivec2(0), full - 1), 0).r;\n" \
	"}\n"

/* The same for passes that read with texture(): lrg_coarse_texel() is the
 * texel of an image of @full that stands for texel @p of one of @size (as
 * lrg_coarse_depth() has it, but not clamped), and lrg_coarse_shift() what to
 * add to the middle of @p, in uv, to get to the middle of that one.  There
 * every card reads the same texel, of the depths and of the normals.  The
 * numerator is a whole number, so with equal sizes the shift is exactly 0
 * and nothing changes. */
#define LRG_GLSL_COARSE_SHIFT \
	"ivec2 lrg_coarse_texel(ivec2 p, ivec2 size, ivec2 full) {\n" \
	"    return ((2 * p + 1) * full + 128 * size) / (2 * size) - 64;\n"  /* rounds down for p > -64 too */ \
	"}\n" \
	"vec2 lrg_coarse_shift(ivec2 p, ivec2 size, ivec2 full) {\n" \
	"    ivec2 t = lrg_coarse_texel(p, size, full);\n" \
	"    return vec2((2 * t + 1) * size - (2 * p + 1) * full) / vec2(2 * size * full);\n" \
	"}\n"

/*
 * lrg_glsl_load_shader:
 * @vs: (nullable): vertex stage text, or NULL for raylib's default
 * @fs: (nullable): fragment stage text, or NULL for raylib's default
 *
 * LoadShaderFromMemory() with both stages passed through
 * lrg_glsl_prepare_source() first: the raylib Shader of a built-in.
 * Failure behaves like LoadShaderFromMemory() (raylib logs it and
 * returns its default shader or an id of 0).
 *
 * Returns: the raylib shader
 */
G_GNUC_INTERNAL
Shader
lrg_glsl_load_shader (const gchar *vs,
                      const gchar *fs);
