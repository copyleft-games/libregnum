/* lrg-liquid-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidRenderer: balls into a depth buffer and an amount of liquid along
 * each line of sight; the depth smoothed within a narrow range (after Truong
 * and Yuksel 2018), so that edges of drops in front of others stay; then one
 * full-screen draw that shades the surface found.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-liquid-renderer.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-component.h"
#include "lrg-liquid-component-private.h"
#include "lrg-liquid-air-private.h"
#include "../air/lrg-air-share-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../lighting/lrg-environment-glsl-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"

#define GL_FRAMEBUFFER_BIND (0x8D40)

static const gchar ball_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 motion;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform float radius;\n"
	"uniform vec4 colors[4];\n"     /* what each liquid takes from light, and whether it is a metal */
	"uniform vec4 deeps[4];\n"      /* its deep colour, and how it shines when hot */
	"uniform vec4 melts[4];\n"      /* where it sets, over how much, and the heat of that in kelvin */
	"uniform vec4 stains[3];\n"     /* the same of what it carries */
	"uniform vec4 stainDeeps[3];\n"
	"uniform int loaded;\n"
	"layout(location = 2) in vec4 share;\n"
	"layout(location = 3) in vec4 rest;\n"
	"out vec2 corner;\n"
	"out vec3 middle;\n"
	"flat out vec4 loss;\n"
	"flat out vec4 deep;\n"         /* weighed with how much light is taken; metal */
	"flat out float hot;\n"
	"flat out float kindOf;\n"
	"void mix_in(float much, vec4 a, vec4 d) {\n"
	"    loss.rgb += much * a.rgb;\n"
	"    deep.rgb += much * (a.r + a.g + a.b + 0.001) * pow(max(d.rgb, vec3(0.0)), vec3(2.2));\n"
	"    deep.a += much * (a.r + a.g + a.b + 0.001);\n"
	"}\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec4 c = view * vec4(place.xyz, 1.0);\n"
	"    middle = c.xyz;\n"
	"    int kind = clamp(int(place.w), 0, 3);\n"
	"    kindOf = float(kind);\n"
	/* fast drops with little around them are spray */
	"    float spray = smoothstep(1.5, 4.0, length(motion.xyz)) * (1.0 - smoothstep(0.3, 0.9, motion.w));\n"
	"    loss = vec4(0.0, 0.0, 0.0, spray);\n"
	"    deep = vec4(0.0);\n"
	"    hot = 0.0;\n"
	"    if (loaded == 1) {\n"
	"        int most = 0;\n"
	"        for (int i = 0; i < 4; i++) {\n"
	"            mix_in(share[i], colors[i], deeps[i]);\n"
	"            if (share[i] > share[most]) most = i;\n"
	"        }\n"
	"        for (int i = 0; i < 3; i++) mix_in(rest[i], stains[i], stainDeeps[i]);\n"
	"        float t = rest.w + 273.15;\n"
	"        float below = melts[most].x - t;\n"
	"        if (melts[most].x > 0.0 && below > 0.0)\n"
	"            t = below >= melts[most].y + melts[most].z ? t + melts[most].z : melts[most].x - below * melts[most].y / (melts[most].y + melts[most].z);\n"
	"        hot = t * sign(deeps[most].a);\n"
	"    } else {\n"
	"        mix_in(1.0, colors[kind], deeps[kind]);\n"
	"        hot = melts[kind].w;\n"
	"    }\n"
	"    gl_Position = projection * vec4(c.xy + corner * radius, c.z, 1.0);\n"
	"    if (place.w < 0.0) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"
	"}\n";

/* The distance of the front of each ball. */
static const gchar depth_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"uniform mat4 projection;\n"
	"uniform float radius;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    float z = middle.z + sqrt(1.0 - r2) * radius;\n"
	"    vec4 c = projection * vec4(middle.xy, z, 1.0);\n"
	"    gl_FragDepth = clamp(c.z / c.w * 0.5 + 0.5, 0.0, 1.0);\n"
	"    finalColor = vec4(-z, 0.0, 0.0, 1.0);\n"
	"}\n";

/* How much liquid there is, by what it takes from the light, and spray. */
static const gchar amount_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"flat in vec4 loss;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec2 screen;\n"
	"uniform vec3 lin;\n"
	"uniform float radius;\n"
	"uniform float scale;\n"
	"uniform vec4 shiny;\n"
	"flat in float kindOf;\n"
	"out vec4 finalColor;\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    if (view_dist(texture(sceneDepth, gl_FragCoord.xy / screen).r) < -middle.z) discard;\n"
	"    float t = 2.0 * sqrt(1.0 - r2) * radius * scale;\n"
	"    finalColor = vec4(t, t * loss.a, t * shiny[clamp(int(kindOf + 0.5), 0, 3)], 0.0);\n"
	"}\n";

static const gchar loss_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"flat in vec4 loss;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec2 screen;\n"
	"uniform vec3 lin;\n"
	"uniform float radius;\n"
	"uniform float scale;\n"
	"out vec4 finalColor;\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    if (view_dist(texture(sceneDepth, gl_FragCoord.xy / screen).r) < -middle.z) discard;\n"
	"    float t = 2.0 * sqrt(1.0 - r2) * radius * scale;\n"
	"    finalColor = vec4(loss.rgb * t, t);\n"
	"}\n";

/* Colours of several liquids, by how much light each takes on the way. */
static const gchar tint_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"flat in vec4 deep;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec2 screen;\n"
	"uniform vec3 lin;\n"
	"uniform float radius;\n"
	"uniform float scale;\n"
	"out vec4 finalColor;\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    if (view_dist(texture(sceneDepth, gl_FragCoord.xy / screen).r) < -middle.z) discard;\n"
	/* a metal takes a million times as much as water: half floats end before */
	"    finalColor = deep * min(2.0 * sqrt(1.0 - r2) * radius * scale, 30.0 / max(deep.a, 1e-6));\n"
	"}\n";

/* How hot what is in front is, in thousands of kelvin. */
static const gchar heat_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in vec3 middle;\n"
	"flat in float hot;\n"
	"uniform mat4 projection;\n"
	"uniform float radius;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    vec4 c = projection * vec4(middle.xy, middle.z + sqrt(1.0 - r2) * radius, 1.0);\n"
	"    gl_FragDepth = clamp(c.z / c.w * 0.5 + 0.5, 0.0, 1.0);\n"
	"    finalColor = vec4(hot * 0.001, 0.0, 0.0, 1.0);\n"
	"}\n";

static const gchar screen_vs[] =
	LRG_GLSL_HEADER
	"out vec2 uv;\n"
	"void main() {\n"
	"    uv = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);\n"
	"    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static const gchar smooth_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D depths;\n"
	"uniform vec2 pixel;\n"      /* one pixel along or across */
	"uniform float reach;\n"     /* metres times pixels a metre at 1 m */
	"uniform float radius;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float z = texture(depths, uv).r;\n"
	"    if (z <= 0.0) { finalColor = vec4(0.0); return; }\n"
	"    float size = clamp(reach / z, 0.5, 24.0);\n"
	"    int n = int(ceil(min(size * 1.5, 24.0)));\n"
	"    float near = 4.0 * radius;\n"
	"    float far = 1.0 * radius;\n"
	"    float sum = z;\n"
	"    float w = 1.0;\n"
	"    for (int i = 1; i <= n; i++) {\n"
	"        float k = exp(-float(i * i) / (2.0 * size * size) * 2.0);\n"
	"        float a = texture(depths, uv + pixel * float(i)).r;\n"
	"        float b = texture(depths, uv - pixel * float(i)).r;\n"
	/* both sides or none, so that slopes stay */
	"        bool a_ok = a > 0.0 && a > z - near;\n"
	"        bool b_ok = b > 0.0 && b > z - near;\n"
	"        if (a_ok) { sum += k * min(a, z + far); w += k; }\n"
	"        if (b_ok) { sum += k * min(b, z + far); w += k; }\n"
	"    }\n"
	"    finalColor = vec4(sum / w, 0.0, 0.0, 1.0);\n"
	"}\n";

/* ---- liquid that clings ----
 *
 * The balls nearest to an edge make a ragged one, and a smear with a particle in
 * every second cell is rows of dots.  Where liquid clings its shape is taken from
 * how thick it is instead: every particle spreads its volume over a soft ball
 * some cells wide, of which counts what is before the ground, and the front of
 * what lies on something is as much before that as there is liquid on the line of
 * sight.  It ends where hardly anything is left, at a line as smooth as the balls
 * are wide. */
static const gchar thick_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 motion;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec2 screen;\n"
	"uniform vec3 lin;\n"
	"uniform float radius;\n"
	"uniform vec4 colors[4];\n"
	"uniform vec4 stains[3];\n"
	"uniform int loaded;\n"
	"layout(location = 2) in vec4 share;\n"
	"layout(location = 3) in vec4 rest;\n"
	"out vec2 corner;\n"
	"flat out vec4 loss;\n"        /* and how far it is */
	"flat out vec4 ball;\n"        /* half its width, its volume by the area of that, how free it is */
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"vec3 ground(ivec2 p) {\n"
	"    p = clamp(p, ivec2(0), ivec2(screen) - 1);\n"
	"    float z = view_dist(texelFetch(sceneDepth, p, 0).r);\n"
	"    vec2 q = ((vec2(p) + 0.5) / screen * 2.0 - 1.0) * (lin.z > 0.5 ? 1.0 : z);\n"
	"    return vec3(q.x / projection[0][0], q.y / projection[1][1], -z);\n"
	"}\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec4 c = view * vec4(place.xyz, 1.0);\n"
	"    loss = vec4(colors[clamp(int(place.w), 0, 3)].rgb, -c.z);\n"
	"    if (loaded == 1) {\n"
	"        loss.rgb = vec3(0.0);\n"
	"        for (int i = 0; i < 4; i++) loss.rgb += share[i] * colors[i].rgb;\n"
	"        for (int i = 0; i < 3; i++) loss.rgb += rest[i] * stains[i].rgb;\n"
	"    }\n"
	"    loss.rgb = min(loss.rgb, vec3(65000.0));\n"
	"    float cell = radius / 0.6;\n"
	/* how far it is from what is behind it, square to that */
	"    vec4 at = projection * c;\n"
	"    ivec2 p = ivec2((at.xy / at.w * 0.5 + 0.5) * screen);\n"
	"    vec3 g = ground(p);\n"
	"    vec3 l = ground(p - ivec2(2, 0)) - g;\n"
	"    vec3 r = g - ground(p + ivec2(2, 0));\n"
	"    vec3 d = ground(p - ivec2(0, 2)) - g;\n"
	"    vec3 u = g - ground(p + ivec2(0, 2));\n"
	"    vec3 n = normalize(cross(abs(l.z) < abs(r.z) ? l : r, abs(d.z) < abs(u.z) ? d : u) + vec3(0.0, 0.0, 1e-20));\n"
	"    float gap = abs(dot(n, g - c.xyz)) / cell * (g.z < c.z ? 1.0 : -1.0);\n"
	/* beside what it lies on, and in free flight, it ends where it ends */
	"    float free = smoothstep(3.0, 7.0, gap);\n"
	"    float wide = mix(3.0, 1.8, free);\n"
	/* nothing is in the ground: what the soft ball has there belongs before it */
	"    float out_ = gap < -2.0 ? 1.0 : smoothstep(-1.0, 1.0, max(gap, 0.0) / wide * 1.3);\n"
	"    ball = vec4(wide * cell, cell / 8.0 * 3.0 / (3.14159265 * wide * wide) / out_, free, 0.0);\n"
	"    gl_Position = projection * vec4(c.xy + corner * wide * cell, c.z, 1.0);\n"
	"    if (place.w < 0.0) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"
	"}\n";

static const gchar thick_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"flat in vec4 loss;\n"
	"flat in vec4 ball;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec2 screen;\n"
	"uniform vec3 lin;\n"
	"layout(location = 0) out vec4 finalColor;\n"
	"layout(location = 1) out vec4 finalMean;\n"    /* times how far it is, times how free */
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 >= 1.0) discard;\n"
	"    float deep = sqrt(1.0 - r2) * ball.x;\n"
	"    float before = view_dist(texture(sceneDepth, gl_FragCoord.xy / screen).r) - loss.a;\n"
	"    float part = smoothstep(-1.0, 1.0, before / deep);\n"
	"    float t = ball.y * (1.0 - r2) * (1.0 - r2) * part;\n"
	"    if (t <= 0.0) discard;\n"
	"    finalColor = vec4(loss.rgb * t, t);\n"
	"    finalMean = vec4((loss.a + 0.6 * deep * (part - 1.0)) * t, ball.z * t, 0.0, 1.0);\n"
	"}\n";

/* How far the surface stands out along the line of sight, and how much of the
 * pixel it covers. */
static const gchar form_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D depths;\n"
	"uniform sampler2D amounts;\n"
	"uniform sampler2D means;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform sampler2D heights;\n"
	"uniform vec2 pixel;\n"
	"uniform float scaleY;\n"
	"uniform vec3 lin;\n"
	"uniform float radius;\n"
	"uniform int what;\n"          /* 0: height and cover; 1: the distance of the surface */
	"out vec4 finalColor;\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"vec2 way(int k, int n) { float a = 6.2831853 * (float(k) + 0.5) / float(n); return vec2(cos(a), sin(a)); }\n"
	"void main() {\n"
	"    float cell = radius / 0.6;\n"
	"    float ground = view_dist(texture(sceneDepth, uv).r);\n"
	"    float t = texture(amounts, uv).a;\n"
	"    bool none = t <= 0.0;\n"
	"    if (what == 1 && none) { finalColor = vec4(0.0); return; }\n"
	/* what is in one piece reaches as far before its middle as behind it */
	"    vec2 mean = none ? vec2(ground, 0.0) : texture(means, uv).rg / t;\n"
	"    float z = mean.r - 0.5 * t;\n"
	"    float ball = texture(depths, uv).r;\n"
	/* one drop before another: only the balls tell them apart */
	"    if (ball > 0.0) z = mix(z, ball + 0.4 * cell, smoothstep(6.0, 9.0, (z - ball) / cell));\n"
	"    if (what == 1) {\n"
	"        float h = texture(heights, uv).r;\n"
	/* air between it and the ground; soft balls make some of their own where
	 * there is hardly any liquid */
	"        float gap = max(ground - z - t, 0.0);\n"
	"        float own = 2.5 * cell * exp(-t / (3.0 * cell)) * (1.0 - smoothstep(4.0, 24.0, gap / cell));\n"
	"        gap = 0.5 * (gap - own + sqrt((gap - own) * (gap - own) + 0.25 * cell * cell));\n"
	"        finalColor = vec4(h <= 0.0 ? 0.0 : min(ground - h - gap, ground * 0.9999), 0.0, 0.0, 1.0);\n"
	"        return;\n"
	"    }\n"
	/* the foot of a drop is where its slope would meet the ground, not where the
	 * last ball ends; a smear has no slope and may be thin */
	"    vec2 a_cell = pixel * cell * scaleY / pixel.y * 0.5 / (lin.z > 0.5 ? 1.0 : mean.r);\n"
	"    float most = t;\n"
	"    for (int k = 0; k < 24 && !none; k++) most = max(most, textureLod(amounts, uv + way(k, 12) * a_cell * (k < 12 ? 1.5 : 3.0), 0.0).a);\n"
	"    float least = clamp(0.16 * most, mix(0.03, 0.05, mean.g) * cell, mix(0.5, 0.35, mean.g) * cell);\n"
	"    float over = t - least;\n"
	/* every pixel comes here, or its neighbour has nothing to take the slope from */
	"    float cover = clamp(over / max(fwidth(over), 1e-7), 0.0, 1.0);\n"
	"    finalColor = none ? vec4(0.0) : vec4(over > 0.0 ? sqrt(t * t - least * least) : 0.0, cover, mean.g, 1.0);\n"
	"}\n";

/* The same as smooth_fs, but a slope goes on to the edge. */
static const gchar even_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D depths;\n"
	"uniform vec2 pixel;\n"
	"uniform float reach;\n"
	"uniform float radius;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float z = texture(depths, uv).r;\n"
	"    if (z <= 0.0) { finalColor = vec4(0.0); return; }\n"
	"    float size = clamp(reach / z, 0.5, 24.0);\n"
	"    int n = int(ceil(min(size * 1.5, 24.0)));\n"
	"    float sum = z;\n"
	"    float w = 1.0;\n"
	"    for (int i = 1; i <= n; i++) {\n"
	"        float a = texture(depths, uv + pixel * float(i)).r;\n"
	"        float b = texture(depths, uv - pixel * float(i)).r;\n"
	/* both sides or none, so that slopes stay */
	"        float k = exp(-float(i * i) / (size * size));\n"
	"        float c = a + b - 2.0 * z;\n"
	"        sum += k * (2.0 * z + (a <= 0.0 || b <= 0.0 ? 0.0 : c / (1.0 + c * c / (4.0 * radius * radius))));\n"
	"        w += 2.0 * k;\n"
	"    }\n"
	"    finalColor = vec4(sum / w, 0.0, 0.0, 1.0);\n"
	"}\n";

static const gchar shade_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D depths;\n"
	"uniform sampler2D amounts;\n"
	"uniform sampler2D sprays;\n"
	"uniform sampler2D sceneTex;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform sampler2D tints;\n"
	"uniform sampler2D heats;\n"
	"uniform vec2 looks;\n"      /* 1: several colours; 1: something is hot */
	"uniform mat4 projection;\n"
	"uniform mat4 toWorld;\n"
	"uniform vec2 pixel;\n"
	"uniform vec4 optics;\n"      /* index, foam, output linear, only depth */
	"uniform vec3 sunDir;\n"
	"uniform vec4 glow;\n"        /* the deep colour, how much it scatters */
	"uniform float radius;\n"
	"uniform vec3 lin;\n"
	"#ifdef CLINGS\n"
	"uniform sampler2D heights;\n"
	"#endif\n"
	"const float LRG_PI = 3.14159265;\n"
	LRG_ENV_GLSL
	"out vec4 finalColor;\n"
	"vec3 to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"
	"vec3 to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
	"vec3 scene(vec2 p) { vec3 c = texture(sceneTex, p).rgb; return optics.z > 0.5 ? c : to_linear(c); }\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return lin.z > 0.5 ? (lin.y - z) / lin.x : lin.y / (z + lin.x);\n"
	"}\n"
	"vec3 eye(vec2 p, float z) {\n"
	"    vec2 q = p * 2.0 - 1.0;\n"
	"    float w = lin.z > 0.5 ? 1.0 : z;\n"
	"    return vec3((q.x * w + (lin.z > 0.5 ? 0.0 : projection[2][0] * z)) / projection[0][0],\n"
	"                (q.y * w + (lin.z > 0.5 ? 0.0 : projection[2][1] * z)) / projection[1][1], -z);\n"
	"}\n"
	/* The smoothed skin of a puddle dips into what it lies on, where there are
	 * particles in front of that. */
	"#ifdef CLINGS\n"
	"float skin(vec2 p) { return texture(depths, p).r; }\n"
	"#else\n"
	"float skin(vec2 p) {\n"
	"    float z = texture(depths, p).r;\n"
	"    float ground = view_dist(texture(sceneDepth, p).r);\n"
	"    return ground < z && z < ground + radius && texture(amounts, p).a > 0.25 * radius ? ground * 0.9995 : z;\n"
	"}\n"
	"#endif\n"
	"vec3 side(vec3 here, vec2 d) {\n"
	"    float a = skin(uv + d);\n"
	"    float b = skin(uv - d);\n"
	"    vec3 p = eye(uv + d, a) - here;\n"
	"    vec3 q = here - eye(uv - d, b);\n"
	"    if (a <= 0.0) return b > 0.0 ? q : vec3(d, 0.0);\n"
	"    if (b <= 0.0) return p;\n"
	"    return abs(p.z) < abs(q.z) ? p : q;\n"
	"}\n"
	"void main() {\n"
	"    float z = skin(uv);\n"
	"    if (z <= 0.0) discard;\n"
	"    vec4 amount = texture(amounts, uv);\n"
	/* What light loses in the liquid shows every ball that it goes through,
	 * the more the stronger the colour: a few of them together there, too. */
	"#ifdef CLINGS\n"
	"    vec3 height = texture(heights, uv).rgb;\n"
	"    amount *= height.r / max(amount.a, 1e-9);\n"
	"#else\n"
	"    vec4 near_ = vec4(0.0);\n"
	"    for (int k = 0; k < 25; k++) {\n"
	"        vec2 o = vec2(float(k % 5) - 2.0, float(k / 5) - 2.0);\n"
	"        vec4 a = texture(amounts, uv + o * pixel * clamp(0.3 * radius * projection[1][1] / (lin.z > 0.5 ? 1.0 : z) / pixel.y * 0.5, 0.5, 12.0));\n"
	"        if (a.a > 0.0) near_ += vec4(a.rgb, 1.0) * exp(-0.35 * dot(o, o));\n"
	"    }\n"
	"    amount.rgb = near_.w > 0.0 ? near_.rgb / near_.w : amount.rgb;\n"
	"#endif\n"
	"    vec3 here = eye(uv, z);\n"
	"    vec4 c = projection * vec4(here, 1.0);\n"
	"    gl_FragDepth = clamp(c.z / c.w * 0.5 + 0.5, 0.0, 1.0);\n"
	"    if (view_dist(texture(sceneDepth, uv).r) < z) discard;\n"
	"    if (optics.w > 0.5) { finalColor = vec4(0.0); return; }\n"
	/* over a part of a ball: what is flat has not the grain of its particles */
	"    vec2 wide = pixel * clamp(0.25 * radius * projection[1][1] / (lin.z > 0.5 ? 1.0 : z) / pixel.y, 1.0, 6.0);\n"
	"    vec3 n = normalize(cross(side(here, vec2(wide.x, 0.0)), side(here, vec2(0.0, wide.y))));\n"
	"    vec3 v = normalize(lin.z > 0.5 ? vec3(0.0, 0.0, 1.0) : -here);\n"
	"    if (dot(n, v) < 0.0) n = -n;\n"
	"#ifdef CLINGS\n"
	/* at the rim of what is free a handful of particles say how steep it is:
	 * mirrors there would sparkle */
	"    n = normalize(n + v * max(0.4 * min(3.0 * height.b, 1.0) - dot(n, v), 0.0));\n"
	"#endif\n"
	"    vec4 thrown = texture(sprays, uv);\n"
	"    float spray = thrown.g / (2.0 * radius);\n"
	"    float metal = clamp(thrown.b / max(thrown.r, 1e-6), 0.0, 1.0);\n"
	/* seen through: bent by the front, by as much as there is liquid behind */
	"    vec3 bent = refract(-v, n, 1.0 / optics.x);\n"
	"    vec3 out_ = here + bent * min(amount.a, 1.0);\n"
	"    vec4 q = projection * vec4(out_, 1.0);\n"
	"    vec2 p = clamp(q.xy / q.w * 0.5 + 0.5, vec2(0.001), vec2(0.999));\n"
	"    if (view_dist(texture(sceneDepth, p).r) < z) {\n"
	/* something in front is there: go as near to it as can be, for the
	 * straight way beside the bent one would show things twice */
	"        vec2 good = uv;\n"
	"        for (int k = 0; k < 6; k++) {\n"
	"            vec2 m = 0.5 * (good + p);\n"
	"            if (view_dist(texture(sceneDepth, m).r) < z) p = m; else good = m;\n"
	"        }\n"
	"        p = good;\n"
	"    }\n"
	"    vec3 through = exp(-amount.rgb);\n"
	"    vec3 wn = normalize(mat3(toWorld) * n);\n"
	"    vec3 wv = normalize(mat3(toWorld) * v);\n"
	"    vec3 r = reflect(-wv, wn);\n"
	"    vec3 sky = mix(vec3(0.45, 0.52, 0.58), vec3(0.20, 0.33, 0.55), clamp(r.y, 0.0, 1.0)) * (r.y < 0.0 ? 0.5 : 1.0);\n"
	"    vec3 light = vec3(0.7);\n"
	"    if (lrg_env_active()) {\n"
	"        lrg_env_set_point((toWorld * vec4(here, 1.0)).xyz);\n"
	"        sky = lrg_env_specular(r, r, 0.02);\n"
	"        light = lrg_env_diffuse(wn) + 0.3;\n"
	"    }\n"
	"    float f0 = pow((optics.x - 1.0) / (optics.x + 1.0), 2.0);\n"
	"    float fresnel = f0 + (1.0 - f0) * pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 5.0);\n"
	"    float glint = pow(max(dot(r, -normalize(sunDir)), 0.0), 400.0) * 6.0;\n"
	"    vec3 deep = to_linear(glow.rgb);\n"
	"    if (looks.x > 0.5) {\n"
	/* the balls show in it: a few of them together */
	"        vec4 all_ = vec4(0.0);\n"
	"        for (int k = 0; k < 9; k++) {\n"
	"            vec2 o = vec2(float(k % 3) - 1.0, float(k / 3) - 1.0) * pixel * clamp(0.35 * radius * projection[1][1] / z / pixel.y * 0.5, 1.0, 12.0);\n"
	"            all_ += texture(tints, uv + o);\n"
	"        }\n"
	"        deep = all_.rgb / max(all_.a, 1e-6);\n"
	"    }\n"
	"    vec3 body = deep * light * (vec3(1.0) - through) * glow.a;\n"
	"    body *= 1.0 - metal;\n"
	"    fresnel = mix(fresnel, 0.75 + 0.25 * fresnel, metal);\n"
	"    vec3 color = mix(scene(p) * through + body, sky, fresnel) + vec3(1.0, 0.95, 0.85) * glint;\n"
	"    if (looks.y > 0.5) {\n"
	"        float t = 0.0;\n"
	"        float w = 0.0;\n"
	"        for (int k = 0; k < 9; k++) {\n"
	"            vec2 o = vec2(float(k % 3) - 1.0, float(k / 3) - 1.0) * pixel * clamp(0.35 * radius * projection[1][1] / z / pixel.y * 0.5, 1.0, 12.0);\n"
	"            float h = texture(heats, uv + o).r;\n"
	"            if (h > 0.0) { t += h; w += 1.0; }\n"
	"        }\n"
	"        t = t / max(w, 1.0) * 1000.0;\n"
	/* lrg_liquid_get_glow() */
	"        if (t > 800.0) color += vec3(1.0, 1.678, 3.885) * 6745690.0 / (exp(vec3(23587.0, 26160.0, 30942.0) / t) - 1.0) * (1.0 - fresnel) * (vec3(1.0) - through);\n"
	"    }\n"
	"    float foam = clamp(1.0 - exp(-spray * 3.0), 0.0, 1.0) * optics.y;\n"
	"    color = mix(color, vec3(0.85) * light, foam);\n"
	/* thin edges let the picture through */
	"#ifdef CLINGS\n"
	"    float cover = height.g;\n"
	"#else\n"
	"    float cover = smoothstep(0.0, 0.25, amount.a / radius);\n"
	"#endif\n"
	"    color = mix(scene(uv), color, cover);\n"
	"    finalColor = vec4(optics.z > 0.5 ? color : to_display(color), 1.0);\n"
	"}\n";

typedef struct
{
	guint fbo;
	guint color;
	guint depth;
} Target;

struct _LrgLiquidRenderer
{
	GObject  parent_instance;

	gfloat   smoothing;
	gfloat   foam;
	gfloat   sun[3];

	gconstpointer context;   /* whose the names below are */
	gboolean tried;
	gboolean ok;
	Shader   depth_shader;
	Shader   loss_shader;
	Shader   amount_shader;
	Shader   smooth_shader;
	Shader   shade_shader;
	Shader   tint_shader;
	Shader   heat_shader;
	gboolean cling_tried;    /* made for the first liquid that clings */
	gboolean cling_ok;
	gboolean clings;         /* what was drawn last does */
	Shader   thick_shader;
	Shader   form_shader;
	Shader   even_shader;
	Shader   lens_shader;    /* shade_shader for it */
	Target   thick;          /* how much of it there is, */
	guint    means;          /* and that times how far and how free it is */
	Target   heights;
	guint    vao;
	guint    screen_vao;
	guint    vbo;
	guint    vbo_room;
	guint    load_vbo;       /* what the particles carry */
	guint    load_room;
	gboolean loaded;
	gboolean colorful;
	gboolean glowing;
	gint     w;
	gint     h;
	Target   balls;
	Target   other;
	Target   amounts;
	Target   sprays;
	Target   tints;          /* made when there are several colours, */
	Target   heats;          /* or something is hot */
	SceneCopy scene;
	gboolean drawn;          /* the targets hold this frame's liquid */
};

G_DEFINE_FINAL_TYPE (LrgLiquidRenderer, lrg_liquid_renderer, G_TYPE_OBJECT)

static void
target_free (Target *t)
{
	if (t->fbo != 0)
		rlUnloadFramebuffer (t->fbo);
	if (t->color != 0)
		rlUnloadTexture (t->color);
	memset (t, 0, sizeof *t);
}

static gboolean
target_new (Target  *t,
            gint     w,
            gint     h,
            gint     format,
            gboolean with_depth)
{
	t->fbo = rlLoadFramebuffer ();
	t->color = rlLoadTexture (NULL, w, h, format, 1);
	if (t->fbo == 0 || t->color == 0)
		return FALSE;
	rlTextureParameters (t->color, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (t->color, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (t->color, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (t->color, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (t->fbo, t->color, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	if (with_depth)
	{
		t->depth = rlLoadTextureDepth (w, h, TRUE);
		rlFramebufferAttach (t->fbo, t->depth, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_RENDERBUFFER, 0);
	}
	return rlFramebufferComplete (t->fbo);
}

static void
drop_targets (LrgLiquidRenderer *self)
{
	/* rlUnloadFramebuffer takes the depth along, that of the scene too */
	target_free (&self->balls);
	target_free (&self->other);
	target_free (&self->amounts);
	target_free (&self->sprays);
	target_free (&self->tints);
	target_free (&self->heats);
	target_free (&self->heights);
	target_free (&self->thick);
	if (self->means != 0)
		rlUnloadTexture (self->means);
	self->means = 0;
	_lrg_scene_copy_free (&self->scene);
	self->w = self->h = 0;
	self->drawn = FALSE;
}

static gboolean
ensure_targets (LrgLiquidRenderer *self,
                gint               w,
                gint               h)
{
	guint active;

	if (self->w == w && self->h == h)
		return TRUE;
	drop_targets (self);
	active = rlGetActiveFramebuffer ();
	if (!target_new (&self->balls, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R32, TRUE) ||
	    !target_new (&self->other, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R32, FALSE) ||
	    !target_new (&self->amounts, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, FALSE) ||
	    !target_new (&self->sprays, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, FALSE))
	{
		drop_targets (self);
		rlBindFramebuffer (GL_FRAMEBUFFER_BIND, active);
		return FALSE;
	}
	rlBindFramebuffer (GL_FRAMEBUFFER_BIND, active);
	self->w = w;
	self->h = h;
	return TRUE;
}

/* What it had in a window that was closed went with that; only memory is left.
 * The names are forgotten, for in the next window they are others'. */
static void
forget (LrgLiquidRenderer *self)
{
	Shader * const shaders[] = { &self->depth_shader, &self->loss_shader, &self->amount_shader, &self->smooth_shader, &self->shade_shader,
		                     &self->tint_shader, &self->heat_shader };
	Shader * const clinging[] = { &self->thick_shader, &self->form_shader, &self->even_shader, &self->lens_shader };
	const Target   none = { 0, 0, 0 };
	guint          i;

	for (i = 0; i < G_N_ELEMENTS (shaders); i++)
	{
		/* where one did not compile it may be raylib's own */
		if (self->ok)
			MemFree (shaders[i]->locs);
		memset (shaders[i], 0, sizeof *shaders[i]);
	}
	for (i = 0; i < G_N_ELEMENTS (clinging); i++)
	{
		if (self->cling_ok)
			MemFree (clinging[i]->locs);
		memset (clinging[i], 0, sizeof *clinging[i]);
	}
	self->balls = self->other = self->amounts = self->sprays = self->tints = self->heats = self->thick = self->heights = none;
	self->means = 0;
	self->cling_tried = self->cling_ok = self->clings = FALSE;
	self->scene.fbo = self->scene.color = self->scene.depth = 0;
	self->scene.w = self->scene.h = 0;
	self->vao = self->screen_vao = 0;
	self->vbo = self->vbo_room = self->load_vbo = self->load_room = 0;
	self->w = self->h = 0;
	self->tried = self->ok = self->drawn = FALSE;
}

/* Whether its context is there. */
static gboolean
has_context (LrgLiquidRenderer *self)
{
	const gconstpointer now = _lrg_gpu_window_context ();

	if (now == NULL)
		return FALSE;
	if (self->context == now)
		return TRUE;
	forget (self);
	self->context = now;
	return TRUE;
}

static gboolean
ensure_shaders (LrgLiquidRenderer *self)
{
	if (!has_context (self))
		return FALSE;
	if (self->tried)
		return self->ok;
	self->tried = TRUE;
	self->depth_shader = lrg_glsl_load_shader (ball_vs, depth_fs);
	self->loss_shader = lrg_glsl_load_shader (ball_vs, loss_fs);
	self->amount_shader = lrg_glsl_load_shader (ball_vs, amount_fs);
	self->smooth_shader = lrg_glsl_load_shader (screen_vs, smooth_fs);
	self->shade_shader = lrg_glsl_load_shader (screen_vs, shade_fs);
	self->tint_shader = lrg_glsl_load_shader (ball_vs, tint_fs);
	self->heat_shader = lrg_glsl_load_shader (ball_vs, heat_fs);
	self->ok = self->tint_shader.id != rlGetShaderIdDefault () && self->heat_shader.id != rlGetShaderIdDefault () &&
	           self->depth_shader.id != rlGetShaderIdDefault () && self->loss_shader.id != rlGetShaderIdDefault () &&
	           self->amount_shader.id != rlGetShaderIdDefault () && self->smooth_shader.id != rlGetShaderIdDefault () &&
	           self->shade_shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("LrgLiquidRenderer: a shader did not compile");
	self->vao = rlLoadVertexArray ();
	self->screen_vao = rlLoadVertexArray ();
	return self->ok;
}

static gboolean
ensure_clinging (LrgLiquidRenderer *self)
{
	const gchar       *body = strchr (shade_fs, '\n') + 1;
	g_autofree gchar  *head = NULL;
	g_autofree gchar  *text = NULL;

	if (self->cling_tried)
		return self->cling_ok;
	self->cling_tried = TRUE;
	head = g_strndup (shade_fs, (gsize) (body - shade_fs));
	text = g_strconcat (head, "#define CLINGS\n", body, NULL);
	self->thick_shader = lrg_glsl_load_shader (thick_vs, thick_fs);
	self->form_shader = lrg_glsl_load_shader (screen_vs, form_fs);
	self->even_shader = lrg_glsl_load_shader (screen_vs, even_fs);
	self->lens_shader = lrg_glsl_load_shader (screen_vs, text);
	self->cling_ok = self->thick_shader.id != rlGetShaderIdDefault () && self->form_shader.id != rlGetShaderIdDefault () &&
	                 self->even_shader.id != rlGetShaderIdDefault () && self->lens_shader.id != rlGetShaderIdDefault ();
	if (!self->cling_ok)
		g_warning ("LrgLiquidRenderer: a shader for liquid that clings did not compile");
	return self->cling_ok;
}

/* Where thickness goes, with how far it is in a second picture. */
static gboolean
ensure_thick (LrgLiquidRenderer *self)
{
	if (self->heights.fbo != 0)
		return self->means != 0;
	if (!target_new (&self->heights, self->w, self->h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, FALSE) ||
	    !target_new (&self->thick, self->w, self->h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, FALSE))
		return FALSE;
	/* OpenGL ES may refuse to add up whole floats: halves are rougher, but drawn */
	self->means = rlLoadTexture (NULL, self->w, self->h, lrg_glsl_is_es () ? RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16 : RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	rlTextureParameters (self->means, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (self->means, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlFramebufferAttach (self->thick.fbo, self->means, RL_ATTACHMENT_COLOR_CHANNEL1, RL_ATTACHMENT_TEXTURE2D, 0);
	rlEnableFramebuffer (self->thick.fbo);
	rlActiveDrawBuffers (2);
	if (rlFramebufferComplete (self->thick.fbo))
		return TRUE;
	rlUnloadTexture (self->means);
	self->means = 0;
	return FALSE;
}

static void
set_float (Shader       shader,
           const gchar *name,
           gfloat       value)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), &value, SHADER_UNIFORM_FLOAT);
}

/* Binds a texture to a unit of its own. */
static void
set_texture (Shader       shader,
             const gchar *name,
             guint        texture,
             gint         unit)
{
	rlActiveTextureSlot (unit);
	rlEnableTexture (texture);
	rlSetUniform (GetShaderLocation (shader, name), &unit, RL_SHADER_UNIFORM_SAMPLER2D, 1);
	rlActiveTextureSlot (0);
}

/* The particles as vertices, one an instance; their number. */
static guint
bind_particles (LrgLiquidRenderer  *self,
                LrgLiquidParticles *particles)
{
	guint         n = 0;
	guint         buffer;
	gint          stride = 80;
	LrgGpuBuffer *on_card = lrg_liquid_particles_get_buffer (particles, &n);
	guint         i;

	if (on_card != NULL)
	{
		buffer = lrg_gpu_buffer_get_gl_id (on_card);
		/* they were in a window that is closed */
		if (buffer == 0)
			return 0;
	}
	else
	{
		const gfloat *q = lrg_liquid_particles_read (particles, &n);

		n /= 8;
		if (n == 0)
			return 0;
		if (self->vbo_room < n)
		{
			if (self->vbo != 0)
				rlUnloadVertexBuffer (self->vbo);
			self->vbo_room = n + n / 2;
			self->vbo = rlLoadVertexBuffer (NULL, (gint) (self->vbo_room * 32), TRUE);
		}
		rlUpdateVertexBuffer (self->vbo, q, (gint) (n * 32), 0);
		buffer = self->vbo;
		stride = 32;
	}
	rlEnableVertexArray (self->vao);
	rlEnableVertexBuffer (buffer);
	for (i = 0; i < 2; i++)
	{
		rlSetVertexAttribute (i, 4, RL_FLOAT, FALSE, stride, (gint) i * 16);
		rlEnableVertexAttribute (i);
		rlSetVertexAttributeDivisor (i, 1);
	}
	/* what each carries: beside the particles on the card, or read */
	{
		LrgGpuBuffer *loads = _lrg_liquid_particles_get_load_buffer (particles);
		guint         from = 0;

		self->loaded = FALSE;
		if (loads != NULL)
			from = lrg_gpu_buffer_get_gl_id (loads);
		else if (on_card == NULL)
		{
			guint         m;
			const gfloat *l = _lrg_liquid_particles_read_raw_loads (particles, &m);

			if (l != NULL && m == n * 8)
			{
				if (self->load_room < n)
				{
					if (self->load_vbo != 0)
						rlUnloadVertexBuffer (self->load_vbo);
					self->load_room = n + n / 2;
					self->load_vbo = rlLoadVertexBuffer (NULL, (gint) (self->load_room * 32), TRUE);
				}
				rlUpdateVertexBuffer (self->load_vbo, l, (gint) (n * 32), 0);
				from = self->load_vbo;
			}
		}
		if (from != 0)
			rlEnableVertexBuffer (from);
		for (i = 2; i < 4; i++)
		{
			if (from == 0)
			{
				rlDisableVertexAttribute (i);
				continue;
			}
			rlSetVertexAttribute (i, 4, RL_FLOAT, FALSE, 32, (gint) (i - 2) * 16);
			rlEnableVertexAttribute (i);
			rlSetVertexAttributeDivisor (i, 1);
		}
		self->loaded = from != 0;
	}
	rlDisableVertexBuffer ();
	rlDisableVertexArray ();
	return n;
}

static void
draw_balls (LrgLiquidRenderer  *self,
            Shader              shader,
            LrgLiquidParticles *particles,
            guint               n,
            Matrix              view,
            Matrix              projection,
            gfloat              radius,
            gfloat              scale)
{
	const gfloat screen[2] = { (gfloat) self->w, (gfloat) self->h };
	const gfloat lin[3] = { projection.m10, projection.m14, projection.m15 > 0.5f ? 1.0f : 0.0f };
	const gint   loaded = self->loaded ? 1 : 0;
	gfloat       colors[16];
	gfloat       deeps[16];
	gfloat       melts[16];
	gfloat       stains[12];
	gfloat       stain_deeps[12];
	gfloat       shiny[4];
	guint        i;
	guint        k;

	memset (colors, 0, sizeof colors);
	memset (deeps, 0, sizeof deeps);
	memset (melts, 0, sizeof melts);
	memset (stains, 0, sizeof stains);
	memset (stain_deeps, 0, sizeof stain_deeps);
	memset (shiny, 0, sizeof shiny);
	for (i = 0; i < 4; i++)
	{
		const LrgLiquid *l = lrg_liquid_particles_get_liquid (particles, i);

		for (k = 0; l != NULL && k < 3; k++)
		{
			/* half floats hold 65504: nothing is seen through a millimetre
			 * of this either way */
			colors[i * 4 + k] = MIN (l->absorption[k], 1e5f);
			deeps[i * 4 + k] = l->color[k];
		}
		if (l == NULL)
			continue;
		deeps[i * 4 + 3] = l->emissivity;
		melts[i * 4] = l->freezing_point;
		melts[i * 4 + 1] = l->freezing_range;
		melts[i * 4 + 2] = l->fusion_heat / l->heat_capacity;
		melts[i * 4 + 3] = l->emissivity > 0.0f ? l->temperature : 0.0f;
		shiny[i] = l->family == LRG_LIQUID_FAMILY_METAL ? 1.0f : 0.0f;
	}
	for (i = 0; i < LRG_LIQUID_PARTICLES_MAX_MATTERS; i++)
	{
		const LrgLiquidMatter *m = lrg_liquid_particles_get_matter (particles, i);

		for (k = 0; m != NULL && k < 3; k++)
		{
			stains[i * 4 + k] = m->absorption[k];
			stain_deeps[i * 4 + k] = m->color[k];
		}
	}
	rlEnableShader (shader.id);
	rlSetUniformMatrix (GetShaderLocation (shader, "view"), view);
	rlSetUniformMatrix (GetShaderLocation (shader, "projection"), projection);
	set_float (shader, "radius", radius);
	set_float (shader, "scale", scale);
	SetShaderValue (shader, GetShaderLocation (shader, "screen"), screen, SHADER_UNIFORM_VEC2);
	SetShaderValue (shader, GetShaderLocation (shader, "lin"), lin, SHADER_UNIFORM_VEC3);
	SetShaderValueV (shader, GetShaderLocation (shader, "colors"), colors, SHADER_UNIFORM_VEC4, 4);
	SetShaderValueV (shader, GetShaderLocation (shader, "deeps"), deeps, SHADER_UNIFORM_VEC4, 4);
	SetShaderValueV (shader, GetShaderLocation (shader, "melts"), melts, SHADER_UNIFORM_VEC4, 4);
	SetShaderValueV (shader, GetShaderLocation (shader, "stains"), stains, SHADER_UNIFORM_VEC4, 3);
	SetShaderValueV (shader, GetShaderLocation (shader, "stainDeeps"), stain_deeps, SHADER_UNIFORM_VEC4, 3);
	SetShaderValue (shader, GetShaderLocation (shader, "shiny"), shiny, SHADER_UNIFORM_VEC4);
	SetShaderValue (shader, GetShaderLocation (shader, "loaded"), &loaded, SHADER_UNIFORM_INT);
	rlEnableShader (shader.id);
	set_texture (shader, "sceneDepth", self->scene.depth, 1);
	rlEnableVertexArray (self->vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) n);
	rlDisableVertexArray ();
}

static void
draw_screen (LrgLiquidRenderer *self)
{
	rlEnableVertexArray (self->screen_vao);
	rlDrawVertexArray (0, 3);
	rlDisableVertexArray ();
}

/* The shading, or with @only_depth the depth of what was drawn last. */
static void
shade (LrgLiquidRenderer  *self,
       LrgLiquidParticles *particles,
       LrgLightSet        *lights,
       Matrix              view,
       Matrix              projection,
       gfloat              radius,
       gboolean            only_depth)
{
	const LrgLiquid *liquid = lrg_liquid_particles_get_liquid (particles, 0);
	LrgEnvironment  *env = lights != NULL ? lrg_light_set_get_environment (lights) : NULL;
	const Shader     shader = self->clings ? self->lens_shader : self->shade_shader;
	const gfloat     pixel[2] = { 1.0f / (gfloat) self->w, 1.0f / (gfloat) self->h };
	const gfloat     lin[3] = { projection.m10, projection.m14, projection.m15 > 0.5f ? 1.0f : 0.0f };
	gfloat           optics[4];
	gfloat           glow[4];
	gfloat           m[16];
	gfloat           inv[16];
	Matrix           back = view;
	gint             unit;

	m[0] = view.m0;  m[1] = view.m1;  m[2] = view.m2;   m[3] = view.m3;
	m[4] = view.m4;  m[5] = view.m5;  m[6] = view.m6;   m[7] = view.m7;
	m[8] = view.m8;  m[9] = view.m9;  m[10] = view.m10; m[11] = view.m11;
	m[12] = view.m12; m[13] = view.m13; m[14] = view.m14; m[15] = view.m15;
	if (lrg_math3d_invert (m, inv))
	{
		back.m0 = inv[0];   back.m1 = inv[1];   back.m2 = inv[2];   back.m3 = inv[3];
		back.m4 = inv[4];   back.m5 = inv[5];   back.m6 = inv[6];   back.m7 = inv[7];
		back.m8 = inv[8];   back.m9 = inv[9];   back.m10 = inv[10]; back.m11 = inv[11];
		back.m12 = inv[12]; back.m13 = inv[13]; back.m14 = inv[14]; back.m15 = inv[15];
	}
	optics[0] = MAX (liquid->refraction, 1.01f);
	optics[1] = self->foam;
	optics[2] = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1.0f : 0.0f;
	optics[3] = only_depth ? 1.0f : 0.0f;
	memcpy (glow, liquid->color, 3 * sizeof (gfloat));
	glow[3] = 1.0f;
	rlEnableShader (shader.id);
	rlSetUniformMatrix (GetShaderLocation (shader, "projection"), projection);
	rlSetUniformMatrix (GetShaderLocation (shader, "toWorld"), back);
	SetShaderValue (shader, GetShaderLocation (shader, "pixel"), pixel, SHADER_UNIFORM_VEC2);
	SetShaderValue (shader, GetShaderLocation (shader, "lin"), lin, SHADER_UNIFORM_VEC3);
	SetShaderValue (shader, GetShaderLocation (shader, "optics"), optics, SHADER_UNIFORM_VEC4);
	SetShaderValue (shader, GetShaderLocation (shader, "glow"), glow, SHADER_UNIFORM_VEC4);
	SetShaderValue (shader, GetShaderLocation (shader, "sunDir"), self->sun, SHADER_UNIFORM_VEC3);
	set_float (shader, "radius", radius);
	rlEnableShader (shader.id);
	set_texture (shader, "depths", self->balls.color, 1);
	set_texture (shader, "amounts", self->clings ? self->thick.color : self->amounts.color, 2);
	set_texture (shader, "sprays", self->sprays.color, 3);
	set_texture (shader, "sceneTex", self->scene.color, 4);
	set_texture (shader, "sceneDepth", self->scene.depth, 5);
	{
		const gfloat looks[2] = { self->tints.fbo != 0 && self->colorful ? 1.0f : 0.0f, self->heats.fbo != 0 && self->glowing ? 1.0f : 0.0f };

		/* a sampler has to have something, used or not */
		set_texture (shader, "tints", looks[0] > 0.0f ? self->tints.color : self->sprays.color, 6);
		set_texture (shader, "heats", looks[1] > 0.0f ? self->heats.color : self->sprays.color, 7);
		SetShaderValue (shader, GetShaderLocation (shader, "looks"), looks, SHADER_UNIFORM_VEC2);
		rlEnableShader (shader.id);
	}
	if (self->clings)
		set_texture (shader, "heights", self->heights.color, 0);
	unit = lrg_light_set_hook_unit_first ();
	lrg_environment_bind_private (env, shader.id, &unit);
	rlActiveTextureSlot (0);
	rlDisableColorBlend ();
	rlEnableDepthTest ();
	rlEnableDepthMask ();
	rlDisableBackfaceCulling ();
	draw_screen (self);
	rlEnableBackfaceCulling ();
	rlEnableColorBlend ();
}

/* From thickness to the distance of the surface: first how high it stands and
 * where it ends, then how far that is. */
static void
form (LrgLiquidRenderer *self,
      Matrix             projection,
      gfloat             radius)
{
	const Shader shader = self->form_shader;
	const gfloat pixel[2] = { 1.0f / (gfloat) self->w, 1.0f / (gfloat) self->h };
	const gfloat lin[3] = { projection.m10, projection.m14, projection.m15 > 0.5f ? 1.0f : 0.0f };
	gint         what;

	for (what = 0; what < 2; what++)
	{
		rlEnableFramebuffer (what == 0 ? self->heights.fbo : self->other.fbo);
		rlEnableShader (shader.id);
		SetShaderValue (shader, GetShaderLocation (shader, "pixel"), pixel, SHADER_UNIFORM_VEC2);
		SetShaderValue (shader, GetShaderLocation (shader, "lin"), lin, SHADER_UNIFORM_VEC3);
		SetShaderValue (shader, GetShaderLocation (shader, "what"), &what, SHADER_UNIFORM_INT);
		set_float (shader, "radius", radius);
		set_float (shader, "scaleY", projection.m5);
		rlEnableShader (shader.id);
		set_texture (shader, "depths", self->balls.color, 1);
		set_texture (shader, "amounts", self->thick.color, 2);
		set_texture (shader, "sceneDepth", self->scene.depth, 3);
		/* what is written to is not read from */
		set_texture (shader, "heights", what == 0 ? self->thick.color : self->heights.color, 4);
		set_texture (shader, "means", self->means, 5);
		draw_screen (self);
	}
}

/* Leaves no texture of ours on a unit raylib counts on. */
static void
clean_units (void)
{
	gint i;

	for (i = 7; i >= 1; i--)
	{
		rlActiveTextureSlot (i);
		rlDisableTexture ();
	}
	rlActiveTextureSlot (0);
	rlDisableTexture ();
	rlDisableShader ();
}

static void
lrg_liquid_renderer_finalize (GObject *object)
{
	LrgLiquidRenderer *self = LRG_LIQUID_RENDERER (object);

	lrg_liquid_renderer_release_gpu (self);
	/* its window is closed, or this is not the thread that draws */
	if (self->tried)
		forget (self);
	G_OBJECT_CLASS (lrg_liquid_renderer_parent_class)->finalize (object);
}

static void
lrg_liquid_renderer_class_init (LrgLiquidRendererClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_liquid_renderer_finalize;
}

static void
lrg_liquid_renderer_init (LrgLiquidRenderer *self)
{
	self->smoothing = 2.0f;
	self->foam = 0.5f;
	self->sun[0] = -0.4f;
	self->sun[1] = -0.8f;
	self->sun[2] = -0.4f;
}

LrgLiquidRenderer *
lrg_liquid_renderer_new (void)
{
	return g_object_new (LRG_TYPE_LIQUID_RENDERER, NULL);
}

void
lrg_liquid_renderer_set_smoothing (LrgLiquidRenderer *self,
                                   gfloat             cells)
{
	g_return_if_fail (LRG_IS_LIQUID_RENDERER (self));
	self->smoothing = CLAMP (cells, 0.0f, 20.0f);
}

void
lrg_liquid_renderer_set_foam (LrgLiquidRenderer *self,
                              gfloat             amount)
{
	g_return_if_fail (LRG_IS_LIQUID_RENDERER (self));
	self->foam = CLAMP (amount, 0.0f, 1.0f);
}

void
lrg_liquid_renderer_set_sun (LrgLiquidRenderer *self,
                             const gfloat      *direction)
{
	g_return_if_fail (LRG_IS_LIQUID_RENDERER (self));
	g_return_if_fail (direction != NULL);
	if (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2] > 1e-12f)
		memcpy (self->sun, direction, sizeof self->sun);
}

gboolean
lrg_liquid_renderer_draw (LrgLiquidRenderer  *self,
                          LrgLiquidParticles *particles,
                          LrgLightSet        *lights)
{
	const Matrix view = rlGetMatrixModelview ();
	const Matrix projection = rlGetMatrixProjection ();
	gfloat       cell;
	gfloat       radius;
	gfloat       scale;
	guint        source;
	guint        n;
	gboolean     metal;
	gint         w;
	gint         h;
	gint         i;

	g_return_val_if_fail (LRG_IS_LIQUID_RENDERER (self), FALSE);
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (particles), FALSE);
	self->drawn = FALSE;
	if (lrg_liquid_particles_get_count (particles) == 0 || !ensure_shaders (self))
		return FALSE;
	rlDrawRenderBatchActive ();
	w = rlGetFramebufferWidth ();
	h = rlGetFramebufferHeight ();
	source = rlGetActiveFramebuffer ();
	rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
	if (w <= 0 || h <= 0 || !ensure_targets (self, w, h))
		return FALSE;
	n = bind_particles (self, particles);
	if (n == 0)
		return FALSE;
	cell = lrg_liquid_particles_get_cell_size (particles);
	radius = 0.6f * cell;
	/* so that all balls together are as thick as the liquid is */
	scale = cell * cell * cell / LRG_LIQUID_PARTICLES_PER_CELL / (4.0f / 3.0f * (gfloat) G_PI * radius * radius * radius);

	if (!_lrg_scene_copy_take (&self->scene, source, w, h))
		return FALSE;

	self->clings = _lrg_liquid_particles_get_clings (particles) && ensure_clinging (self) && ensure_thick (self);

	rlDisableBackfaceCulling ();
	rlClearColor (0, 0, 0, 0);
	rlEnableFramebuffer (self->balls.fbo);
	rlEnableDepthTest ();
	rlEnableDepthMask ();
	rlDisableColorBlend ();
	rlClearScreenBuffers ();
	draw_balls (self, self->depth_shader, particles, n, view, projection, radius, scale);
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ADD_COLORS);
	rlEnableFramebuffer (self->clings ? self->thick.fbo : self->amounts.fbo);
	rlClearScreenBuffers ();
	draw_balls (self, self->clings ? self->thick_shader : self->loss_shader, particles, n, view, projection, radius, scale);
	rlEnableFramebuffer (self->sprays.fbo);
	rlClearScreenBuffers ();
	self->colorful = self->loaded || lrg_liquid_particles_get_liquid (particles, 1) != NULL;
	self->glowing = _lrg_liquid_particles_get_hottest (particles) > 800.0f;
	metal = FALSE;
	for (i = 0; i < 4; i++)
	{
		const LrgLiquid *l = lrg_liquid_particles_get_liquid (particles, (guint) i);

		metal |= l != NULL && l->family == LRG_LIQUID_FAMILY_METAL;
	}
	if (self->foam > 0.0f || metal)
		draw_balls (self, self->amount_shader, particles, n, view, projection, radius, scale);
	if (self->colorful && (self->tints.fbo != 0 || target_new (&self->tints, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, FALSE)))
	{
		rlEnableFramebuffer (self->tints.fbo);
		rlClearScreenBuffers ();
		draw_balls (self, self->tint_shader, particles, n, view, projection, radius, scale);
	}
	rlDisableColorBlend ();
	if (self->glowing && (self->heats.fbo != 0 || target_new (&self->heats, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R32, TRUE)))
	{
		rlEnableFramebuffer (self->heats.fbo);
		rlEnableDepthTest ();
		rlEnableDepthMask ();
		rlClearScreenBuffers ();
		draw_balls (self, self->heat_shader, particles, n, view, projection, radius, scale);
		rlDisableDepthTest ();
		rlDisableDepthMask ();
	}

	if (self->clings)
		form (self, projection, radius);
	/* what it stands out by lies in the other target now: an odd number brings it back */
	for (i = self->clings ? 1 : 0; i < 6 && (self->smoothing > 0.0f || self->clings); i++)
	{
		const Shader smoother = self->clings ? self->even_shader : self->smooth_shader;
		const gfloat pixel[2] = { i & 1 ? 0.0f : 1.0f / (gfloat) w, i & 1 ? 1.0f / (gfloat) h : 0.0f };

		rlEnableFramebuffer (i & 1 ? self->balls.fbo : self->other.fbo);
		rlEnableShader (smoother.id);
		SetShaderValue (smoother, GetShaderLocation (smoother, "pixel"), pixel, SHADER_UNIFORM_VEC2);
		set_float (smoother, "reach", self->smoothing * 0.5f * cell * projection.m5 * 0.5f * (gfloat) h);
		set_float (smoother, "radius", radius);
		rlEnableShader (smoother.id);
		set_texture (smoother, "depths", i & 1 ? self->other.color : self->balls.color, 1);
		draw_screen (self);
	}

	rlEnableFramebuffer (source);
	rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
	shade (self, particles, lights, view, projection, radius, FALSE);
	rlSetBlendMode (RL_BLEND_ALPHA);
	clean_units ();
	self->drawn = TRUE;
	return TRUE;
}

void
lrg_liquid_renderer_release_gpu (LrgLiquidRenderer *self)
{
	g_return_if_fail (LRG_IS_LIQUID_RENDERER (self));
	if (!has_context (self))
		return;
	drop_targets (self);
	if (self->tried)
	{
		UnloadShader (self->depth_shader);
		UnloadShader (self->loss_shader);
		UnloadShader (self->amount_shader);
		UnloadShader (self->smooth_shader);
		UnloadShader (self->shade_shader);
		UnloadShader (self->tint_shader);
		UnloadShader (self->heat_shader);
		if (self->cling_tried)
		{
			UnloadShader (self->thick_shader);
			UnloadShader (self->form_shader);
			UnloadShader (self->even_shader);
			UnloadShader (self->lens_shader);
		}
		rlUnloadVertexArray (self->vao);
		rlUnloadVertexArray (self->screen_vao);
	}
	if (self->vbo != 0)
		rlUnloadVertexBuffer (self->vbo);
	if (self->load_vbo != 0)
		rlUnloadVertexBuffer (self->load_vbo);
	self->load_vbo = self->load_room = 0;
	self->vbo = self->vbo_room = 0;
	self->tried = self->ok = FALSE;
	self->cling_tried = self->cling_ok = self->clings = FALSE;
}

/* ==========================================================================
 * LrgLiquidParticlesComponent
 * ========================================================================== */

struct _LrgLiquidParticlesComponent
{
	LrgComponent        parent_instance;

	gchar              *liquid;
	gfloat              size[3];
	gfloat              cell;
	guint               max;
	gfloat              min_fall;
	gboolean            bodies;
	gfloat              fill;
	gboolean            filled;
	gboolean            given;
	gboolean            failed;     /* to make particles, with these settings */
	LrgLiquidParticles *particles;
	LrgLiquidRenderer  *renderer;
	LrgLiquidFlow      *flow;
	guint64             serial;
	gfloat              min[3];
	gfloat              corner[3];
	GHashTable         *jets;       /* LrgLiquidSourceComponent -> number + 1 */
	GHashTable         *colliders;  /* body id -> number + 1 */
	LiquidWind          wind;
	gfloat              angles[2];      /* of walls and bodies; both 0: nothing clings */
	gboolean            blown;
	gboolean            open;
	gfloat              warmth[5];  /* temperature of it, then of the air and what goes there, and of walls */
	gboolean            warm_new;
	gchar              *names[LRG_LIQUID_PARTICLES_MAX_LIQUIDS];    /* the presets its liquids are, */
	gchar              *matters[LRG_LIQUID_PARTICLES_MAX_MATTERS];  /* and its matters */
	LrgWorld3D         *home;       /* weak: the level the box is in */
	LrgLiquidFloating  *floats;     /* the bodies it carries */
};

G_DEFINE_FINAL_TYPE (LrgLiquidParticlesComponent, lrg_liquid_particles_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_MAX,
	PROP_MIN_FALL,
	PROP_BODIES,
	PROP_SMOOTHING,
	PROP_FOAM,
	PROP_FILL,
	PROP_OPEN,
	PROP_ADVANCING,
	PROP_RECEDING,
	PROP_TEMPERATURE,
	PROP_AIR_TEMPERATURE,
	PROP_AIR_TRANSFER,
	PROP_WALL_TEMPERATURE,
	PROP_WALL_TRANSFER,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static void
ensure_particles (LrgLiquidParticlesComponent *self,
                  LrgEntity3D                 *entity)
{
	g_autoptr(LrgLiquid) liquid = NULL;
	g_autoptr(GError)    error = NULL;
	gfloat               cell;
	gfloat               p[3];
	guint                k;

	if (self->particles != NULL || self->failed || !(self->size[0] > 0.0f && self->size[1] > 0.0f && self->size[2] > 0.0f))
		return;
	liquid = lrg_liquid_new_preset (self->liquid);
	if (liquid == NULL)
		g_warning ("LrgLiquidParticlesComponent: there is no liquid '%s', it is water", self->liquid);
	lrg_entity3d_get_world_position (entity, p);
	for (k = 0; k < 3; k++)
	{
		self->min[k] = p[k] - 0.5f * self->size[k];
		self->corner[k] = p[k] + 0.5f * self->size[k];
	}
	cell = _lrg_liquid_particles_fit_cell (self->size, self->cell);
	if (cell > self->cell * 1.001f)
		g_warning ("LrgLiquidParticlesComponent: a box of %g x %g x %g m is worked on in cells of %g m, not %g", self->size[0],
		           self->size[1], self->size[2], cell, self->cell);
	self->particles = lrg_liquid_particles_new (liquid, self->min, self->size, cell, self->max, LRG_AIR_BACKEND_AUTO, NULL, &error);
	if (self->particles == NULL)
	{
		g_warning ("LrgLiquidParticlesComponent: %s", error->message);
		/* and not again in every frame */
		self->failed = TRUE;
	}
}

static void
follow_angles (LrgLiquidParticlesComponent *self)
{
	GHashTableIter iter;
	gpointer       value;

	if (self->particles == NULL || self->given)
		return;
	if (!(self->angles[0] > 0.0f))
	{
		if (_lrg_liquid_particles_get_clings (self->particles))
			_lrg_liquid_particles_stop_clinging (self->particles);
		return;
	}
	lrg_liquid_particles_set_wetting (self->particles, G_MAXUINT, self->angles[0], self->angles[1]);
	/* and the bodies that are in it already */
	g_hash_table_iter_init (&iter, self->colliders);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (GPOINTER_TO_UINT (value) != G_MAXUINT)
			lrg_liquid_particles_set_wetting (self->particles, GPOINTER_TO_UINT (value) - 1, self->angles[0], self->angles[1]);
}

/* The walls and floors, and falls, of the liquid component around it. */
static void
follow_flow (LrgLiquidParticlesComponent *self,
             LrgWorld3D                  *world,
             gboolean                    *out_wait)
{
	g_autoptr(GPtrArray) all = NULL;
	LrgAirSnapshot      *snapshot = NULL;
	LrgLiquidFlow       *flow = NULL;
	gfloat               nearest = G_MAXFLOAT;
	guint                i;

	if (self->given)
		return;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	/* the one whose box the middle of this one is in, or is least outside of */
	for (i = 0; i < all->len; i++)
	{
		LrgLiquidFlow *f = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));
		LrgEntity3D   *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		gfloat         size[3];
		gfloat         p[3];
		gfloat         away = 0.0f;
		guint          k;

		if (entity == NULL)
			continue;
		if (f == NULL)
		{
			/* its floors are still being read */
			g_object_get (g_ptr_array_index (all, i), "size-x", &size[0], NULL);
			*out_wait |= size[0] > 0.0f && lrg_component_get_enabled (g_ptr_array_index (all, i)) &&
			             lrg_entity3d_is_active_in_hierarchy (entity);
			continue;
		}
		g_object_get (g_ptr_array_index (all, i), "size-x", &size[0], "size-y", &size[1], "size-z", &size[2], NULL);
		lrg_entity3d_get_world_position (entity, p);
		for (k = 0; k < 3; k++)
			away = MAX (away, fabsf (0.5f * (self->min[k] + self->corner[k]) - p[k]) - 0.5f * size[k]);
		if (away < nearest)
		{
			nearest = away;
			flow = f;
		}
	}
	if (flow != self->flow)
	{
		g_set_object (&self->flow, flow);
		lrg_liquid_particles_set_flow (self->particles, flow, self->min_fall);
		self->serial = 0;
	}
	/* the sides are only the end of what is looked at, unless it is a tank */
	lrg_liquid_particles_set_open_sides (self->particles, flow != NULL ? LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN
	                                                      : self->open ? LRG_AIR_SIDE_ALL : LRG_AIR_SIDE_NONE);
	if (flow == NULL)
		return;
	snapshot = lrg_liquid_flow_get_snapshot (flow);
	if (lrg_air_snapshot_get_serial (snapshot) != self->serial)
	{
		gfloat lo[3];
		gfloat hi[3];

		if (self->serial == 0)
			lrg_liquid_particles_set_snapshot (self->particles, snapshot);
		/* only what changed, when that is near the box */
		else if (lrg_air_snapshot_get_changed_box (snapshot, self->serial, lo, hi) && lo[0] < self->corner[0] &&
		         hi[0] > self->min[0] && lo[1] < self->corner[1] && hi[1] > self->min[1] && lo[2] < self->corner[2] &&
		         hi[2] > self->min[2])
			_lrg_liquid_particles_change_walls (self->particles, snapshot, lo, hi);
		self->serial = lrg_air_snapshot_get_serial (snapshot);
	}
}

/* The number of a liquid, or a matter, that a source brings; the box's own for
 * no name, one there is no preset for, or one too many. */
static guint
number_of (LrgLiquidParticlesComponent *self,
           const gchar                 *name,
           gboolean                     matter)
{
	gchar     **names = matter ? self->matters : self->names;
	const guint most = matter ? LRG_LIQUID_PARTICLES_MAX_MATTERS : LRG_LIQUID_PARTICLES_MAX_LIQUIDS;
	guint       i;

	if (name == NULL || *name == '\0' || (!matter && g_strcmp0 (name, self->liquid) == 0))
		return matter ? G_MAXUINT : 0;
	for (i = matter ? 0 : 1; i < most; i++)
	{
		if (g_strcmp0 (names[i], name) == 0)
			return i;
		if (names[i] == NULL)
			break;
	}
	if (i < most)
	{
		g_autoptr(LrgLiquid)       liquid = matter ? NULL : lrg_liquid_new_preset (name);
		g_autoptr(LrgLiquidMatter) stuff = matter ? lrg_liquid_matter_new_preset (name) : NULL;

		if (liquid != NULL && lrg_liquid_particles_add_liquid (self->particles, liquid) == i)
		{
			names[i] = g_strdup (name);
			return i;
		}
		if (stuff != NULL && lrg_liquid_particles_add_matter (self->particles, stuff) == i)
		{
			names[i] = g_strdup (name);
			return i;
		}
	}
	return matter ? G_MAXUINT : 0;
}

static void
forget_names (LrgLiquidParticlesComponent *self)
{
	guint i;

	for (i = 0; i < LRG_LIQUID_PARTICLES_MAX_LIQUIDS; i++)
		g_clear_pointer (&self->names[i], g_free);
	for (i = 0; i < LRG_LIQUID_PARTICLES_MAX_MATTERS; i++)
		g_clear_pointer (&self->matters[i], g_free);
	self->warm_new = TRUE;
}

/* What the surroundings do; nothing is said while nobody asked for heat. */
static void
follow_warmth (LrgLiquidParticlesComponent *self)
{
	if (!self->warm_new)
		return;
	self->warm_new = FALSE;
	if (self->warmth[0] > 0.0f || self->warmth[2] > 0.0f || self->warmth[4] > 0.0f)
		lrg_liquid_particles_set_surroundings (self->particles, self->warmth[1], self->warmth[2], self->warmth[3], self->warmth[4]);
}

static void
follow_jets (LrgLiquidParticlesComponent *self,
             LrgWorld3D                  *world,
             gfloat                       delta)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	guint                i;

	/* what was taken out of the level gives nothing any more */
	g_hash_table_iter_init (&iter, self->jets);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (g_ptr_array_find (all, key, NULL))
			continue;
		lrg_liquid_particles_set_jet (self->particles, GPOINTER_TO_UINT (value) - 1, NULL, NULL);
		g_hash_table_iter_remove (&iter);
	}

	for (i = 0; i < all->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (all, i);
		LrgEntity3D  *entity = lrg_component_get_entity (c);
		gboolean      jet;
		gfloat        v[3];
		gfloat        p[3];
		gfloat        rate;
		gfloat        radius;
		gfloat        temperature;
		gfloat        volume;
		gfloat        matter_rate;
		gfloat        heat;
		gboolean      inside;
		g_autofree gchar *liquid = NULL;
		g_autofree gchar *matter = NULL;
		guint         number;
		guint         kind;

		g_object_get (c, "liquid", &liquid, "matter", &matter, "matter-rate", &matter_rate, "heat", &heat, "temperature", &temperature,
		              "volume", &volume, NULL);
		g_object_get (c, "jet", &jet, "rate", &rate, "radius", &radius, "velocity-x", &v[0], "velocity-y", &v[1], "velocity-z",
		              &v[2], NULL);
		if (entity == NULL)
			continue;
		number = GPOINTER_TO_UINT (g_hash_table_lookup (self->jets, c));
		lrg_entity3d_get_world_position (entity, p);
		inside = p[0] >= self->min[0] && p[1] >= self->min[1] && p[2] >= self->min[2] && p[0] <= self->corner[0] &&
		         p[1] <= self->corner[1] && p[2] <= self->corner[2];
		/* a hose that was carried out of the box gives its water elsewhere */
		if ((!jet || !inside) && number != 0)
			lrg_liquid_particles_set_jet (self->particles, number - 1, NULL, NULL);
		if (!inside || (!jet && !(matter_rate > 0.0f) && heat == 0.0f))
			continue;
		if (!lrg_component_get_enabled (c) || !lrg_entity3d_is_active_in_hierarchy (entity))
			rate = matter_rate = heat = 0.0f;
		/* the floors around the box have them, if there are any */
		if (!jet && self->flow != NULL)
			continue;
		if (matter_rate > 0.0f && (kind = number_of (self, matter, TRUE)) != G_MAXUINT)
			lrg_liquid_particles_give_matter (self->particles, p, MAX (radius, self->cell), kind, (gdouble) matter_rate * delta);
		if (heat != 0.0f)
			lrg_liquid_particles_give_heat (self->particles, p, MAX (radius, self->cell), (gdouble) heat * delta);
		if (!jet)
			continue;
		if (number == 0)
		{
			kind = number_of (self, liquid, FALSE);
			if (temperature > 0.0f)
				lrg_liquid_particles_set_added (self->particles, temperature, NULL);
			number = lrg_liquid_particles_add_jet (self->particles, kind, p, v, MAX (radius, 0.001f)) + 1;
			if (volume > 0.0f)
				lrg_liquid_particles_add_ball (self->particles, kind, p, cbrtf (0.75f * volume / (gfloat) G_PI), NULL);
			if (temperature > 0.0f)
				lrg_liquid_particles_set_added (self->particles, 0.0f, NULL);
			g_hash_table_insert (self->jets, g_object_ref (c), GUINT_TO_POINTER (number));
		}
		lrg_liquid_particles_set_jet (self->particles, number - 1, p, rate > 0.0f ? v : NULL);
	}
}

static void
stop_floating (LrgLiquidParticlesComponent *self)
{
	if (self->floats == NULL)
		return;
	if (self->particles != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->particles));
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

/* What does not move takes nothing from the flood. */
static void
let_go (LrgLiquidParticlesComponent *self)
{
	stop_floating (self);
	if (self->flow == NULL || self->particles == NULL)
		return;
	lrg_liquid_particles_set_flow (self->particles, NULL, 0.0f);
	g_clear_object (&self->flow);
}

/* Settings that make another box: the next update does. */
static void
drop_particles (LrgLiquidParticlesComponent *self)
{
	self->failed = FALSE;
	if (self->given || self->particles == NULL)
		return;
	let_go (self);
	g_clear_object (&self->particles);
	g_hash_table_remove_all (self->jets);
	g_hash_table_remove_all (self->colliders);
	self->blown = FALSE;
	self->filled = FALSE;
	forget_names (self);
}

static void
on_enabled (LrgLiquidParticlesComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

static gboolean
is_there (gpointer data)
{
	LrgEntity3D *entity = lrg_component_get_entity (data);

	return entity != NULL && lrg_component_get_enabled (data) && lrg_entity3d_is_active_in_hierarchy (entity);
}

static void
lrg_liquid_particles_component_world_exited (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	let_go (LRG_LIQUID_PARTICLES_COMPONENT (component));
}

/* The bodies of the physics that are in the box push the liquid, and it lifts
 * and carries them. */
static void
follow_bodies (LrgLiquidParticlesComponent *self,
               LrgWorld3D                  *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	g_autoptr(GArray) ids = NULL;
	GHashTableIter    iter;
	gpointer          key;
	gpointer          value;
	guint             i;

	if (self->floats != NULL && (!self->bodies || physics != self->floats->physics))
		stop_floating (self);
	if (physics == NULL || !self->bodies)
		return;
	if (self->floats == NULL)
	{
		self->floats = _lrg_liquid_floating_join (physics);
		lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->particles));
		_lrg_buoyancy_ask_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->particles), is_there, self);
	}
	ids = lrg_dynamics_world_get_body_ids (physics);
	for (i = 0; i < ids->len; i++)
	{
		const guint         id = g_array_index (ids, guint, i);
		LrgDynamicsBodyKind kind;
		LrgPhysicsShape    *shape;
		gfloat              lo[3];
		gfloat              hi[3];
		gfloat              m[16];
		guint               number;

		if (!lrg_dynamics_world_get_body_kind (physics, id, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		if (!lrg_dynamics_world_get_body_aabb (physics, id, lo, hi, NULL) || hi[0] < self->min[0] || hi[1] < self->min[1] ||
		    hi[2] < self->min[2] || lo[0] > self->corner[0] || lo[1] > self->corner[1] || lo[2] > self->corner[2])
			continue;
		shape = lrg_dynamics_world_get_shape (physics, id);
		lrg_dynamics_world_get_transform (physics, id, m, NULL);
		number = GPOINTER_TO_UINT (g_hash_table_lookup (self->colliders, GUINT_TO_POINTER (id)));
		if (number == 0)
		{
			number = shape != NULL ? lrg_liquid_particles_add_collider (self->particles, shape, m) : G_MAXUINT;
			if (number != G_MAXUINT && self->angles[0] > 0.0f)
				lrg_liquid_particles_set_wetting (self->particles, number, self->angles[0], self->angles[1]);
			/* G_MAXUINT is one the liquid cannot have */
			g_hash_table_insert (self->colliders, GUINT_TO_POINTER (id),
			                     GUINT_TO_POINTER (number == G_MAXUINT ? G_MAXUINT : number + 1));
		}
		else if (number != G_MAXUINT)
			lrg_liquid_particles_move_collider (self->particles, number - 1, m);
	}
	g_hash_table_iter_init (&iter, self->colliders);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		gfloat lo[3];
		gfloat hi[3];

		if (lrg_dynamics_world_get_body_aabb (physics, GPOINTER_TO_UINT (key), lo, hi, NULL) && hi[0] >= self->min[0] &&
		    hi[1] >= self->min[1] && hi[2] >= self->min[2] && lo[0] <= self->corner[0] && lo[1] <= self->corner[1] &&
		    lo[2] <= self->corner[2])
			continue;
		if (GPOINTER_TO_UINT (value) != G_MAXUINT)
			lrg_liquid_particles_remove_collider (self->particles, GPOINTER_TO_UINT (value) - 1);
		g_hash_table_iter_remove (&iter);
	}
}

/* What jets and waves gave the bodies: buoyancy knows only of liquid that
 * stands. */
static void
push_bodies (LrgLiquidParticlesComponent *self)
{
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;

	if (self->floats == NULL)
		return;
	g_hash_table_iter_init (&iter, self->colliders);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		LrgDynamicsWorld *physics = self->floats->physics;
		const guint       id = GPOINTER_TO_UINT (key);
		LrgDynBodyView    view;
		gfloat            m[16];
		gfloat            j[3];
		gfloat            t[3];
		gfloat            r[3];
		gfloat            size;
		guint             k;

		if (GPOINTER_TO_UINT (value) == G_MAXUINT || !lrg_liquid_particles_take_push (self->particles, GPOINTER_TO_UINT (value) - 1, j, t) ||
		    !lrg_dyn_world_view_body (physics, id, &view) || !lrg_dynamics_world_get_transform (physics, id, m, NULL))
			continue;
		size = sqrtf (j[0] * j[0] + j[1] * j[1] + j[2] * j[2]);
		/* hail on something that sleeps does not wake it */
		if (view.sleeping && size < 0.05f * view.mass)
			continue;
		for (k = 0; k < 3; k++)
			r[k] = view.com[k] - m[12 + k];
		t[0] -= r[1] * j[2] - r[2] * j[1];
		t[1] -= r[2] * j[0] - r[0] * j[2];
		t[2] -= r[0] * j[1] - r[1] * j[0];
		/* the news are some frames old: nothing gets faster than what hit it */
		if (size > 10.0f * view.mass)
			for (k = 0; k < 3; k++)
			{
				j[k] *= 10.0f * view.mass / size;
				t[k] *= 10.0f * view.mass / size;
			}
		(void) lrg_dynamics_world_apply_impulse (physics, id, j, view.com, NULL);
		(void) lrg_dynamics_world_apply_angular_impulse (physics, id, t, NULL);
	}
}

void
_lrg_liquid_particles_component_prepare (LrgLiquidParticlesComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D  *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	if (entity == NULL || world == NULL)
		return;
	if (self->home != world)
	{
		if (self->home != NULL)
			drop_particles (self);
		g_set_weak_pointer (&self->home, world);
	}
	ensure_particles (self, entity);
	if (self->particles != NULL && !self->given)
		_lrg_liquid_particles_prepare (self->particles);
}

static void
lrg_liquid_particles_component_late_update (LrgComponent *component,
                                            gfloat        delta)
{
	LrgLiquidParticlesComponent *self = LRG_LIQUID_PARTICLES_COMPONENT (component);
	LrgEntity3D                 *entity = lrg_component_get_entity (component);
	LrgWorld3D                  *world = lrg_component_get_world3d (component);

	gboolean                     wait = FALSE;
	gfloat                       speed;

	if (entity == NULL || world == NULL || !(delta > 0.0f))
		return;
	if (self->home != world)
	{
		if (self->home != NULL)
			drop_particles (self);
		g_set_weak_pointer (&self->home, world);
	}
	ensure_particles (self, entity);
	if (self->particles == NULL)
		return;
	if (!self->given)
	{
		if (!self->filled)
			follow_angles (self);
		follow_flow (self, world, &wait);
		if (wait && !self->filled)
			return;
		follow_warmth (self);
		follow_jets (self, world, delta);
		follow_bodies (self, world);
		if (!self->filled && self->fill > 0.0f)
		{
			const gfloat top[3] = { self->corner[0], self->min[1] + self->fill, self->corner[2] };

			if (self->warmth[0] > 0.0f)
				lrg_liquid_particles_set_added (self->particles, self->warmth[0], NULL);
			lrg_liquid_particles_add_box (self->particles, 0, self->min, top, NULL);
			lrg_liquid_particles_set_added (self->particles, 0.0f, NULL);
		}
		self->filled = TRUE;
	}
	if (_lrg_liquid_wind_take (&self->wind, world, &speed) != self->blown)
	{
		self->blown = !self->blown;
		lrg_liquid_particles_set_wind (self->particles, self->blown ? _lrg_liquid_wind_at : NULL, &self->wind, NULL);
	}
	_lrg_liquid_particles_set_offline (self->particles, _lrg_air_share_is_offline (world));
	lrg_liquid_particles_advance (self->particles, MIN (delta, 0.05f));
	push_bodies (self);
}

typedef struct
{
	LrgLiquidParticlesComponent *self;
} ParticlesDraw;

static void
particles_draw_free (gpointer data)
{
	g_object_unref (((ParticlesDraw *) data)->self);
	g_free (data);
}

static void
draw_particles (const LrgRenderItem *item,
                LrgRenderCategory    category,
                gpointer             pass_data)
{
	LrgLiquidParticlesComponent *self = ((ParticlesDraw *) item->user_data)->self;
	LrgWorld3DRenderer          *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet                 *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT)
		return;
	if (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer))
	{
		if (has_context (self->renderer) && self->renderer->drawn && rlGetFramebufferWidth () == self->renderer->w &&
		    rlGetFramebufferHeight () == self->renderer->h)
		{
			rlDrawRenderBatchActive ();
			rlColorMask (FALSE, FALSE, FALSE, FALSE);
			shade (self->renderer, self->particles, lights, rlGetMatrixModelview (), rlGetMatrixProjection (),
			       0.6f * lrg_liquid_particles_get_cell_size (self->particles), TRUE);
			rlColorMask (TRUE, TRUE, TRUE, TRUE);
			clean_units ();
		}
		return;
	}
	if (renderer != NULL)
	{
		gfloat sun[3];

		lrg_world3d_renderer_get_sun_direction (renderer, sun);
		lrg_liquid_renderer_set_sun (self->renderer, sun);
	}
	lrg_liquid_renderer_draw (self->renderer, self->particles, lights);
}

static void
lrg_liquid_particles_component_collect_render (LrgComponent  *component,
                                               LrgRenderList *list)
{
	LrgLiquidParticlesComponent *self = LRG_LIQUID_PARTICLES_COMPONENT (component);
	LrgEntity3D                 *entity = lrg_component_get_entity (component);
	LrgRenderItem                item;
	LrgBoundingBox3D             local;
	ParticlesDraw               *d;

	if (entity == NULL || self->particles == NULL || lrg_liquid_particles_get_count (self->particles) == 0)
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	local.min.x = self->given ? -1e6f : self->min[0];
	local.min.y = self->given ? -1e6f : self->min[1];
	local.min.z = self->given ? -1e6f : self->min[2];
	local.max.x = self->given ? 1e6f : self->corner[0];
	local.max.y = self->given ? 1e6f : self->corner[1];
	local.max.z = self->given ? 1e6f : self->corner[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED |
	                                   LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	/* after the liquid on the floors, which it falls into */
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x202u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (ParticlesDraw, 1);
	d->self = g_object_ref (self);
	item.draw_func = draw_particles;
	item.user_data = d;
	item.user_data_destroy = particles_draw_free;
	lrg_render_list_add (list, &item);
}

static void
lrg_liquid_particles_component_get_property (GObject    *object,
                                             guint       prop_id,
                                             GValue     *value,
                                             GParamSpec *pspec)
{
	LrgLiquidParticlesComponent *self = LRG_LIQUID_PARTICLES_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID: g_value_set_string (value, self->liquid); break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z: g_value_set_float (value, self->size[prop_id - PROP_SIZE_X]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_MAX: g_value_set_uint (value, self->max); break;
	case PROP_MIN_FALL: g_value_set_float (value, self->min_fall); break;
	case PROP_BODIES: g_value_set_boolean (value, self->bodies); break;
	case PROP_SMOOTHING: g_value_set_float (value, self->renderer->smoothing); break;
	case PROP_FOAM: g_value_set_float (value, self->renderer->foam); break;
	case PROP_ADVANCING:
	case PROP_RECEDING:
		g_value_set_float (value, self->angles[prop_id - PROP_ADVANCING]);
		break;
	case PROP_FILL: g_value_set_float (value, self->fill); break;
	case PROP_OPEN: g_value_set_boolean (value, self->open); break;
	case PROP_TEMPERATURE:
	case PROP_AIR_TEMPERATURE:
	case PROP_AIR_TRANSFER:
	case PROP_WALL_TEMPERATURE:
	case PROP_WALL_TRANSFER: g_value_set_float (value, self->warmth[prop_id - PROP_TEMPERATURE]); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_particles_component_set_property (GObject      *object,
                                             guint         prop_id,
                                             const GValue *value,
                                             GParamSpec   *pspec)
{
	LrgLiquidParticlesComponent *self = LRG_LIQUID_PARTICLES_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID:
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
		drop_particles (self);
		break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z:
		if (self->size[prop_id - PROP_SIZE_X] == g_value_get_float (value))
			break;
		self->size[prop_id - PROP_SIZE_X] = g_value_get_float (value);
		drop_particles (self);
		break;
	case PROP_CELL:
		if (self->cell == g_value_get_float (value))
			break;
		self->cell = g_value_get_float (value);
		drop_particles (self);
		break;
	case PROP_MAX:
		if (self->max == g_value_get_uint (value))
			break;
		self->max = g_value_get_uint (value);
		drop_particles (self);
		break;
	case PROP_MIN_FALL: self->min_fall = g_value_get_float (value); break;
	case PROP_BODIES: self->bodies = g_value_get_boolean (value); break;
	case PROP_SMOOTHING: lrg_liquid_renderer_set_smoothing (self->renderer, g_value_get_float (value)); break;
	case PROP_FOAM: lrg_liquid_renderer_set_foam (self->renderer, g_value_get_float (value)); break;
	case PROP_ADVANCING:
	case PROP_RECEDING:
		self->angles[prop_id - PROP_ADVANCING] = g_value_get_float (value);
		follow_angles (self);
		break;
	case PROP_FILL: self->fill = g_value_get_float (value); break;
	case PROP_OPEN: self->open = g_value_get_boolean (value); break;
	case PROP_TEMPERATURE:
	case PROP_AIR_TEMPERATURE:
	case PROP_AIR_TRANSFER:
	case PROP_WALL_TEMPERATURE:
	case PROP_WALL_TRANSFER:
		self->warmth[prop_id - PROP_TEMPERATURE] = g_value_get_float (value);
		self->warm_new = TRUE;
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_particles_component_finalize (GObject *object)
{
	LrgLiquidParticlesComponent *self = LRG_LIQUID_PARTICLES_COMPONENT (object);

	stop_floating (self);
	g_clear_weak_pointer (&self->home);
	if (self->blown)
		lrg_liquid_particles_set_wind (self->particles, NULL, NULL, NULL);
	_lrg_liquid_wind_clear (&self->wind);
	forget_names (self);
	g_free (self->liquid);
	g_clear_object (&self->particles);
	g_clear_object (&self->flow);
	g_clear_object (&self->renderer);
	g_hash_table_unref (self->jets);
	g_hash_table_unref (self->colliders);
	G_OBJECT_CLASS (lrg_liquid_particles_component_parent_class)->finalize (object);
}

static void
lrg_liquid_particles_component_class_init (LrgLiquidParticlesComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_liquid_particles_component_finalize;
	object_class->get_property = lrg_liquid_particles_component_get_property;
	object_class->set_property = lrg_liquid_particles_component_set_property;
	component_class->late_update = lrg_liquid_particles_component_late_update;
	component_class->collect_render = lrg_liquid_particles_component_collect_render;
	component_class->world_exited = lrg_liquid_particles_component_world_exited;

	/**
	 * LrgLiquidParticlesComponent:liquid:
	 *
	 * A preset of #LrgLiquid.
	 *
	 * Since: 0.36
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What it is", "water", rw);

	/**
	 * LrgLiquidParticlesComponent:size-x:
	 *
	 * Size of the box around the entity, m.  The box is made at the first
	 * update, and again, with nothing in it but #LrgLiquidParticlesComponent:fill,
	 * when this, the liquid or the cell is changed.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Size of the box", 0.0f, 1024.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:size-y:
	 *
	 * Its height.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Height of the box", 0.0f, 1024.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:size-z:
	 *
	 * Its depth.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Depth of the box", 0.0f, 1024.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:cell:
	 *
	 * Edge of a cell in metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cell", 0.001f, 1.0f, 0.04f, rw);

	/**
	 * LrgLiquidParticlesComponent:max-particles:
	 *
	 * The most there will be.
	 *
	 * Since: 0.36
	 */
	props[PROP_MAX] = g_param_spec_uint ("max-particles", NULL, "Most particles", 1, 16777216, 65536, rw);

	/**
	 * LrgLiquidParticlesComponent:min-fall:
	 *
	 * Falls of the flowing liquid at least this high, in metres, become
	 * particles.
	 *
	 * Since: 0.36
	 */
	props[PROP_MIN_FALL] = g_param_spec_float ("min-fall", NULL, "Least height of falls taken", 0.05f, 1000.0f, 0.3f, rw);

	/**
	 * LrgLiquidParticlesComponent:bodies:
	 *
	 * Whether moving bodies of the physics push it, and float, drift and sink
	 * in it.
	 *
	 * Since: 0.36
	 */
	props[PROP_BODIES] = g_param_spec_boolean ("bodies", NULL, "Bodies push it and float", TRUE, rw);

	/**
	 * LrgLiquidParticlesComponent:smoothing:
	 *
	 * lrg_liquid_renderer_set_smoothing().
	 *
	 * Since: 0.36
	 */
	props[PROP_SMOOTHING] = g_param_spec_float ("smoothing", NULL, "Cells the surface is smoothed over", 0.0f, 20.0f, 2.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:foam:
	 *
	 * lrg_liquid_renderer_set_foam().
	 *
	 * Since: 0.36
	 */
	props[PROP_FOAM] = g_param_spec_float ("foam", NULL, "How white spray is", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgLiquidParticlesComponent:advancing-angle:
	 *
	 * How the liquid wets walls and bodies: the contact angle in degrees before it
	 * moves on; 0: nothing clings, and all meets walls at a right angle.
	 *
	 * Since: 0.38
	 */
	props[PROP_ADVANCING] = g_param_spec_float ("advancing-angle", NULL, "Contact angle before it moves on, 0: does not cling", 0.0f, 180.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:receding-angle:
	 *
	 * The contact angle before it draws back; see
	 * lrg_liquid_particles_set_wetting().
	 *
	 * Since: 0.38
	 */
	props[PROP_RECEDING] = g_param_spec_float ("receding-angle", NULL, "Contact angle before it draws back", 0.0f, 180.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:fill:
	 *
	 * How high the box is full when the level begins, in metres from its
	 * bottom.
	 *
	 * Since: 0.36
	 */
	props[PROP_FILL] = g_param_spec_float ("fill", NULL, "Depth of liquid at the start", 0.0f, 1024.0f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:open:
	 *
	 * Whether what comes to a side of the box is gone.  Without it the box is a
	 * tank.  In the box of an #LrgLiquidComponent it does not count: there the
	 * sides are always open, and what leaves goes on over the floors.
	 *
	 * Since: 0.36
	 */
	props[PROP_OPEN] = g_param_spec_boolean ("open", NULL, "No walls at the sides of the box", FALSE, rw);

	/**
	 * LrgLiquidParticlesComponent:temperature:
	 *
	 * How warm what fills the box at the start is, in kelvin; 0: as its
	 * liquid's numbers are for.
	 *
	 * Since: 0.36
	 */
	props[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin, 0: the liquid's own", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:air-temperature:
	 *
	 * Of the air above it, in kelvin.
	 *
	 * Since: 0.36
	 */
	props[PROP_AIR_TEMPERATURE] = g_param_spec_float ("air-temperature", NULL, "Kelvin", 0.0f, 1e5f, 293.15f, rw);

	/**
	 * LrgLiquidParticlesComponent:air-transfer:
	 *
	 * Heat that goes into the air, W/(m2 K): some 5 to 10 in a still room; 0:
	 * none, and hot liquid does not shine it away either.
	 *
	 * Since: 0.36
	 */
	props[PROP_AIR_TRANSFER] = g_param_spec_float ("air-transfer", NULL, "W/(m2 K), 0: keeps its heat", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgLiquidParticlesComponent:wall-temperature:
	 *
	 * Of what is solid around it, in kelvin.
	 *
	 * Since: 0.36
	 */
	props[PROP_WALL_TEMPERATURE] = g_param_spec_float ("wall-temperature", NULL, "Kelvin", 0.0f, 1e5f, 293.15f, rw);

	/**
	 * LrgLiquidParticlesComponent:wall-transfer:
	 *
	 * Heat that goes into walls and floors, W/(m2 K): some 200 for stone; 0:
	 * none.
	 *
	 * Since: 0.36
	 */
	props[PROP_WALL_TRANSFER] = g_param_spec_float ("wall-transfer", NULL, "W/(m2 K), 0: keeps its heat", 0.0f, 1e6f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_liquid_particles_component_init (LrgLiquidParticlesComponent *self)
{
	_lrg_liquid_wind_init (&self->wind);
	self->liquid = g_strdup ("water");
	self->cell = 0.04f;
	self->max = 65536;
	self->min_fall = 0.3f;
	self->bodies = TRUE;
	self->warmth[1] = self->warmth[3] = 293.15f;
	self->renderer = lrg_liquid_renderer_new ();
	self->jets = g_hash_table_new_full (NULL, NULL, g_object_unref, NULL);
	self->colliders = g_hash_table_new (NULL, NULL);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgLiquidParticlesComponent *
lrg_liquid_particles_component_new (LrgLiquidParticles *particles)
{
	LrgLiquidParticlesComponent *self = g_object_new (LRG_TYPE_LIQUID_PARTICLES_COMPONENT, NULL);

	if (particles != NULL)
	{
		self->particles = g_object_ref (particles);
		self->given = TRUE;
	}
	return self;
}

LrgLiquidParticles *
lrg_liquid_particles_component_get_particles (LrgLiquidParticlesComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES_COMPONENT (self), NULL);
	return self->particles;
}

LrgLiquidRenderer *
lrg_liquid_particles_component_get_renderer (LrgLiquidParticlesComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES_COMPONENT (self), NULL);
	return self->renderer;
}

LrgBuoyancy *
lrg_liquid_particles_component_get_buoyancy (LrgLiquidParticlesComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES_COMPONENT (self), NULL);
	return self->floats != NULL ? self->floats->buoyancy : NULL;
}
