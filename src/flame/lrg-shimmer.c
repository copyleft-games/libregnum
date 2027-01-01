/* lrg-shimmer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A ray turns towards denser air: by the gradient of the refractive index across it, summed up
 * along its way.  That goes into an image of angles at half the resolution; then the picture is
 * read a little beside each place.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-flame-private.h"
#include "lrg-shimmer-private.h"
#include "../air/lrg-air-smoke-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-glsl-private.h"
#include "../lighting/lrg-environment.h"

#define DEPTH_UNIT   1
#define MARGIN      64          /* pixels round what bends from which it may take the picture: it bends by a few */
#define GAS_UNIT     2
#define TEXTURE_3D   0x806F
#define MOST_COLUMNS 24
#define LASTS        30u      /* pictures */

typedef struct
{
	ShimmerColumn column;
	guint         left;       /* pictures until it is forgotten */
} Given;

struct _LrgShimmer
{
	void (*BindTexture) (guint target, guint id);
	void (*ActiveTexture) (guint unit);
	gboolean ready;
	gboolean broken;
	Shader   flame;
	Shader   column;
	Shader   apply;
	guint    bend, bend_fbo;
	guint    copy, copy_fbo;
	gint     width, height;     /* of the picture */
	gint     part;              /* and its pixels, each way, for one of the bending */
};

static GQuark
given_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-shimmer-given");
	return quark;
}

void
_lrg_shimmer_give (LrgWorld3D          *world,
                   gconstpointer        key,
                   const ShimmerColumn *column)
{
	GHashTable *all = g_object_get_qdata (G_OBJECT (world), given_quark ());
	Given      *one;

	if (!(column->kelvin > 5.0f) || !(column->radius > 0.0f) || !(column->strength > 0.0f) || !isfinite (column->at[0] + column->at[1] + column->at[2]))
		return;
	if (all == NULL)
	{
		all = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
		g_object_set_qdata_full (G_OBJECT (world), given_quark (), all, (GDestroyNotify) g_hash_table_unref);
	}
	one = g_hash_table_lookup (all, key);
	if (one == NULL)
	{
		one = g_new0 (Given, 1);
		g_hash_table_insert (all, (gpointer) key, one);
	}
	one->column = *column;
	one->left = LASTS;
}

gboolean
_lrg_shimmer_is_seen (LrgWorld3D *world)
{
	GHashTable    *all = g_object_get_qdata (G_OBJECT (world), given_quark ());
	GHashTableIter iter;
	gpointer       value;

	if (all == NULL)
		return FALSE;
	g_hash_table_iter_init (&iter, all);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (--((Given *) value)->left == 0)
			g_hash_table_iter_remove (&iter);
	return g_hash_table_size (all) > 0;
}

/* ==========================================================================
 * Programs
 * ========================================================================== */

static const gchar *vertex_source =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"out vec2 fragUv;\n"
	"void main() {\n"
	"    fragUv = vertexPosition.xy;\n"
	"    gl_Position = vec4(vertexPosition.xy * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

#define COMMON \
	"in vec2 fragUv;\n" \
	"out vec4 finalColor;\n" \
	"uniform sampler2D depthMap;\n" \
	"uniform mat4 invViewProj;\n" \
	"uniform vec3 eye;\n" \
	"uniform vec3 toRight;\n" \
	"uniform vec3 toUp;\n" \
	"uniform vec3 boxMin;\n" \
	"uniform vec3 boxSize;\n" \
	"uniform vec2 halfSize;\n" \
	"uniform float time;\n" \
	"uniform float strength;\n" \
	"vec3 world(vec2 uv, float depth) {\n" \
	"    vec4 w = invViewProj * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n" \
	"    return w.xyz / w.w;\n" \
	"}\n" \
	LRG_GLSL_COARSE_DEPTH \
	"bool ray(out vec3 rd, out float from, out float to) {\n" \
	"    vec3 end = world(fragUv, lrg_coarse_depth(depthMap, ivec2(gl_FragCoord.xy), ivec2(halfSize)));\n" \
	"    rd = end - eye;\n" \
	"    float len = length(rd);\n" \
	"    rd /= max(len, 1e-6);\n" \
	"    vec3 inv = 1.0 / (rd + vec3(equal(rd, vec3(0.0))) * 1e-6);\n" \
	"    vec3 a = (boxMin - eye) * inv, b = (boxMin + boxSize - eye) * inv, lo = min(a, b), hi = max(a, b);\n" \
	"    from = max(max(lo.x, lo.y), max(lo.z, 0.0));\n" \
	"    to = min(min(hi.x, hi.y), min(hi.z, len));\n" \
	"    return to > from;\n" \
	"}\n"

/* The gas of a flame: its density is there cell by cell, and what is finer rises with it. */
static const gchar *flame_source =
	LRG_GLSL_HEADER
	"precision highp sampler3D;\n"
	COMMON
	"uniform sampler3D gasMap;\n"
	"uniform float cell;\n"
	"uniform int steps;\n"
	"float dense(vec3 p) {\n"
	"    vec3 q = (p - vec3(0.0, time * 1.8, 0.0)) / cell;\n"
	"    vec3 off = vec3(sin(q.y * 0.9 + 1.3 * sin(q.z * 0.7)), sin(q.x * 0.8 + q.z * 0.5), sin(q.y * 0.7 - 1.1 * sin(q.x * 0.8))) * 0.6;\n"
	"    return clamp(texture(gasMap, (p + off * cell - boxMin) / boxSize).x, 0.11, 1.1);\n"
	"}\n"
	"void main() {\n"
	"    vec3 rd;\n"
	"    float from, to;\n"
	"    finalColor = vec4(0.0);\n"
	"    if (!ray(rd, from, to)) return;\n"
	"    float dt = (to - from) / float(steps), e = 0.8 * cell;\n"
	"    vec2 sum = vec2(0.0);\n"
	"    for (int i = 0; i < steps; i++) {\n"
	"        vec3 p = eye + rd * (from + (float(i) + 0.5) * dt);\n"
	/* with few steps: where the air is as it is all round nothing bends */
	"        if (steps < 28 && texture(gasMap, (p - boxMin) / boxSize).x > 0.99) continue;\n"
	"        sum += vec2(dense(p + toRight * e) - dense(p - toRight * e), dense(p + toUp * e) - dense(p - toUp * e));\n"
	"    }\n"
	"    finalColor = vec4(sum * strength * dt / (2.0 * e), 0.0, 1.0);\n"
	"}\n";

/* Air over something hot: a sheet of it that gets wider and cooler as it rises, torn by
 * waves that go up with it and lean with the wind. */
static const gchar *column_source =
	LRG_GLSL_HEADER
	COMMON
	"uniform vec3 at;\n"
	"uniform vec3 along;\n"
	"uniform vec3 wind;\n"
	"uniform float radius;\n"
	"uniform float warm;\n"       /* K at the surface */
	"uniform float rises;\n"      /* m/s */
	"float dense(vec3 p) {\n"
	"    float up = max(p.y - at.y, 0.0);\n"
	"    vec3 q = p - at - vec3(wind.x, 0.0, wind.z) * (up / rises);\n"
	"    float l = dot(along, along);\n"
	"    q -= along * (l > 0.0 ? clamp(dot(q, along) / l, -1.0, 1.0) : 0.0);\n"
	"    float w = radius + 0.12 * up;\n"
	"    float t = up / rises, s = 1.0 / w;\n"
	"    vec3 k = vec3(p.x * s * 1.1, (p.y - rises * time) * s * 0.8, p.z * s * 1.1);\n"
	/* it sways as a whole, and has folds */
	"    float away = length(q.xz + 0.35 * w * vec2(sin(k.y + 2.0 * sin(p.z * s * 0.5)), sin(k.y * 0.8 + 1.7 + p.x * s * 0.6))) / w;\n"
	"    float folds = 0.6 + 0.4 * sin(2.3 * k.x + 1.9 * sin(1.7 * k.y)) * sin(2.1 * k.z + 1.6 * sin(1.3 * k.y + 0.7));\n"
	/* and finer ones in those: most of the bending is by them */
	"    folds *= 0.75 + 0.25 * sin(6.1 * k.x + 2.3 * sin(4.3 * k.y + 1.1)) * sin(5.7 * k.z + 2.1 * sin(3.9 * k.y)) + 0.22 * sin(9.7 * k.y + 3.0 * sin(5.3 * k.x + 4.9 * k.z));\n"
	"    float over = warm * (radius / w) * exp(-1.4 * away * away) * folds * step(at.y - radius, p.y);\n"
	"    return 293.15 / (293.15 + over);\n"
	"}\n"
	"void main() {\n"
	"    vec3 rd;\n"
	"    float from, to;\n"
	"    finalColor = vec4(0.0);\n"
	"    if (!ray(rd, from, to)) return;\n"
	"    float dt = (to - from) / 32.0;\n"
	"    vec2 sum = vec2(0.0);\n"
	"    for (int i = 0; i < 32; i++) {\n"
	"        vec3 p = eye + rd * (from + (float(i) + 0.5) * dt);\n"
	"        float e = 0.04 * (radius + 0.12 * max(p.y - at.y, 0.0));\n"
	"        sum += vec2(dense(p + toRight * e) - dense(p - toRight * e), dense(p + toUp * e) - dense(p - toUp * e)) / (2.0 * e);\n"
	"    }\n"
	"    finalColor = vec4(sum * strength * dt, 0.0, 1.0);\n"
	"}\n";

/* Angles into places: what is nearer than the place itself is not drawn over it. */
static const gchar *apply_source =
	LRG_GLSL_HEADER
	"in vec2 fragUv;\n"
	"out vec4 finalColor;\n"
	"uniform sampler2D depthMap;\n"
	"uniform sampler2D bendMap;\n"
	"uniform sampler2D copyMap;\n"
	"uniform vec2 scale;\n"
	"uniform mat4 invViewProj;\n"
	"uniform vec3 eye;\n"
	"float dist(vec2 uv) {\n"
	"    vec4 w = invViewProj * vec4(uv * 2.0 - 1.0, texture(depthMap, uv).r * 2.0 - 1.0, 1.0);\n"
	"    return length(w.xyz / w.w - eye);\n"
	"}\n"
	"void main() {\n"
	"    vec2 by = texture(bendMap, fragUv).xy * scale;\n"
	"    if (dot(by, by) < 1e-9) discard;\n"
	"    vec2 uv = clamp(fragUv + by, vec2(0.0), vec2(1.0));\n"
	"    if (dist(uv) < 0.75 * dist(fragUv)) discard;\n"
	"    finalColor = texture(copyMap, uv);\n"
	"}\n";

LrgShimmer *
_lrg_shimmer_new (void)
{
	return g_new0 (LrgShimmer, 1);
}

static void
drop_images (LrgShimmer *self)
{
	if (self->bend_fbo != 0)
		rlUnloadFramebuffer (self->bend_fbo);
	if (self->copy_fbo != 0)
		rlUnloadFramebuffer (self->copy_fbo);
	if (self->bend != 0)
		rlUnloadTexture (self->bend);
	if (self->copy != 0)
		rlUnloadTexture (self->copy);
	self->bend_fbo = self->copy_fbo = self->bend = self->copy = 0;
}

void
_lrg_shimmer_free (LrgShimmer *self)
{
	Shader *shaders[3];
	guint   i;

	if (self == NULL)
		return;
	shaders[0] = &self->flame;
	shaders[1] = &self->column;
	shaders[2] = &self->apply;
	if (IsWindowReady ())
	{
		drop_images (self);
		for (i = 0; self->ready && i < 3; i++)
			UnloadShader (*shaders[i]);
	}
	else
		for (i = 0; self->ready && i < 3; i++)
			MemFree (shaders[i]->locs);
	g_free (self);
}

static guint
make_image (gint   width,
            gint   height,
            guint *out_fbo)
{
	guint texture = rlLoadTexture (NULL, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);

	rlTextureParameters (texture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
	rlTextureParameters (texture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
	rlTextureParameters (texture, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (texture, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	*out_fbo = rlLoadFramebuffer ();
	rlFramebufferAttach (*out_fbo, texture, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	return texture;
}

/* Things with warm air over them, besides flames */
static guint
count_given (LrgWorld3D *world)
{
	GHashTable *all = g_object_get_qdata (G_OBJECT (world), given_quark ());

	return all != NULL ? g_hash_table_size (all) : 0u;
}

static gboolean
prepare (LrgShimmer *self,
         gint        width,
         gint        height,
         gint        part,
         GError    **error)
{
	if (!self->broken && !self->ready)
	{
		self->BindTexture = (void (*) (guint, guint)) rlGetProcAddress ("glBindTexture");
		self->ActiveTexture = (void (*) (guint)) rlGetProcAddress ("glActiveTexture");
		self->flame = lrg_glsl_load_shader (vertex_source, flame_source);
		self->column = lrg_glsl_load_shader (vertex_source, column_source);
		self->apply = lrg_glsl_load_shader (vertex_source, apply_source);
		self->broken = self->BindTexture == NULL || self->ActiveTexture == NULL || self->flame.id == 0 || self->flame.id == rlGetShaderIdDefault () || self->column.id == 0
		               || self->column.id == rlGetShaderIdDefault () || self->apply.id == 0 || self->apply.id == rlGetShaderIdDefault ();
		if (self->broken)
		{
			UnloadShader (self->flame);
			UnloadShader (self->column);
			UnloadShader (self->apply);
		}
		self->ready = !self->broken;
	}
	if (self->broken)
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "The shaders of shimmering air did not compile");
		return FALSE;
	}
	if (self->copy == 0 || self->width != width || self->height != height || self->part != part)
	{
		drop_images (self);
		self->bend = make_image (MAX (width / part, 1), MAX (height / part, 1), &self->bend_fbo);
		self->copy = make_image (width, height, &self->copy_fbo);
		self->width = width;
		self->height = height;
		self->part = part;
	}
	return TRUE;
}

static void
draw_quad (void)
{
	rlBegin (RL_QUADS);
	rlColor4ub (255, 255, 255, 255);
	rlVertex3f (0.0f, 0.0f, 0.0f);
	rlVertex3f (1.0f, 0.0f, 0.0f);
	rlVertex3f (1.0f, 1.0f, 0.0f);
	rlVertex3f (0.0f, 1.0f, 0.0f);
	rlEnd ();
	rlDrawRenderBatchActive ();
}

static void
set (Shader        shader,
     const gchar  *name,
     const gfloat *v,
     gint          type)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), v, type);
}

static void
set_unit (Shader       shader,
          const gchar *name,
          gint         unit)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), &unit, SHADER_UNIFORM_INT);
}

/* What both programs that sum up ask for */
static void
set_view (Shader        shader,
          Matrix        inverse,
          const gfloat *back,
          const gfloat *half,
          gfloat        time)
{
	set_unit (shader, "depthMap", DEPTH_UNIT);
	SetShaderValueMatrix (shader, GetShaderLocation (shader, "invViewProj"), inverse);
	set (shader, "eye", back + 12, SHADER_UNIFORM_VEC3);
	set (shader, "toRight", back, SHADER_UNIFORM_VEC3);
	set (shader, "toUp", back + 4, SHADER_UNIFORM_VEC3);
	set (shader, "halfSize", half, SHADER_UNIFORM_VEC2);
	set (shader, "time", &time, SHADER_UNIFORM_FLOAT);
}

static void
add_columns (LrgShimmer    *self,
             LrgWorld3D    *world,
             const gdouble *origin)
{
	GHashTable    *all = g_object_get_qdata (G_OBJECT (world), given_quark ());
	GHashTableIter iter;
	gpointer       value;
	guint          n = 0, k;

	if (all == NULL)
		return;
	g_hash_table_iter_init (&iter, all);
	while (g_hash_table_iter_next (&iter, NULL, &value) && n < MOST_COLUMNS)
	{
		const ShimmerColumn *one = &((const Given *) value)->column;
		const gfloat         strength = one->strength * SHIMMER_AIR;
		/* a warm sheet of that width pulls itself up: Froude, sqrt (g dT/T w), and slower by half
		 * by the air it takes along (a guess) */
		const gfloat rises = MAX (0.15f, 0.9f * sqrtf (9.81f * one->kelvin / 293.0f * 2.0f * one->radius));
		/* as high as it is warm enough to be seen */
		const gfloat high = CLAMP (one->radius * one->kelvin / 12.0f, 3.0f * one->radius, 40.0f * one->radius);
		const gfloat wide = one->radius + 0.25f * high;
		gfloat       at[3], low[3], size[3];

		for (k = 0; k < 3; k++)
		{
			const gfloat drift = k == 1 ? 0.0f : one->wind[k] * high / rises;

			at[k] = one->at[k] - (gfloat) origin[k];
			low[k] = at[k] - fabsf (one->along[k]) - (k == 1 ? one->radius : wide) + MIN (drift, 0.0f);
			size[k] = at[k] + fabsf (one->along[k]) + (k == 1 ? high : wide) + MAX (drift, 0.0f) - low[k];
		}
		set (self->column, "at", at, SHADER_UNIFORM_VEC3);
		set (self->column, "along", one->along, SHADER_UNIFORM_VEC3);
		set (self->column, "wind", one->wind, SHADER_UNIFORM_VEC3);
		set (self->column, "radius", &one->radius, SHADER_UNIFORM_FLOAT);
		set (self->column, "warm", &one->kelvin, SHADER_UNIFORM_FLOAT);
		set (self->column, "rises", &rises, SHADER_UNIFORM_FLOAT);
		set (self->column, "strength", &strength, SHADER_UNIFORM_FLOAT);
		set (self->column, "boxMin", low, SHADER_UNIFORM_VEC3);
		set (self->column, "boxSize", size, SHADER_UNIFORM_VEC3);
		draw_quad ();
		n++;
	}
}

gboolean
_lrg_shimmer_render (LrgShimmer    *self,
                     LrgWorld3D    *world,
                     GPtrArray     *flames,
                     guint          depth_texture,
                     gint           width,
                     gint           height,
                     const gfloat  *view,
                     const gfloat  *projection,
                     const gdouble *origin,
                     gdouble        time,
                     GError       **error)
{
	const guint  before = rlGetActiveFramebuffer ();
	const gfloat when = (gfloat) fmod (time, 600.0);
	/* as coarse as the flames are drawn */
	const gboolean coarse = flames != NULL && flames->len > 0 && ((const LrgFlame *) g_ptr_array_index (flames, 0))->coarse > 2;
	const gint     part = coarse ? 4 : 2;
	const gint     steps = coarse ? 12 : 28;
	const gfloat half[2] = { (gfloat) MAX (width / part, 1), (gfloat) MAX (height / part, 1) };
	const gfloat scale[2] = { 0.5f * projection[0], 0.5f * projection[5] };
	gfloat       vp[16], inverse[16], back[16];
	Matrix       matrix;
	gint         over[4] = { 0, 0, width, height };     /* the part that may be bent, */
	gint         from[2] = { 0, 0 };                    /* and that which it may be bent from */
	gint         to[2] = { width, height };
	guint        i, k;

	if (!IsWindowReady () || width <= 1 || height <= 1 || depth_texture == 0)
		return TRUE;
	rlDrawRenderBatchActive ();
	if (!prepare (self, width, height, part, error))
		return FALSE;
	lrg_math3d_multiply (projection, view, vp);
	if (!lrg_math3d_invert (vp, inverse) || !lrg_math3d_invert (view, back))
		return TRUE;
	matrix.m0 = inverse[0];   matrix.m1 = inverse[1];   matrix.m2 = inverse[2];   matrix.m3 = inverse[3];
	matrix.m4 = inverse[4];   matrix.m5 = inverse[5];   matrix.m6 = inverse[6];   matrix.m7 = inverse[7];
	matrix.m8 = inverse[8];   matrix.m9 = inverse[9];   matrix.m10 = inverse[10]; matrix.m11 = inverse[11];
	matrix.m12 = inverse[12]; matrix.m13 = inverse[13]; matrix.m14 = inverse[14]; matrix.m15 = inverse[15];

	/* When only flames bend it, no more of it than where they are.  What they bend comes from a
	 * little further off. */
	if (count_given (world) == 0 && flames != NULL)
	{
		gint low[2] = { width, height }, high[2] = { 0, 0 };

		for (i = 0; i < flames->len; i++)
		{
			gfloat lo[3], hi[3];
			gint   seen[4];

			lrg_flame_get_box (g_ptr_array_index (flames, i), lo, hi, NULL);
			for (k = 0; k < 3; k++)
			{
				lo[k] -= (gfloat) origin[k];
				hi[k] -= (gfloat) origin[k];
			}
			if (!_lrg_air_smoke_find_part (vp, lo, hi, width, height, 2 * part, seen))
				continue;
			for (k = 0; k < 2; k++)
			{
				low[k] = MIN (low[k], seen[k]);
				high[k] = MAX (high[k], seen[k] + seen[k + 2u]);
			}
		}
		if (low[0] >= high[0] || low[1] >= high[1])
			return TRUE;
		for (k = 0; k < 2; k++)
		{
			over[k] = low[k];
			over[k + 2u] = high[k] - low[k];
			from[k] = MAX (low[k] - MARGIN, 0);
			to[k] = MIN (high[k] + MARGIN, k == 0 ? width : height);
		}
	}

	/* 1: the picture as it is */
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, before);
	rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->copy_fbo);
	rlBlitFramebuffer (from[0], from[1], to[0], to[1], from[0], from[1], to[0], to[1], 0x4000);     /* GL_COLOR_BUFFER_BIT */

	/* 2: how far light turns on its way, all of them added up */
	rlEnableFramebuffer (self->bend_fbo);
	rlViewport (0, 0, (gint) half[0], (gint) half[1]);
	rlClearColor (0, 0, 0, 0);
	rlClearScreenBuffers ();
	rlDisableDepthTest ();
	rlDisableBackfaceCulling ();
	rlEnableColorBlend ();
	rlSetBlendFactors (RL_ONE, RL_ONE, RL_FUNC_ADD);
	rlSetBlendMode (RL_BLEND_CUSTOM);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlEnableTexture (depth_texture);
	rlActiveTextureSlot (0);
	if (flames != NULL && flames->len > 0)
	{
		BeginShaderMode (self->flame);
		set_view (self->flame, matrix, back, half, when);
		set_unit (self->flame, "gasMap", GAS_UNIT);
		for (i = 0; i < flames->len; i++)
		{
			LrgFlame    *flame = g_ptr_array_index (flames, i);
			const gfloat strength = SHIMMER_AIR;
			gfloat       low[3], high[3], cell;
			gint         seen[4];

			if (flame->fresh)
				continue;
			lrg_flame_get_box (flame, low, high, &cell);
			for (k = 0; k < 3; k++)
			{
				low[k] -= (gfloat) origin[k];
				high[k] -= (gfloat) origin[k];
			}
			if (!_lrg_air_smoke_find_part (vp, low, high, (gint) half[0], (gint) half[1], 1, seen))
				continue;
			rlEnableScissorTest ();
			rlScissor (seen[0], seen[1], seen[2], seen[3]);
			for (k = 0; k < 3; k++)
				high[k] -= low[k];
			set (self->flame, "boxMin", low, SHADER_UNIFORM_VEC3);
			set (self->flame, "boxSize", high, SHADER_UNIFORM_VEC3);
			set (self->flame, "cell", &cell, SHADER_UNIFORM_FLOAT);
			set_unit (self->flame, "steps", steps);
			set (self->flame, "strength", &strength, SHADER_UNIFORM_FLOAT);
			self->ActiveTexture (0x84C0 + GAS_UNIT);
			self->BindTexture (TEXTURE_3D, lrg_gpu_texture3d_get_gl_id (flame->s));
			rlActiveTextureSlot (0);
			draw_quad ();
		}
		EndShaderMode ();
		rlDisableScissorTest ();
		self->ActiveTexture (0x84C0 + GAS_UNIT);
		self->BindTexture (TEXTURE_3D, 0);
		rlActiveTextureSlot (0);
	}
	BeginShaderMode (self->column);
	set_view (self->column, matrix, back, half, when);
	add_columns (self, world, origin);
	EndShaderMode ();
	rlSetBlendMode (RL_BLEND_ALPHA);

	/* 3: and the picture as it is seen through them */
	if (before != 0)
		rlEnableFramebuffer (before);
	else
		rlDisableFramebuffer ();
	rlViewport (0, 0, width, height);
	rlEnableScissorTest ();
	rlScissor (over[0], over[1], over[2], over[3]);
	rlDisableColorBlend ();
	BeginShaderMode (self->apply);
	set_unit (self->apply, "depthMap", DEPTH_UNIT);
	set_unit (self->apply, "bendMap", GAS_UNIT);
	set_unit (self->apply, "copyMap", GAS_UNIT + 1);
	set (self->apply, "scale", scale, SHADER_UNIFORM_VEC2);
	set (self->apply, "eye", back + 12, SHADER_UNIFORM_VEC3);
	SetShaderValueMatrix (self->apply, GetShaderLocation (self->apply, "invViewProj"), matrix);
	rlActiveTextureSlot (GAS_UNIT);
	rlEnableTexture (self->bend);
	rlActiveTextureSlot (GAS_UNIT + 1);
	rlEnableTexture (self->copy);
	rlActiveTextureSlot (0);
	draw_quad ();
	EndShaderMode ();
	rlDisableScissorTest ();
	for (i = DEPTH_UNIT; i <= GAS_UNIT + 1; i++)
	{
		rlActiveTextureSlot ((gint) i);
		rlDisableTexture ();
	}
	rlActiveTextureSlot (0);
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlEnableDepthTest ();
	rlEnableBackfaceCulling ();
	return TRUE;
}
