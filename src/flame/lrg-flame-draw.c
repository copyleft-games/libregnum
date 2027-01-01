/* lrg-flame-draw.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drawing of LrgFlame: rays through its box up to the surface behind, at half the resolution.
 * Soot shines as a black body of its temperature does and hides what is behind it; where gas
 * burns without soot it is blue.  Smoke is lit by the sun, the sky and the fire.  What is finer
 * than a cell is noise that rises with the gas.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-flame-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-glsl-private.h"
#include "../air/lrg-air-smoke-private.h"
#include "../lighting/lrg-environment.h"
#include "../lighting/lrg-shadow-renderer.h"
#include "../lighting/lrg-shadow-renderer-private.h"

#define DEPTH_UNIT 1
#define SMOKE_UNIT 2
#define FIRE_UNIT  3
#define TEXTURE_3D 0x806F

typedef struct
{
	void (*BindTexture) (guint target, guint id);
	void (*ActiveTexture) (guint unit);
	void (*TexParameteri) (guint target, guint name, gint value);
} Gl;

typedef struct
{
	Gl                 gl;
	gboolean           ready;
	gboolean           broken;       /* the shaders do not compile here */
	Shader             march;
	Shader             blend;
	LrgShadowLocations shadow;
	guint              target;
	guint              fbo;
	gint               width;
	gint               height;
	guint              frame;
} Draw;

static const gchar *vertex_source =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"out vec2 fragUv;\n"
	"void main() {\n"
	"    fragUv = vertexPosition.xy;\n"
	"    gl_Position = vec4(vertexPosition.xy * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

#define COMMON \
	"uniform sampler2D depthMap;\n" \
	"uniform mat4 invViewProj;\n" \
	"uniform vec3 eye;\n" \
	"vec3 world(vec2 uv, float depth) {\n" \
	"    vec4 w = invViewProj * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n" \
	"    return w.xyz / w.w;\n" \
	"}\n" \
	LRG_GLSL_COARSE_DEPTH

static const gchar *march_head =
	LRG_GLSL_HEADER
	"in vec2 fragUv;\n"
	"out vec4 finalColor;\n"
	COMMON
	"uniform highp sampler3D gasMap;\n"
	"uniform highp sampler3D fireMap;\n"
	"uniform vec2 scatterSize;\n"
	"uniform vec3 boxMin;\n"
	"uniform vec3 boxSize;\n"
	"uniform vec3 sunDir;\n"
	"uniform vec3 sunColor;\n"
	"uniform vec3 ambient;\n"
	"uniform vec3 tint;\n"
	"uniform vec3 salt;\n"
	"uniform float bright;\n"
	"uniform float detail;\n"
	"uniform float blueness;\n"
	"uniform float time;\n"
	"uniform int steps;\n"
	"uniform float jitter;\n"
	"uniform float grainy;\n"
	"uniform vec3 fireAt;\n"
	"uniform vec3 fireColor;\n"
	"uniform float cell;\n"
	"uniform int shades;\n"
	"uniform float takes;\n"
	"uniform float mist;\n"        /* that the unburnt gas stops, by what m.y counts */
	SMOKE_THREADS_GLSL;

static const gchar *march_body =
	"vec4 gas(vec3 uvw) { vec4 s = texture(gasMap, uvw); float d = clamp(s.x, 0.11, 1.3); return vec4(293.15 / d - 293.15, s.yzw / d); }\n"
	/* sheets of flame are thinner than a cell: a curve through the cells instead of straight
	 * lines between them, or they look like beads (Sigg and Hadwiger 2005) */
	"vec4 smooth_gas(vec3 uvw) {\n"
	"    vec3 n = vec3(textureSize(gasMap, 0)), p = uvw * n - 0.5, i = floor(p), f = p - i, g = 1.0 - f;\n"
	"    vec3 w0 = g * g * g / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0, w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;\n"
	"    vec3 a = w0 + w1, b = w2 + w3, x = (i - 0.5 + w1 / a) / n, y = (i + 1.5 + w3 / b) / n;\n"
	"    vec4 s = mix(mix(mix(texture(gasMap, y), texture(gasMap, vec3(x.x, y.yz)), a.x), mix(texture(gasMap, vec3(y.x, x.y, y.z)), texture(gasMap, vec3(x.xy, y.z)), a.x), a.y),\n"
	"                 mix(mix(texture(gasMap, vec3(y.xy, x.z)), texture(gasMap, vec3(x.x, y.y, x.z)), a.x), mix(texture(gasMap, vec3(y.x, x.yz)), texture(gasMap, x), a.x), a.y), a.z);\n"
	"    float d = clamp(s.x, 0.11, 1.3);\n"
	"    return vec4(293.15 / d - 293.15, s.yzw / d);\n"
	"}\n"
	"float hash(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yxz + 33.33); return fract((p.x + p.y) * p.z); }\n"
	"float value(vec3 p) {\n"
	"    vec3 i = floor(p), f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
	"               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
	"}\n"
	/* three that have nothing to do with each other */
	"vec3 noise3(vec3 p) { return vec3(value(p), value(p + vec3(31.7, 11.3, 5.1)), value(p + vec3(7.9, 57.1, 23.3))) * 2.0 - 1.0; }\n"
	/* what thick smoke leaves of light that comes from @way, by some steps that get longer */
	"float through(vec3 p, vec3 way) {\n"
	"    float sum = 0.0, step_ = 1.3 * cell, at = 0.9 * cell;\n"
	"    for (int i = 0; i < shades; i++) {\n"
	"        vec3 q = (p + way * at - boxMin) / boxSize;\n"
	"        if (any(lessThan(q, vec3(0.0))) || any(greaterThan(q, vec3(1.0)))) break;\n"
	"        sum += texture(gasMap, q).w * step_;\n"
	"        at += step_; step_ *= 1.5;\n"
	"    }\n"
	/* light that was scattered comes on: it falls slower than by the smoke alone */
	"    return exp(-takes * 1.2 * 0.22 * sum);\n"
	"}\n"
	"void main() {\n"
	"    vec3 end = world(fragUv, lrg_coarse_depth(depthMap, ivec2(gl_FragCoord.xy), ivec2(scatterSize)));\n"
	"    vec3 rd = end - eye;\n"
	"    float len = length(rd);\n"
	"    rd /= max(len, 1e-6);\n"
	"    vec3 inv = 1.0 / (rd + vec3(equal(rd, vec3(0.0))) * 1e-6);\n"
	"    vec3 a = (boxMin - eye) * inv;\n"
	"    vec3 b = (boxMin + boxSize - eye) * inv;\n"
	"    vec3 lo = min(a, b);\n"
	"    vec3 hi = max(a, b);\n"
	"    float from = max(max(lo.x, lo.y), max(lo.z, 0.0));\n"
	"    float to = min(min(hi.x, hi.y), min(hi.z, len));\n"
	"    finalColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
	"    if (to <= from) return;\n"
	"    float dt = max((to - from) / float(steps), 0.4 * cell);\n"
	"    float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))) + jitter);\n"
	/* Grain hides steps that are too long.  Those of coarse flames are hardly longer than a cell,
	 * and what lays them over, with fewer looks, would leave a weave of it. */
	"    grain = mix(0.5, grain, grainy);\n"
	"    float c = dot(sunDir, rd);\n"
	"    float g = 0.6;\n"
	"    float ph = 0.25 * mix((1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5), 1.0, 0.5);\n"
	"    vec3 light = vec3(0.0);\n"
	"    float left = 1.0;\n"
	"    int threads = cut_threads(rd);\n"
	"    for (int i = 0; i < 256; i++) {\n"
	"        float t = from + (float(i) + grain) * dt;\n"
	"        if (t >= to || left < 0.004) break;\n"
	"        vec3 p = eye + rd * t;\n"
	"        vec3 uvw = (p - boxMin) / boxSize;\n"
	"        vec4 m = gas(uvw);\n"
	"        if (m.w < 2e-6 && m.x < 60.0 && m.y * mist < 1e-4) continue;\n"
	/* finer than the cells: where it is hot the place is moved a little, by what rises */
	"        if (detail > 0.0 && m.x > 60.0) {\n"
	"            vec3 q = (p - vec3(0.0, time * 2.2, 0.0)) / cell;\n"
	"            vec3 off = noise3(q * vec3(0.42, 0.24, 0.42)) * 1.1;\n"
	/* the finer one is lost between rays that are far apart */
	"            if (grainy == 1.0) off += noise3(q * vec3(0.95, 0.55, 0.95)) * 0.55;\n"
	"            uvw += detail * off * cell / boxSize;\n"
	"            m = smooth_gas(uvw);\n"
	"        }\n"
	/* a cloud curls everywhere, and slower */
	"        else if ((shades > 0 && m.w > 0.0) || m.y * mist > 1e-3) {\n"
	"            vec3 q = (p - vec3(0.0, time * (mist > 0.0 ? 6.0 : 0.25), 0.0)) / cell;\n"
	"            vec3 off = noise3(q * 0.31) * 1.5 + noise3(q * 0.83 + 7.0) * 0.7 + noise3(q * 2.1 + 19.0) * 0.3;\n"
	"            uvw += off * cell / boxSize;\n"
	"            m = smooth_gas(uvw);\n"
	"        }\n"
	"        float burns = texture(fireMap, uvw).y;\n"
	"        vec3 side = min(uvw, 1.0 - uvw) * boxSize;\n"
	"        float soft = clamp(min(side.x, min(uvw.y > 0.5 ? side.y : 1e3, side.z)) / (18.0 * cell) - 0.06, 0.0, 1.0) * clamp((len - t) / (0.7 * cell), 0.0, 1.0);\n"
	"        float kelvin = 293.15 + max(m.x, 0.0);\n"
	"        float dense = 1.2 * 293.15 / kelvin;\n"
	"        float drops = mist * dense * m.y * soft;\n"
	"        float sigma = takes * dense * m.w * soft + drops;\n"
	"        vec3 shade = mix(tint, vec3(0.016, 0.0105, 0.006), drops / max(sigma, 1e-6));\n"
	"        if (threads > 0) sigma *= clear_thread(threads, rd, t, dt);\n"
	"        float st = exp(-sigma * dt);\n"
	/* a cell mixes flame and air: the flame in it is hotter than their mean, and where gas
	 * burns there is one, however thin */
	/* The same sheet gives a larger cell less heat for each of its litres: set for 25 mm. */
	"        float sheet = clamp((burns * max(cell / 0.025, 1.0) - 150.0) / 1500.0, 0.0, 1.0);\n"
	"        float tk = clamp(kelvin * 1.12 + 60.0, 300.0, 2300.0);\n"
	"        tk = max(tk, mix(tk, 1500.0, sheet));\n"
	"        vec3 body = vec3(1.0, 1.68, 3.89) * exp(vec3(-23580.0, -26160.0, -30940.0) / tk) * 3.2e7;\n"
	"        body = mix(body, body.r * salt * 1.5, clamp(dot(salt, vec3(1.0)), 0.0, 1.0) * 0.85);\n"
	"        float hot = max(clamp((m.x - 350.0) / 350.0, 0.0, 1.0), sheet);\n"
	"        vec3 l = body * bright * 0.45 * hot * hot;\n"
	/* and what is only smoke is lit */
	"        if (hot < 1.0 && sigma > 1e-4) {\n"
	"            float vis = lrg_sun_shadow_f(p, vec3(0.0), 0), sky = 0.8;\n"
	"            if (shades > 0) { vis *= through(p, -sunDir); sky = 0.7 + 0.8 * through(p, vec3(0.0, 1.0, 0.0));\n"
	/* light that is thrown on from grain to grain: four times what comes from one alone, for white ones */
	"                vis *= 1.0 + 3.2 * dot(tint, vec3(0.33)); }\n"
	/* and by the fire below it */
	"            vec3 to_fire = fireAt - p;\n"
	"            float far = dot(to_fire, to_fire);\n"
	"            l += (1.0 - hot) * shade * (sunColor * (ph * vis) + ambient * sky + fireColor * (0.030 / (far + 0.12)));\n"
	"        }\n"
	"        if (threads > 0) l *= mix(shade_thread(), 1.0, hot);\n"
	"        light += left * (1.0 - st) * l;\n"
	"        vec3 thin = mix(vec3(0.10, 0.28, 1.0), salt * 10.0, clamp(dot(salt, vec3(1.0)), 0.0, 1.0));\n"
	"        light += left * dt * soft * thin * blueness * min(burns, 12000.0) * 4.0e-4 * clamp(cell / 0.025, 1.0, 3.0) * bright;\n"
	"        left *= st;\n"
	"    }\n"
	"    finalColor = vec4(light, left);\n"
	"}\n";

static const gchar *blend_source =
	LRG_GLSL_HEADER
	"in vec2 fragUv;\n"
	"out vec4 finalColor;\n"
	COMMON
	"uniform sampler2D scatterMap;\n"
	"uniform vec2 scatterSize;\n"
	"uniform int outputLinear;\n"
	"uniform bool lean;\n"
	/* along the view: 1 / w of the place, and its other three are not asked for */
	"float dist(float depth) {\n"
	"    return 1.0 / (invViewProj[2][3] * (depth * 2.0 - 1.0) + invViewProj[3][3]);\n"
	"}\n"
	"void main() {\n"
	"    ivec2 size = ivec2(scatterSize);\n"
	"    vec2 f = fragUv * scatterSize - 0.5;\n"
	"    vec4 sum = vec4(0.0);\n"
	"    float all = 0.0;\n"
	"    if (lean) {\n"
	/* a smooth curve over 3 x 3 (a quadratic B-spline) by four looks between two each */
	"        vec2 b = floor(f + 0.5), w = f - b;\n"
	"        vec2 a = 0.5 * (0.5 - w) * (0.5 - w), c = 0.5 * (0.5 + w) * (0.5 + w), m = 1.0 - a - c;\n"
	"        vec2 l = a + 0.5 * m, r = c + 0.5 * m;\n"
	"        vec2 at[2];\n"
	"        at[0] = b - a / l; at[1] = b + c / r;\n"
	"        vec4 near[4];\n"
	"        float there_is = 0.0;\n"
	"        for (int i = 0; i < 4; i++) {\n"
	"            near[i] = texture(scatterMap, (vec2(at[i % 2].x, at[i / 2].y) + 0.5) / scatterSize);\n"
	"            there_is += near[i].r + near[i].g + near[i].b + 1.0 - near[i].a;\n"
	"        }\n"
	"        if (there_is <= 1e-5) discard;\n"
	"        float d0 = dist(texture(depthMap, fragUv).r);\n"
	/* lrg_coarse_depth() without its divisions of whole numbers, which cards are slow at */
	"        ivec2 full = textureSize(depthMap, 0);\n"
	"        vec2 part = vec2(full) / scatterSize;\n"
	"        for (int i = 0; i < 4; i++) {\n"
	"            vec2 p = vec2(at[i % 2].x, at[i / 2].y);\n"
	"            ivec2 c2 = clamp(ivec2(floor(p + 0.5)), ivec2(0), size - 1);\n"
	"            float k = (i % 2 == 0 ? l.x : r.x) * (i / 2 == 0 ? l.y : r.y)\n"
	"                      / (1e-3 + abs(dist(texelFetch(depthMap, min(ivec2((vec2(c2) + 0.5) * part + 3e-4), full - 1), 0).r) - d0) / max(d0, 1e-3)) + 1e-5;\n"
	"            sum += near[i] * k;\n"
	"            all += k;\n"
	"        }\n"
	"    }\n"
	"    else {\n"
	"        vec2 b = floor(f);\n"
	"        vec4 near[16];\n"
	"        float there_is = 0.0;\n"
	"        for (int i = 0; i < 16; i++) {\n"
	"            near[i] = texelFetch(scatterMap, clamp(ivec2(b) + ivec2(i % 4 - 1, i / 4 - 1), ivec2(0), size - 1), 0);\n"
	"            there_is += near[i].r + near[i].g + near[i].b + 1.0 - near[i].a;\n"
	"        }\n"
	/* nothing in front of this one: how far all is need not be found out */
	"        if (there_is <= 0.0) discard;\n"
	"        float d0 = dist(texture(depthMap, fragUv).r);\n"
	/* 4 x 4 about it take the grain of the steps away */
	"        for (int i = 0; i < 16; i++) {\n"
	"            ivec2 c = clamp(ivec2(b) + ivec2(i % 4 - 1, i / 4 - 1), ivec2(0), size - 1);\n"
	"            vec2 away = vec2(float(i % 4 - 1), float(i / 4 - 1)) - (f - b);\n"
	"            float k = exp(-0.6 * dot(away, away)) / (1e-3 + abs(dist(lrg_coarse_depth(depthMap, c, size)) - d0) / max(d0, 1e-3)) + 1e-5;\n"
	"            sum += near[i] * k;\n"
	"            all += k;\n"
	"        }\n"
	"    }\n"
	"    vec4 s = sum / all;\n"
	"    if (outputLinear == 0) {\n"
	/* an image for the screen: the colour of the smoke is what is encoded, and
	 * not its light times how much of it there is, or a breath of smoke would
	 * be brighter than a cloud */
	/* a clean flame hides nothing and shines all the same */
	"        float there = max(1.0 - s.a, min(max(s.r, max(s.g, s.b)), 1.0));\n"
	"        s.rgb = pow(max(s.rgb, vec3(0.0)) / max(there, 1e-4), vec3(1.0 / 2.2)) * there;\n"
	"    }\n"
	"    finalColor = vec4(max(s.rgb, vec3(0.0)), s.a);\n"
	"}\n";

static void
release (Draw *d)
{
	if (IsWindowReady ())
	{
		if (d->ready)
		{
			UnloadShader (d->march);
			UnloadShader (d->blend);
		}
		if (d->fbo != 0)
			rlUnloadFramebuffer (d->fbo);
		if (d->target != 0)
			rlUnloadTexture (d->target);
	}
	else if (d->ready)
	{
		/* the card's side went with the window */
		MemFree (d->march.locs);
		MemFree (d->blend.locs);
	}
	g_free (d);
}

void
_lrg_flame_draw_free (LrgFlame *self)
{
	if (self->draw != NULL)
		release (self->draw);
	self->draw = NULL;
}

static gboolean
prepare (Draw    *d,
         gint     width,
         gint     height,
         GError **error)
{
	if (d->broken)
	{
		/* nor will they in the next frame, and to try takes long */
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "The shaders of flames did not compile");
		return FALSE;
	}
	if (!d->ready)
	{
		g_autofree gchar *march = g_strconcat (march_head, LRG_SHADOW_GLSL, march_body, NULL);

		d->gl.BindTexture = (void (*) (guint, guint)) rlGetProcAddress ("glBindTexture");
		d->gl.ActiveTexture = (void (*) (guint)) rlGetProcAddress ("glActiveTexture");
		d->gl.TexParameteri = (void (*) (guint, guint, gint)) rlGetProcAddress ("glTexParameteri");
		d->march = lrg_glsl_load_shader (vertex_source, march);
		d->blend = lrg_glsl_load_shader (vertex_source, blend_source);
		if (d->gl.BindTexture == NULL || d->march.id == 0 || d->march.id == rlGetShaderIdDefault ()
		    || d->blend.id == 0 || d->blend.id == rlGetShaderIdDefault ())
		{
			/* one of them may be there; raylib leaves its own alone */
			UnloadShader (d->march);
			UnloadShader (d->blend);
			d->broken = TRUE;
			g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "The shaders of flames did not compile");
			return FALSE;
		}
		lrg_shadow_locations (d->march, &d->shadow);
		d->ready = TRUE;
	}
	if (d->target != 0 && d->width == width && d->height == height)
		return TRUE;
	if (d->fbo != 0)
		rlUnloadFramebuffer (d->fbo);
	if (d->target != 0)
		rlUnloadTexture (d->target);
	d->target = rlLoadTexture (NULL, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
	d->fbo = rlLoadFramebuffer ();
	rlTextureParameters (d->target, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (d->target, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (d->target, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (d->target, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (d->fbo, d->target, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	d->width = width;
	d->height = height;
	return TRUE;
}

/* Smooth between the cells. */
static void
bind_volume (Draw            *d,
             LrgGpuTexture3D *volume,
             guint            unit)
{
	d->gl.ActiveTexture (0x84C0 + unit);
	d->gl.BindTexture (TEXTURE_3D, volume != NULL ? lrg_gpu_texture3d_get_gl_id (volume) : 0);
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
set_vec (Shader        shader,
         const gchar  *name,
         const gfloat *v,
         gint          type)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), v, type);
}

static void
set_int (Shader       shader,
         const gchar *name,
         gint         v)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), &v, SHADER_UNIFORM_INT);
}

gboolean
lrg_flame_render (LrgFlame      *self,
                  guint          depth_texture,
                      gint           width,
                      gint           height,
                      const gfloat  *view,
                      const gfloat  *projection,
                      LrgLightSet   *lights,
                      const gfloat  *ambient,
                      GError       **error)
{
	LrgShadowRenderer *shadows = NULL;
	Draw              *d;
	Matrix             matrix;
	gfloat             vp[16];
	gfloat             inverse[16];
	gfloat             back[16];
	gfloat             lo[3];
	gfloat             hi[3];
	gfloat             size[3];
	gfloat             sun[3] = { 0.0f, -1.0f, 0.0f };
	gfloat             color[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             shift[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             blue;
	gfloat             when;
	gfloat             half[2];
	gint               rays[4];        /* the part that is looked through, */
	gint               over[4];        /* and that which is drawn over */
	gfloat             jitter;
	const gfloat       grainy = self->coarse > 2 ? 0.0f : 1.0f;
	gfloat             length;
	guint              before;
	guint              k;

	g_return_val_if_fail (LRG_IS_FLAME (self) && view != NULL && projection != NULL && ambient != NULL, FALSE);
	g_return_val_if_fail (lights == NULL || LRG_IS_LIGHT_SET (lights), FALSE);

	if (self->fresh)
		return TRUE;
	if (!IsWindowReady () || width <= 1 || height <= 1 || depth_texture == 0)
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "Flames need a window and a depth texture");
		return FALSE;
	}
	rlDrawRenderBatchActive ();
	before = rlGetActiveFramebuffer ();
	if (self->draw == NULL)
		self->draw = g_new0 (Draw, 1);
	d = self->draw;
	if (!prepare (d, MAX (width / self->coarse, 1), MAX (height / self->coarse, 1), error))
		return FALSE;
	lrg_math3d_multiply (projection, view, vp);
	if (!lrg_math3d_invert (vp, inverse) || !lrg_math3d_invert (view, back))
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_FAILED, "The view cannot be inverted");
		return FALSE;
	}
	if (lights != NULL)
	{
		if (lrg_light_set_get_directional (lights, sun, color))
			for (k = 0; k < 3; k++)
				color[k] = powf (MAX (color[k], 0.0f), 2.2f);
		shadows = lrg_light_set_get_shadow_renderer (lights);
	}
	length = sqrtf (sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
	for (k = 0; k < 3; k++)
		sun[k] = length > 0.0f ? sun[k] / length : 0.0f;
	lrg_flame_get_box (self, lo, hi, NULL);
	if (lights != NULL)
	{
		gdouble o[3] = { 0.0, 0.0, 0.0 };

		lrg_light_set_get_origin (lights, &o[0], &o[1], &o[2]);
		for (k = 0; k < 3; k++)
		{
			shift[k] = -(gfloat) o[k];
			lo[k] -= (gfloat) o[k];
			hi[k] -= (gfloat) o[k];
		}
	}
	for (k = 0; k < 3; k++)
		size[k] = hi[k] - lo[k];
	d->frame++;
	/* Where the box is not there is nothing of it.  The second pass looks two pixels of the
	 * first round each of its own, so the first has to reach further. */
	if (!_lrg_air_smoke_find_part (vp, lo, hi, d->width, d->height, 6, rays) || !_lrg_air_smoke_find_part (vp, lo, hi, width, height, 6, over))
		return TRUE;
	jitter = (gfloat) (d->frame % 16u) * 0.618034f;
	matrix.m0 = inverse[0];   matrix.m1 = inverse[1];   matrix.m2 = inverse[2];   matrix.m3 = inverse[3];
	matrix.m4 = inverse[4];   matrix.m5 = inverse[5];   matrix.m6 = inverse[6];   matrix.m7 = inverse[7];
	matrix.m8 = inverse[8];   matrix.m9 = inverse[9];   matrix.m10 = inverse[10]; matrix.m11 = inverse[11];
	matrix.m12 = inverse[12]; matrix.m13 = inverse[13]; matrix.m14 = inverse[14]; matrix.m15 = inverse[15];

	/* 1: the rays */
	rlEnableFramebuffer (d->fbo);
	rlViewport (0, 0, d->width, d->height);
	rlEnableScissorTest ();
	rlScissor (rays[0], rays[1], rays[2], rays[3]);
	rlDisableDepthTest ();
	rlDisableBackfaceCulling ();
	rlDisableColorBlend ();
	BeginShaderMode (d->march);
	set_int (d->march, "depthMap", DEPTH_UNIT);
	set_int (d->march, "gasMap", SMOKE_UNIT);
	set_int (d->march, "fireMap", FIRE_UNIT);
	SetShaderValueMatrix (d->march, GetShaderLocation (d->march, "invViewProj"), matrix);
	set_vec (d->march, "eye", back + 12, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "boxMin", lo, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "boxSize", size, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "sunDir", sun, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "sunColor", color, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "ambient", ambient, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "tint", self->fuel.smoke_color, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "salt", self->fuel.color, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "bright", &self->brightness, SHADER_UNIFORM_FLOAT);
	set_vec (d->march, "detail", &self->detail, SHADER_UNIFORM_FLOAT);
	/* what glows hides the blue below it */
	blue = (gfloat) exp (-3.0 * self->fuel.glow);
	set_vec (d->march, "blueness", &blue, SHADER_UNIFORM_FLOAT);
	{
		/* as bright as the lamp of a level that stands for it: _lrg_flame_get_lamp () */
		const gfloat much = _lrg_flame_get_lamp (self->state.watts) * self->brightness;
		gfloat       at[3], lamp[3] = { 1.0f * much, 0.42f * much, 0.12f * much };

		for (k = 0; k < 3; k++)
			at[k] = (gfloat) self->state.middle[k] + shift[k];
		set_vec (d->march, "fireAt", at, SHADER_UNIFORM_VEC3);
		set_vec (d->march, "fireColor", lamp, SHADER_UNIFORM_VEC3);
	}
	when = (gfloat) fmod (self->time + (gdouble) self->ahead, 600.0);
	set_vec (d->march, "time", &when, SHADER_UNIFORM_FLOAT);
	set_int (d->march, "steps", (gint) self->steps);
	/* flames have their own light; what is only smoke lives by its shadows */
	set_int (d->march, "shades", self->fuel.heat > 0.0 && !self->shaded ? 0 : 6);
	{
		/* m2 for a kg: soot (Mulholland 2000), and the droplets and dye of smoke that screens (3 to 4: Shettle and Fenn) */
		const gfloat takes = self->fuel.heat > 0.0 ? 8700.0f : 3500.0f;
		const gfloat mist = (gfloat) (self->fuel.mist * 3.0e6 / MAX (self->fuel.heat, 1e5));

		set_vec (d->march, "takes", &takes, SHADER_UNIFORM_FLOAT);
		set_vec (d->march, "mist", &mist, SHADER_UNIFORM_FLOAT);
	}
	_lrg_smoke_threads_upload (self->threads, d->march, shift);
	set_vec (d->march, "jitter", &jitter, SHADER_UNIFORM_FLOAT);
	set_vec (d->march, "grainy", &grainy, SHADER_UNIFORM_FLOAT);
	set_vec (d->march, "cell", &self->h, SHADER_UNIFORM_FLOAT);
	half[0] = (gfloat) d->width;
	half[1] = (gfloat) d->height;
	set_vec (d->march, "scatterSize", half, SHADER_UNIFORM_VEC2);
	lrg_shadow_renderer_upload (shadows, d->march, &d->shadow);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlEnableTexture (depth_texture);
	bind_volume (d, self->s, SMOKE_UNIT);
	bind_volume (d, self->g, FIRE_UNIT);
	rlActiveTextureSlot (0);
	draw_quad ();
	EndShaderMode ();
	bind_volume (d, NULL, FIRE_UNIT);
	bind_volume (d, NULL, SMOKE_UNIT);
	rlActiveTextureSlot (0);

	/* 2: over the image */
	if (before != 0)
		rlEnableFramebuffer (before);
	else
		rlDisableFramebuffer ();
	rlViewport (0, 0, width, height);
	rlScissor (over[0], over[1], over[2], over[3]);
	rlEnableColorBlend ();
	rlSetBlendFactors (RL_ONE, RL_SRC_ALPHA, RL_FUNC_ADD);
	rlSetBlendMode (RL_BLEND_CUSTOM);
	BeginShaderMode (d->blend);
	set_int (d->blend, "depthMap", DEPTH_UNIT);
	set_int (d->blend, "scatterMap", SMOKE_UNIT);
	set_int (d->blend, "lean", self->coarse > 2);
	set_int (d->blend, "outputLinear", lights != NULL && lrg_light_set_get_output_linear (lights));
	SetShaderValueMatrix (d->blend, GetShaderLocation (d->blend, "invViewProj"), matrix);
	set_vec (d->blend, "eye", back + 12, SHADER_UNIFORM_VEC3);
	set_vec (d->blend, "scatterSize", half, SHADER_UNIFORM_VEC2);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlEnableTexture (depth_texture);
	/* the looks between two of the coarse kind need it */
	rlTextureParameters (d->target, RL_TEXTURE_MIN_FILTER, self->coarse > 2 ? RL_TEXTURE_FILTER_LINEAR : RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (d->target, RL_TEXTURE_MAG_FILTER, self->coarse > 2 ? RL_TEXTURE_FILTER_LINEAR : RL_TEXTURE_FILTER_NEAREST);
	rlActiveTextureSlot (SMOKE_UNIT);
	rlEnableTexture (d->target);
	rlActiveTextureSlot (0);
	draw_quad ();
	EndShaderMode ();
	rlDisableScissorTest ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlDisableTexture ();
	rlActiveTextureSlot (SMOKE_UNIT);
	rlDisableTexture ();
	rlActiveTextureSlot (0);
	rlEnableDepthTest ();
	rlEnableBackfaceCulling ();
	return TRUE;
}
