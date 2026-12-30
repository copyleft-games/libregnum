/* lrg-ground-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shaders of LrgGroundRenderer.  Not installed.
 */

#pragma once

#include "../graphics/lrg-glsl-private.h"

/* Where the ground ends and what lies around it goes on: a ragged line that both sides find
 * in the same way.  @c is in columns.  What it is made of repeats after 1024 of them, as
 * the map does.  The ground goes some 2 cm farther than the cut, as meshes around it are
 * coarser and lie a little higher or lower. */
#define GROUND_EDGE_GLSL \
	"float lrg_ground_hash(ivec2 p) {\n" \
	"    uvec2 q = uvec2(p & ivec2(1023)) * uvec2(1597334673u, 3812015801u);\n" \
	"    uint n = (q.x ^ q.y) * 1597334673u;\n" \
	"    n ^= n >> 15u;\n" \
	"    return float((n * 2246822519u) >> 8u) / 16777216.0;\n" \
	"}\n" \
	"float lrg_ground_noise(vec2 p) {\n" \
	"    vec2 b = floor(p);\n" \
	"    vec2 f = p - b;\n" \
	"    ivec2 i = ivec2(b);\n" \
	"    f = f * f * (3.0 - 2.0 * f);\n" \
	"    return mix(mix(lrg_ground_hash(i), lrg_ground_hash(i + ivec2(1, 0)), f.x),\n" \
	"               mix(lrg_ground_hash(i + ivec2(0, 1)), lrg_ground_hash(i + ivec2(1, 1)), f.x), f.y);\n" \
	"}\n" \
	"float lrg_ground_edge(vec2 c) {\n" \
	"    float t = 0.35 * lrg_ground_noise(c * 0.25) + 0.40 * lrg_ground_noise(c + 37.0) + 0.25 * lrg_ground_noise(c * 4.0);\n" \
	"    t = clamp((t - 0.30) * 2.4, 0.0, 1.0);\n" \
	"    return 0.72 - 0.55 * t * t;\n" \
	"}\n"

#define GROUND_CUT_GLSL \
	GROUND_EDGE_GLSL \
	"uniform sampler2D lrgGroundCut;\n" \
	"uniform vec4 lrgGroundCutAt;\n"        /* from draw space to columns: add x and z, times; and how far, m */ \
	"uniform vec2 lrgGroundCutEye;\n" \
	"bool lrg_ground_cut(vec3 p) {\n" \
	"    vec2 away = abs(p.xz - lrgGroundCutEye);\n" \
	"    if (lrgGroundCutAt.w <= 0.0 || max(away.x, away.y) >= lrgGroundCutAt.w) return false;\n" \
	"    vec2 c = (p.xz + lrgGroundCutAt.xy) * lrgGroundCutAt.z;\n" \
	"    return textureLod(lrgGroundCut, (c + 0.5) / 1024.0, 0.0).r > lrg_ground_edge(c);\n" \
	"}\n"

/* Places a vertex: a grid of 32 by 32 squares for each tile, and a wall down round it that
 * nobody sees but where two tiles are not equally fine. */
#define GROUND_PLACE_GLSL \
	"layout(location = 0) in vec3 grid;\n"          /* column, row, 1: down */ \
	"layout(location = 1) in vec4 tile;\n"          /* its corner in draw space, its place in the page */ \
	"layout(location = 2) in vec4 more;\n"          /* its corner in columns, whether all of it is drawn */ \
	"uniform sampler2D groundHeights;\n" \
	"uniform sampler2D groundSlopes;\n" \
	"uniform vec4 groundFrame;\n"                   /* m a cell, y of 0, flat from and to */ \
	"uniform vec3 groundEye;\n" \
	"out vec3 fragPosition;\n" \
	"out vec2 cell;\n" \
	"flat out vec4 slot;\n"                         /* its place in the page, its corner in columns */ \
	"flat out float whole;\n" \
	"vec3 ground_place() {\n" \
	"    ivec2 at = ivec2(tile.zw) + ivec2(grid.xy) + 1;\n" \
	"    float h = texelFetch(groundHeights, at, 0).r;\n" \
	"    float rises = texelFetch(groundSlopes, at, 0).b;\n" \
	"    vec2 p = tile.xy + grid.xy * groundFrame.x;\n" \
	"    float flat_way = more.z > 0.5 ? 0.0 : smoothstep(groundFrame.z, groundFrame.w, distance(p, groundEye.xz));\n" \
	"    h -= min(rises, 0.0) * flat_way;\n" \
	"    cell = grid.xy;\n" \
	"    slot = vec4(tile.zw, more.xy);\n" \
	"    whole = more.z;\n" \
	"    return vec3(p.x, h - groundFrame.y - grid.z * 3.0 * groundFrame.x, p.y);\n" \
	"}\n"

static const gchar ground_vs[] =
	LRG_GLSL_HEADER
	GROUND_PLACE_GLSL
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"void main() {\n"
	"    fragPosition = ground_place();\n"
	"    vec4 seen = view * vec4(fragPosition, 1.0);\n"
	/* a hair nearer than ground that lies at the same height */
	"    if (projection[3][3] < 0.5) seen.xyz *= 0.9998;\n"
	"    gl_Position = projection * seen;\n"
	"}\n";

#define GROUND_VARYINGS_GLSL \
	"in vec3 fragPosition;\n" \
	"in vec2 cell;\n" \
	"flat in vec4 slot;\n" \
	"flat in float whole;\n"

/* For shadow maps and for the depth before the picture. */
static const gchar ground_depth_fs[] =
	LRG_GLSL_HEADER
	GROUND_VARYINGS_GLSL
	GROUND_EDGE_GLSL
	"uniform sampler2D groundState;\n"
	"uniform mat4 view;\n"
	"uniform int groundPass;\n"                     /* 0 the depth before the picture, 1 a shadow map, 2 one of a lamp */
	"uniform vec4 groundLight;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    if (whole < 0.5 && textureLod(groundState, (slot.xy + cell + 1.5) / 512.0, 0.0).a <= lrg_ground_edge(slot.zw + cell) - 0.07) discard;\n"
	"    if (groundPass == 0) {\n"
	"        vec3 n = mat3(view) * normalize(cross(dFdy(fragPosition), dFdx(fragPosition)));\n"
	"        if (dot(n, (view * vec4(fragPosition, 1.0)).xyz) > 0.0) n = -n;\n"
	"        finalColor = vec4(n * 0.5 + 0.5, 1.0);\n"
	"    } else {\n"
	"        float d = groundPass == 2 ? length(fragPosition - groundLight.xyz) / groundLight.w : gl_FragCoord.z;\n"
	"        finalColor = vec4(d, 0.0, 0.0, 1.0);\n"
	"    }\n"
	"}\n";

/* How a soil looks at a place; for the ground and for what is thrown of it. */
#define GROUND_LOOKS_GLSL \
	"uniform sampler2DArray groundGrain;\n" \
	"uniform vec4 groundLookA[16];\n"               /* colour, roughness */ \
	"uniform vec4 groundLookB[16];\n"               /* torn, packed, wetness, relief */ \
	"uniform vec4 groundLookC[16];\n"               /* its grain, 1 / m, its picture or -1, 1 / m */ \
	"uniform vec4 groundLookD[16];\n"               /* clods, whether it glitters */ \
	"uniform float groundWet;\n"

/* The last piece of the picture's shader, after the library of lit shaders. */
static const gchar ground_shade_glsl[] =
	GROUND_EDGE_GLSL
	GROUND_LOOKS_GLSL
	"uniform sampler2D groundSlopes;\n"             /* slope x and z, m above nature, slope to the edge of its shadow */
	"uniform sampler2D groundSoils;\n"              /* soil, the one below, how much that shows, print */
	"uniform sampler2D groundState;\n"              /* loose to packed, light of the sky, hollow, done */
	"uniform sampler2D groundPrints;\n"             /* angle, along, across, half as wide and which */
	"uniform vec4 groundFrame;\n"
	"struct Soil { vec3 color; vec2 bump; float rough; float high; float occ; float film; };\n"
	/* a picture twice, larger and turned the second time, in patches: nothing is seen again */
	"vec4 ground_grain(float layer, float per, vec2 w, vec2 dx, vec2 dy, float patches) {\n"
	"    vec4 a = vec4(0.0), b = vec4(0.0);\n"
	"    if (patches < 0.98) a = textureGrad(groundGrain, vec3(w * per, layer), dx * per, dy * per);\n"
	"    if (patches > 0.02) {\n"
	"        mat2 m = mat2(0.6, 0.8, -0.8, 0.6);\n"
	"        float q = per * 0.83;\n"
	"        b = textureGrad(groundGrain, vec3(m * w * q + 0.37, layer), m * dx * q, m * dy * q);\n"
	"        b.xy = (b.xy - 0.498) * m + 0.498;\n"
	"    }\n"
	"    return mix(a, b, patches);\n"
	"}\n"
	"Soil ground_soil(int k, vec2 w, vec2 dx, vec2 dy, float state, float hollow, float fine, float patches) {\n"
	"    Soil s;\n"
	"    vec4 A = groundLookA[k], B = groundLookB[k], C = groundLookC[k], D = groundLookD[k];\n"
	"    float loose = clamp(-state, 0.0, 1.0), tight = clamp(state, 0.0, 1.0);\n"
	"    vec4 g = ground_grain(C.x, C.y, w, dx, dy, patches);\n"
	"    s.bump = (g.xy - 0.498) * 4.0 * B.w * (1.0 - 0.6 * tight);\n"
	"    s.high = g.z;\n"
	"    float tone = g.w;\n"
	"    float lumps = D.x * smoothstep(0.04, 0.5, loose + 0.25 * (g.z - 0.5));\n"
	"    if (lumps > 0.01) {\n"
	"        vec4 c = ground_grain(5.0, 0.909, w + 3.1, dx, dy, 1.0 - patches);\n"
	"        s.bump = mix(s.bump, (c.xy - 0.498) * 4.4 + 0.35 * s.bump, lumps);\n"
	"        s.high = mix(s.high, c.z, lumps);\n"
	"        tone = mix(tone, 0.6 * c.w + 0.4 * tone, lumps);\n"
	"    }\n"
	"    s.color = A.rgb;\n"
	"    if (C.z >= 0.0) s.color *= lrg_to_linear(textureGrad(groundGrain, vec3(w * C.w, C.z), dx * C.w, dy * C.w).rgb);\n"
	/* no two stones are of one rock */
	"    if (D.z > 0.0) s.color *= mix(vec3(0.93, 0.98, 1.06), vec3(1.10, 1.0, 0.86), fract(tone * 7.3));\n"
	"    s.color *= (mix(0.66, 0.34, D.z) + mix(0.68, 1.25, D.z) * tone) * mix(1.0, B.x, loose) * mix(1.0, B.y, tight);\n"
	/* between crumbs it is dark */
	"    s.occ = mix(1.0, 0.55 + 0.6 * s.high, clamp(B.w, 0.0, 1.0) * mix(1.0, 0.5, tight));\n"
	/* water: what lies low has more */
	"    float wet = clamp(max(B.z, groundWet) * (0.75 + 0.35 * (1.0 - s.high)) + 0.25 * B.z * (hollow - 0.5) * 2.0, 0.0, 1.0);\n"
	"    s.color *= mix(1.0, 0.52, wet);\n"
	"    s.rough = mix(A.w, 0.34, wet * wet);\n"
	"    s.film = smoothstep(0.72, 1.0, wet * (0.72 + 0.45 * hollow) + 0.16 * (0.5 - s.high) + 0.14 * (fine - 0.5));\n"
	"    s.rough = mix(s.rough, 0.10, s.film);\n"
	"    s.color *= 1.0 - 0.30 * s.film;\n"
	"    s.bump *= 1.0 - 0.88 * s.film;\n"
	"    if (D.y > 0.0) {\n"
	/* snow: light goes in and comes out blue where it had a long way, and some crystals flash */
	"        s.occ = mix(s.occ, 1.0, 0.7);\n"
	"        s.rough = mix(s.rough, 0.25, D.y * step(0.93, g.w));\n"
	"    }\n"
	"    return s;\n"
	"}\n"
	/* how deep a tread presses at a place, 0 to 1; both ways in m, @half_wide too */
	"float ground_tread(int kind, float a, float x, float half_wide) {\n"
	"    float b = 0.004;\n"
	"    float side = abs(x);\n"
	"    float h = 1.0;\n"
	"    if (kind == 1) {\n"
	"        float rib = half_wide * 0.4;\n"
	"        float r = abs(fract(x / rib + 0.5) - 0.5) * rib;\n"
	"        h = smoothstep(b * 0.8, b * 2.2, r);\n"
	"        float cut = abs(fract((a + x * 0.35 * sign(x)) / 0.03) - 0.5) * 0.03;\n"
	"        h *= side > 0.62 * half_wide ? smoothstep(0.001, 0.005, cut) : 0.75 + 0.25 * smoothstep(0.0005, 0.002, cut);\n"
	"    } else if (kind == 2) {\n"
	"        float row = half_wide * 0.5;\n"
	"        float n = floor(x / row + 0.5);\n"
	"        float u = (x / row + 0.5 - n) * row;\n"
	"        float t = a / 0.06 + n * 0.5 + 0.18 * sin(n * 2.4);\n"
	"        float v = (t - floor(t)) * 0.06;\n"
	"        float d = min(min(u, row - u), min(v, 0.06 - v) - 0.10 * abs(u - 0.5 * row));\n"
	"        h = smoothstep(b * 0.9, b * 2.6, d);\n"
	"    } else if (kind == 3) {\n"
	"        float t = (a + side * 0.8 + (x > 0.0 ? 0.1 : 0.0)) / 0.2;\n"
	"        float v = abs(t - floor(t) - 0.5) * 0.2;\n"
	"        h = (1.0 - smoothstep(0.024, 0.040, v)) * smoothstep(-0.01, 0.01, side - 0.04);\n"
	"    } else if (kind == 4) {\n"
	"        float t = a / 0.15;\n"
	"        float v = abs(t - floor(t) - 0.5) * 0.15;\n"
	"        h = 1.0 - smoothstep(0.016, 0.034, v);\n"
	"    }\n"
	"    return h * (1.0 - smoothstep(half_wide - 0.018, half_wide, side));\n"
	"}\n"
	/* the print here: its slope, and how deep */
	"vec3 ground_print(ivec2 corner, vec2 f, float sharp) {\n"
	"    float best = 0.0;\n"
	"    vec4 r = vec4(0.0);\n"
	"    vec2 to = vec2(0.0);\n"
	"    float deep = 0.0;\n"
	"    for (int i = 0; i < 4; i++) {\n"
	"        ivec2 o = ivec2(i & 1, i >> 1);\n"
	"        float d = texelFetch(groundSoils, corner + o, 0).a;\n"
	"        if (d <= 0.0) continue;\n"
	"        vec4 p = texelFetch(groundPrints, corner + o, 0);\n"
	"        vec2 way = vec2(cos(p.x), sin(p.x));\n"
	"        vec2 e = (f - vec2(o)) * groundFrame.x;\n"
	"        vec2 at = vec2(p.y + dot(e, way), p.z + e.y * way.x - e.x * way.y);\n"
	"        float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y) + 0.001;\n"
	"        if (abs(at.y) >= fract(p.w) || w <= best) continue;\n"
	"        best = w;\n"
	"        r = vec4(way, p.w, 0.0);\n"
	"        to = at;\n"
	"        deep = d * 0.05;\n"
	"    }\n"
	"    if (best <= 0.0) return vec3(0.0);\n"
	"    int kind = int(floor(r.z));\n"
	"    float half_wide = fract(r.z);\n"
	"    const float e = 0.0015;\n"
	"    float h = ground_tread(kind, to.x, to.y, half_wide);\n"
	"    float a = ground_tread(kind, to.x + e, to.y, half_wide) - ground_tread(kind, to.x - e, to.y, half_wide);\n"
	"    float x = ground_tread(kind, to.x, to.y + e, half_wide) - ground_tread(kind, to.x, to.y - e, half_wide);\n"
	"    vec2 s = -deep * vec2(a, x) / (2.0 * e);\n"
	"    s /= sqrt(1.0 + 0.35 * dot(s, s));\n"
	"    return vec3(r.x * s.x - r.y * s.y, r.y * s.x + r.x * s.y, h * min(deep / 0.012, 1.0)) * sharp;\n"
	"}\n"
	"void main() {\n"
	"    vec2 uv = (slot.xy + cell + 1.5) / 512.0;\n"
	"    vec4 state = textureLod(groundState, uv, 0.0);\n"
	"    vec2 col = slot.zw + cell;\n"
	"    if (whole < 0.5 && state.a <= lrg_ground_edge(col) - 0.07) discard;\n"
	"    vec4 slope = textureLod(groundSlopes, uv, 0.0);\n"
	"    vec2 w = col * groundFrame.x;\n"
	"    vec2 dx = dFdx(w), dy = dFdy(w);\n"
	"    float wide = max(length(dx), length(dy));\n"
	"    float n1 = lrg_ground_noise(w * 1.7), n2 = lrg_ground_noise(w * 5.3 + 9.0), n3 = lrg_ground_noise(w * 19.0 + 3.0);\n"
	"    float patches = smoothstep(0.38, 0.62, 0.6 * n1 + 0.4 * n2);\n"
	/* which soils: from the four columns round a place that wanders a little */
	/* on a wall the grain lies in the wall; where the two meet, meets nothing straight */
	"    vec3 ng = normalize(vec3(-slope.x, 1.0, -slope.y));\n"
	"    vec3 t1 = vec3(1.0, 0.0, 0.0), t2 = vec3(0.0, 0.0, 1.0);\n"
	"    vec2 at = w;\n"
	"    bool wall = length(slope.xy) > 1.0 + 0.7 * (n3 - 0.5);\n"
	"    bool along_x = abs(slope.y) > abs(slope.x);\n"
	"    vec2 at_x = vec2(w.x, fragPosition.y + 0.37 * w.y), at_z = vec2(w.y, fragPosition.y + 0.37 * w.x);\n"
	"    vec2 wx = dFdx(along_x ? at_x : at_z), wy = dFdy(along_x ? at_x : at_z);\n"
	"    if (wall) {\n"
	"        at = along_x ? at_x : at_z;\n"
	/* a pixel beside one of another side has the difference of two worlds */
	"        dx = clamp(wx, vec2(-3.0 * wide - 0.002), vec2(3.0 * wide + 0.002));\n"
	"        dy = clamp(wy, vec2(-3.0 * wide - 0.002), vec2(3.0 * wide + 0.002));\n"
	"        t1 = along_x ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);\n"
	"        t1 = normalize(t1 - ng * dot(ng, t1));\n"
	"        t2 = normalize(vec3(0.0, 1.0, 0.0) - ng * ng.y);\n"
	"    }\n"
	"    vec2 q = cell + 0.85 * vec2(n3 + 0.6 * n2 - 0.8, lrg_ground_noise(w * 17.0 + 40.0) + 0.6 * lrg_ground_noise(w * 6.1 + 70.0) - 0.8);\n"
	"    q = clamp(q, vec2(-1.0), vec2(32.999));\n"
	"    ivec2 c0 = ivec2(floor(q));\n"
	"    vec2 f = q - vec2(c0);\n"
	"    ivec2 base = ivec2(slot.xy) + 1 + c0;\n"
	"    float have[2];\n"
	"    int first = -1, second = -1;\n"
	"    int id[8];\n"
	"    float part[8];\n"
	"    for (int i = 0; i < 4; i++) {\n"
	"        ivec2 o = ivec2(i & 1, i >> 1);\n"
	"        vec4 t = texelFetch(groundSoils, base + o, 0);\n"
	"        float k = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);\n"
	"        id[i] = int(t.r * 255.0 + 0.5);\n"
	"        id[i + 4] = int(t.g * 255.0 + 0.5);\n"
	"        part[i] = k * (1.0 - t.b);\n"
	"        part[i + 4] = k * t.b;\n"
	"    }\n"
	"    have[0] = 0.0; have[1] = 0.0;\n"
	"    for (int i = 0; i < 8; i++) {\n"
	"        float sum = 0.0;\n"
	"        for (int k = 0; k < 8; k++) if (id[k] == id[i]) sum += part[k];\n"
	"        if (id[i] == first || id[i] == second) continue;\n"
	"        if (sum > have[0]) { second = first; have[1] = have[0]; first = id[i]; have[0] = sum; }\n"
	"        else if (sum > have[1]) { second = id[i]; have[1] = sum; }\n"
	"    }\n"
	"    float loose = (state.r * 255.0 - 128.0) / 127.0;\n"
	/* a berm runs out in single crumbs, it has no border */
	"    if (loose < 0.0) loose *= smoothstep(0.0, 0.028, abs(slope.b) + 0.022 * (0.5 * n2 + 0.5 * n3) - 0.010);\n"
	"    loose += 0.10 * (n2 - 0.5);\n"
	"    Soil s = ground_soil(clamp(first, 0, 15), at, dx, dy, loose, state.b, n3, patches);\n"
	"    if (second >= 0 && have[1] > 0.01) {\n"
	"        Soil t = ground_soil(clamp(second, 0, 15), at, dx, dy, loose, state.b, n3, patches);\n"
	/* what stands higher of the two shows first */
	"        float b = have[1] / (have[0] + have[1]);\n"
	"        float m = smoothstep(-0.13, 0.13, (b - 0.5) * 1.25 + 0.42 * (t.high - s.high));\n"
	"        s.color = mix(s.color, t.color, m);\n"
	"        s.bump = mix(s.bump, t.bump, m);\n"
	"        s.rough = mix(s.rough, t.rough, m);\n"
	"        s.occ = mix(s.occ, t.occ, m);\n"
	"        s.film = mix(s.film, t.film, m);\n"
	"    }\n"
	"    s.color *= 0.90 + 0.20 * (0.6 * n1 + 0.4 * lrg_ground_noise(w * 0.31 + 5.0));\n"
	/* the print, for as long as a pixel is finer than it */
	"    float sharp = 1.0 - smoothstep(0.006, 0.022, wide);\n"
	"    vec3 print = vec3(0.0);\n"
	"    if (sharp > 0.0 && !wall) {\n"
	"        ivec2 pc = ivec2(floor(min(cell, vec2(31.999))));\n"
	"        print = ground_print(ivec2(slot.xy) + 1 + pc, cell - vec2(pc), sharp);\n"
	"    }\n"
	"    s.bump = s.bump * (1.0 - 0.55 * print.z) + print.xy;\n"
	"    s.color *= 1.0 - 0.13 * print.z;\n"
	/* no film of water stands on a slope */
	"    vec3 n = wall ? normalize(ng - 1.3 * (t1 * s.bump.x + t2 * s.bump.y)) : normalize(vec3(-slope.x - s.bump.x, 1.0, -slope.y - s.bump.y));\n"
	"    LrgSurface surface;\n"
	"    surface.albedo = vec4(s.color, 1.0);\n"
	"    surface.normal = n;\n"
	"    surface.metallic = 0.0;\n"
	"    surface.roughness = clamp(s.rough + 0.5 * s.film * smoothstep(0.10, 0.45, length(slope.xy)), 0.05, 1.0);\n"
	/* the sky is brighter where the sun is: in the shade too one side is lighter */
	"    float sky = dot(n, normalize(vec3(-sunDirection.x, 1.0, -sunDirection.z)));\n"
	"    surface.occlusion = s.occ * state.g * (0.45 + 0.62 * clamp(0.5 + 0.5 * sky, 0.0, 1.0));\n"
	"    surface.emission = vec3(0.0);\n"
	/* what stands between it and the sun nearby, finer than a shadow map has it */
	"    float level = max(length(sunDirection.xz), 1e-4);\n"
	"    float sun = -sunDirection.y / level;\n"
	"    float soft = 0.02 + 0.06 * sun;\n"
	"    groundSun = slope.a > 0.0 ? smoothstep(-soft, soft, sun - slope.a + 0.02) : 1.0;\n"
	"    finalColor = lrg_light_surface(fragPosition, ng, w, surface);\n"
	"}\n";
