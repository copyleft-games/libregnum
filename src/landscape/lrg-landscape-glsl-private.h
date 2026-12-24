/* lrg-landscape-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shaders of LrgLandscapeComponent.  Every kind of thing is a function
 * that places a vertex,
 *
 *   void land_place(out vec3 p, out vec3 n, out vec2 uv, out vec4 data),
 *
 * used by three programs, so that the depth prepass, the shadow maps and the
 * picture agree.  Not installed.
 */

#pragma once

#include <glib.h>
#include "../graphics/lrg-glsl-private.h"

/* the ground's height; keep in step with _lrg_land_height() */
#define LAND_HEIGHT_GLSL \
    "uniform sampler2D landHeights;\n" \
    "uniform sampler2D landFine;\n" \
    "uniform vec4 landGrid;\n"        /* half side, cell, samples, half side of the finer middle */ \
    "uniform vec3 landOrigin;\n" \
    "uniform vec3 landEye;\n" \
    "uniform float landTime;\n" \
    "float landHeight(vec2 w) {\n" \
    "    float h = textureLod(landHeights, ((w + landGrid.x) / landGrid.y + 0.5) / landGrid.z, 0.0).r;\n" \
    "    float far = max(abs(w.x), abs(w.y));\n" \
    "    if (far < landGrid.w) {\n" \
    "        float f = textureLod(landFine, ((w + landGrid.w) * 4.0 + 0.5) / 1024.0, 0.0).r;\n" \
    "        h = mix(h, f, 1.0 - smoothstep(landGrid.w - 16.0, landGrid.w - 1.0, far));\n" \
    "    }\n" \
    "    return h;\n" \
    "}\n"

/* ==========================================================================
 * The ground
 * ========================================================================== */

#define LAND_GROUND_PLACE_GLSL \
    LAND_HEIGHT_GLSL \
    "layout(location = 10) in vec4 landNode;\n"      /* corner, size, how coarse at least */ \
    "layout(location = 11) in vec4 landMorph;\n"     /* where it begins and ends to be the coarser one */ \
    "void land_place(out vec3 p, out vec3 n, out vec2 uv, out vec4 data) {\n" \
    "    vec2 g = vertexPosition.xy;\n" \
    "    float cell = landNode.z / 32.0;\n" \
    "    vec2 w = landNode.xy + g * cell;\n" \
    "    float d = distance(w + landOrigin.xz, landEye.xz);\n" \
    "    float k = max(clamp((d - landMorph.x) / (landMorph.y - landMorph.x), 0.0, 1.0), landNode.w);\n" \
    "    w -= mod(g, 2.0) * k * cell;\n" \
    "    p = vec3(w.x, landHeight(w), w.y) + landOrigin;\n" \
    "    n = vec3(0.0, 1.0, 0.0);\n" \
    "    uv = w;\n" \
    "    data = vec4(0.0);\n" \
    "}\n"

/* The normal of the ground at @w, and its materials. */
#define LAND_MAPS_GLSL \
    "uniform sampler2D landMap;\n" \
    "uniform sampler2D landSplat;\n" \
    "uniform sampler2D landTint;\n" \
    "uniform sampler2D landRoad;\n" \
    "uniform vec4 landLines;\n"       /* half a road, its shoulder, half a stream, a path */ \
    "vec2 land_uv(vec2 w) { return ((w + landGrid.x) / landGrid.y + 0.5) / landGrid.z; }\n" \
    /* A signed distance from a line in a channel of @map, @zero there and
     * @scale units to 1.  Beyond the end of a line, or half way to another, the
     * sign flips between samples that are far from any: only where two of them
     * are no further apart than they say has the line come through.  Elsewhere
     * the distance has no sign.  Keep in step with lrg-landscape-trace.c. */ \
    "float land_side(sampler2D map, vec2 uv, int channel, float zero, float scale) {\n" \
    "    vec2 at = uv * landGrid.z - 0.5, f = fract(at);\n" \
    "    ivec2 c = ivec2(floor(at)), most = ivec2(int(landGrid.z) - 1);\n" \
    "    vec4 r;\n" \
    "    for (int i = 0; i < 4; i++)\n" \
    "        r[i] = (texelFetch(map, clamp(c + ivec2(i & 1, i >> 1), ivec2(0), most), 0)[channel] - zero) * scale;\n" \
    "    vec4 a = r.xzxy, b = r.ywzw;\n" \
    "    vec4 wrong = vec4(lessThan(a * b, vec4(0.0))) * step(vec4(1.05 * landGrid.y + 0.3), abs(a) + abs(b));\n" \
    "    if (dot(wrong, wrong) > 0.0) r = abs(r);\n" \
    "    return mix(mix(r.x, r.y, f.x), mix(r.z, r.w, f.x), f.y);\n" \
    "}\n"

#define LAND_NORMAL_GLSL \
    "vec3 land_normal(vec2 w, vec4 map, float away) {\n" \
    "    vec2 s = map.xy * 2.0 - 1.0;\n" \
    "    vec3 n = vec3(s.x, sqrt(max(1.0 - dot(s, s), 0.04)), s.y);\n" \
    "    float far = max(abs(w.x), abs(w.y));\n" \
    "    float k = (1.0 - smoothstep(60.0, 110.0, away)) * (1.0 - smoothstep(landGrid.w - 16.0, landGrid.w - 2.0, far));\n" \
    "    if (k > 0.0) {\n" \
    "        vec2 u = ((w + landGrid.w) * 4.0 + 0.5) / 1024.0;\n" \
    "        float e = 1.0 / 1024.0;\n" \
    "        float dx = textureLod(landFine, u + vec2(e, 0.0), 0.0).r - textureLod(landFine, u - vec2(e, 0.0), 0.0).r;\n" \
    "        float dz = textureLod(landFine, u + vec2(0.0, e), 0.0).r - textureLod(landFine, u - vec2(0.0, e), 0.0).r;\n" \
    "        n = mix(n, normalize(vec3(-dx, 0.5, -dz)), k);\n" \
    "    }\n" \
    "    return normalize(n);\n" \
    "}\n"

/* lines of the ground's shader that a variant of it replaces */
#define LAND_GROUND_LIT "    finalColor = lrg_light_surface(p, ng, w, s);\n"
#define LAND_GROUND_DRY "    /* dry */\n"

static const gchar land_ground_fragment[] =
    "uniform sampler2D landHeights;\n"
    "uniform sampler2D landFine;\n"
    "uniform vec4 landGrid;\n"
    "uniform vec3 landOrigin;\n"
    "uniform float landTime;\n"
    LAND_MAPS_GLSL
    LAND_NORMAL_GLSL
    "uniform sampler2DArray landColors;\n"
    "uniform sampler2DArray landDetails;\n"
    "uniform float landScale[6];\n"
    "uniform float landWet;\n"
    "uniform float landGrass;\n"
    "float noise(vec2 p) { return lrg_cloud_noise(p + 64.0); }\n"
    /* One material, twice: a larger, turned copy takes over in patches, so
     * that no stone is seen again. */
    "void land_layer(int k, vec2 w, vec2 dx, vec2 dy, float patch0, out vec4 a, out vec4 d) {\n"
    "    float s = 1.0 / landScale[k];\n"
    "    a = vec4(0.0); d = vec4(0.0);\n"
    "    if (patch0 < 0.99) {\n"
    "        a = textureGrad(landColors, vec3(w * s, float(k)), dx * s, dy * s);\n"
    "        d = textureGrad(landDetails, vec3(w * s, float(k)), dx * s, dy * s);\n"
    "    }\n"
    "    if (patch0 > 0.01) {\n"
    /* stones may be turned, but not made larger */
    "        mat2 m = (k == 3 || k == 5 ? mat2(0.64, 0.48, -0.48, 0.64) : mat2(0.248, 0.186, -0.186, 0.248)) * s;\n"
    "        vec4 a2 = textureGrad(landColors, vec3(m * w, float(k)), m * dx, m * dy);\n"
    "        vec4 d2 = textureGrad(landDetails, vec3(m * w, float(k)), m * dx, m * dy);\n"
    "        d2.xy = mat2(0.8, -0.6, 0.6, 0.8) * (d2.xy - 0.5) + 0.5;\n"
    "        a = mix(a, a2, patch0);\n"
    "        d = mix(d, d2, patch0);\n"
    "    }\n"
    "}\n"
    /* the edges between the cells of a shaken grid */
    "float land_cracks(vec2 v, float px) {\n"
    "    ivec2 c = ivec2(floor(v)) + 64;\n"
    "    vec2 f = fract(v);\n"
    "    float best = 9.0, second = 9.0;\n"
    "    for (int j = -1; j <= 1; j++)\n"
    "        for (int i = -1; i <= 1; i++) {\n"
    "            uint h = lrg_cloud_hash(c + ivec2(i, j));\n"
    "            vec2 o = vec2(float(i), float(j)) + vec2(float(h & 255u), float((h >> 8u) & 255u)) / 255.0 - f;\n"
    "            float d = dot(o, o);\n"
    "            if (d < best) { second = best; best = d; }\n"
    "            else if (d < second) second = d;\n"
    "        }\n"
    "    float e = sqrt(second) - sqrt(best);\n"
    "    return (1.0 - smoothstep(0.002, 0.014 + px, e)) * min(0.016 / (0.008 + px), 1.0);\n"
    "}\n"
    "void main() {\n"
    "    vec3 p = fragPosition;\n"
    "    vec2 w = p.xz - landOrigin.xz;\n"
    "    vec2 dx = dFdx(w), dy = dFdy(w);\n"
    "    vec2 uv = land_uv(w);\n"
    "    vec4 map = texture(landMap, uv);\n"
    "    vec4 splat = texture(landSplat, uv);\n"
    "    vec4 tint = texture(landTint, uv);\n"
    "    vec2 road = texture(landRoad, uv).rg;\n"
    "    if (abs(road.x) < landLines.x + 4.0) road.x = land_side(landRoad, uv, 0, 0.0, 1.0);\n"
    "    float away = distance(mapCamera, p);\n"
    "    float near = 1.0 - smoothstep(35.0, 90.0, away);\n"
    "    vec3 ng = land_normal(w, map, away);\n"
    "    float n1 = noise(w * 1.9), n2 = noise(w * 0.43), n3 = noise(w * 0.11);\n"
    "    float rough = (n1 - 0.5) * 0.5 + (n2 - 0.5) * 0.7;\n"
    "    float k[5];\n"
    "    k[1] = splat.r; k[2] = splat.g; k[3] = splat.b; k[4] = splat.a;\n"
    "    float path = (tint.a - 0.5) * 32.0;\n"
    "    if (abs(path) < 2.5 && splat.b < 0.5) {\n"
    "        path = land_side(landTint, uv, 3, 0.5, 32.0);\n"
    "        float track = (abs(path) - 0.27 * landLines.w) / (0.17 * landLines.w);\n"
    "        k[2] = max(k[2], 1.25 * exp(-track * track) + 0.4 * rough);\n"
    "    }\n"
    "    float stream = (map.b - 0.5) * 32.0;\n"
    "    float bank = abs(stream) - landLines.z;\n"
    "    if (bank < 2.5) bank = abs(land_side(landMap, uv, 2, 0.5, 32.0)) - landLines.z;\n"
    "    if (bank < 2.5) k[2] = max(k[2], 1.0 - smoothstep(0.2, 1.2, bank + rough));\n"
    "    float side = abs(road.x);\n"
    "    float verge = side - landLines.x;\n"
    "    if (verge < 4.0) {\n"
    "        k[3] = max(k[3], 1.0 - smoothstep(landLines.y * 0.7, landLines.y * 1.3 + 0.1, verge + 0.5 * rough));\n"
    "        k[2] = max(k[2], 0.55 * (1.0 - smoothstep(landLines.y, landLines.y + 1.1, verge + rough)));\n"
    "    }\n"
    LAND_GROUND_DRY
    "    k[0] = max(1.0 - k[1] - k[2] - k[3] - k[4], 0.0);\n"
    /* the two strongest, and where one covers the other */
    "    int first = 0, second = 1;\n"
    "    float a0 = -1.0, a1 = -1.0;\n"
    "    for (int i = 0; i < 5; i++) {\n"
    "        float v = k[i] + (i == 0 ? 0.0 : 0.35 * rough * smoothstep(0.0, 0.2, k[i]));\n"
    "        if (v > a0) { a1 = a0; second = first; a0 = v; first = i; }\n"
    "        else if (v > a1) { a1 = v; second = i; }\n"
    "    }\n"
    "    float patch0 = smoothstep(0.40, 0.60, n2 * 0.6 + n3 * 0.4);\n"
    "    patch0 = max(patch0, smoothstep(25.0, 70.0, away));\n"
    "    vec4 c, d;\n"
    "    land_layer(first, w, dx, dy, patch0, c, d);\n"
    "    float grown = first < 3 ? 1.0 : 0.0;\n"
    "    if (a1 > 0.02) {\n"
    "        vec4 c2, d2;\n"
    "        land_layer(second, w, dx, dy, patch0, c2, d2);\n"
    "        float over = smoothstep(-0.25, 0.25, (a1 + 0.35 * c2.a) - (a0 + 0.35 * c.a));\n"
    "        c = mix(c, c2, over);\n"
    "        d = mix(d, d2, over);\n"
    "        grown = mix(grown, second < 3 ? 1.0 : 0.0, over);\n"
    "    }\n"
    "    vec3 color = c.rgb * mix(vec3(1.0), tint.rgb * 2.0, grown);\n"
    "    color *= 0.90 + 0.20 * n3 + 0.10 * (n2 - 0.5);\n"
    /* standing grass hides the ground, which is a little darker than it; where
     * no more of it is drawn the ground is what grass looks like */
    "    float tall = map.a * (1.0 - smoothstep(0.45 * landGrass, landGrass + 0.01, away)) * k[0] * smoothstep(0.0, 1.5, verge) * smoothstep(0.3, 1.5, bank);\n"
    "    color *= 1.0 - 0.45 * clamp(tall * 1.4, 0.0, 1.0);\n"
    "    vec2 bump = (d.xy * 2.0 - 1.0) * mix(0.35, 1.0, near);\n"
    "    float shine = d.z;\n"
    "    float occ = mix(1.0, d.w, 0.8);\n"
    "    float wet = 0.0, water = 0.0, soft = grown;\n"
    /* how much water there is: the weather's, or that of the document */
    "    float full = landWet;\n"
    "    vec2 open = vec2(1.0);\n"
    "    if (lrgWetOn != 0) {\n"
    "        full = lrgWetState.y;\n"
    "        open = lrg_wet_open(p + vec3(0.0, 0.03, 0.0));\n"
    "    }\n"

    /* the road */
    "    if (verge < 0.9) {\n"
    "        float s = road.x < 0.0 ? 17.0 : 53.0;\n"
    "        float worn = noise(vec2(road.y * 0.8, s)) * 0.30 + noise(vec2(road.y * 4.1, s)) * 0.13 + noise(w * 11.0) * 0.05;\n"
    "        float paved = 1.0 - smoothstep(-0.03, 0.03, verge + worn - 0.14);\n"
    "        vec4 t, td;\n"
    "        land_layer(5, w, dx, dy, patch0, t, td);\n"
    "        vec3 tar = t.rgb;\n"
    "        float tr = td.z;\n"
    "        vec2 tb = td.xy * 2.0 - 1.0;\n"
    /* tyres polish two tracks a lane */
    "        float lane = abs(abs(road.x) - landLines.x * 0.5);\n"
    "        float beside = (lane - 0.75) / 0.28, between = lane / 0.35;\n"
    "        float tyre = exp(-beside * beside);\n"
    "        tar *= 1.0 + 0.10 * tyre - 0.07 * exp(-between * between);\n"
    "        tr -= 0.10 * tyre;\n"
    "        tar *= 0.84 + 0.32 * noise(w * 0.23) + 0.10 * (n2 - 0.5);\n"
    /* mended places */
    "        vec2 cell = vec2(floor(road.y / 11.0), road.x > 0.0 ? 1.0 : 0.0);\n"
    "        float chance = lrg_cloud_value(ivec2(cell) + ivec2(40, 7));\n"
    "        if (chance > 0.62) {\n"
    "            float c0 = (cell.x + 0.3 + 0.4 * lrg_cloud_value(ivec2(cell) + ivec2(3, 90))) * 11.0;\n"
    "            float x0 = landLines.x * (0.35 + 0.3 * lrg_cloud_value(ivec2(cell) + ivec2(8, 60)));\n"
    "            vec2 q = abs(vec2(road.y - c0, side - x0)) - vec2(0.7 + 1.6 * chance, 0.45 + 0.35 * lrg_cloud_value(ivec2(cell)));\n"
    "            float edge = max(q.x, q.y) + 0.04 * (n1 - 0.5);\n"
    "            float inside = 1.0 - smoothstep(-0.015, 0.015, edge);\n"
    "            tar = mix(tar, vec3(0.255, 0.255, 0.262) * (0.75 + 0.5 * t.a / 0.36), inside * 0.8);\n"
    "            tar *= 1.0 - 0.5 * (1.0 - smoothstep(0.0, 0.05, abs(edge))) * near;\n"
    "        }\n"
    /* cracks where it is old */
    "        float old = smoothstep(0.74, 0.92, noise(w * 0.17 + 9.0) + 0.18 * smoothstep(0.5, 1.0, side / landLines.x));\n"
    "        if (old > 0.0 && near > 0.0) {\n"
    "            vec2 v = vec2(road.y * 3.1, road.x * 3.9) + 0.8 * vec2(noise(w * 4.3 + 3.0), noise(w * 4.3 + 40.0)) + 0.16 * vec2(noise(w * 19.0), noise(w * 19.0 + 9.0));\n"
    "            float crack = land_cracks(v, 2.4 * length(dx + dy));\n"
    /* most of them only in places, as the ground below gives way */
    "            crack *= smoothstep(0.42, 0.72, noise(w * 0.9 + 60.0)) * (0.45 + 0.8 * noise(w * 6.0 + 20.0));\n"
    "            tar *= 1.0 - 0.55 * crack * old * near;\n"
    "            tr += 0.1 * crack;\n"
    "        }\n"
    /* paint: lines at the edges and dashes in the middle, half gone */
    "        float px = max(fwidth(road.x), 0.002);\n"
    "        float line = 1.0 - smoothstep(0.05 - px, 0.05 + px, abs(side - (landLines.x - 0.38)));\n"
    "        float dash = (1.0 - smoothstep(0.055 - px, 0.055 + px, side)) * (1.0 - smoothstep(0.0, 0.02, abs(fract(road.y / 6.0) - 0.25) - 0.24));\n"
    "        float gone = smoothstep(0.30, 0.62, noise(w * 7.0) * 0.45 + n1 * 0.25 + noise(w * 0.7 + 30.0) * 0.45);\n"
    "        float paint = max(line, dash) * (1.0 - 0.85 * gone);\n"
    "        tar = mix(tar, vec3(0.70, 0.69, 0.64) * (0.85 + 0.3 * t.a), paint);\n"
    "        tr = mix(tr, 0.62, paint);\n"
    /* holes down to the gravel */
    "        vec2 hc = floor(vec2(road.y / 6.5, road.x / 1.75));\n"
    "        float ha = lrg_cloud_value(ivec2(hc) + ivec2(11, 100));\n"
    "        float hole = 0.0;\n"
    "        if (ha > 0.86) {\n"
    "            vec2 at = (hc + 0.3 + 0.4 * vec2(lrg_cloud_value(ivec2(hc) + ivec2(71, 5)), lrg_cloud_value(ivec2(hc) + ivec2(5, 71)))) * vec2(6.5, 1.75);\n"
    "            vec2 q = vec2(road.y, road.x) - at;\n"
    "            float r = length(q * vec2(0.8, 1.0)) + 0.14 * (n1 - 0.5) + 0.06 * (noise(w * 9.0) - 0.5);\n"
    "            float size = 0.16 + 2.0 * (ha - 0.86);\n"
    "            hole = 1.0 - smoothstep(size - 0.05, size, r);\n"
    "            float rim = 1.0 - smoothstep(0.0, 0.07, abs(r - size + 0.02));\n"
    "            tb += normalize(q + 1e-4) * rim * 1.1 * near;\n"
    "            tar *= 1.0 - 0.45 * rim;\n"
    "        }\n"
    "        paved *= 1.0 - hole * 0.9;\n"
    /* dirt from the verge */
    "        float dirt = smoothstep(-0.7, 0.15, verge + 0.6 * rough) * 0.55;\n"
    "        tar = mix(tar, vec3(0.42, 0.37, 0.30) * (0.7 + 0.8 * t.a), dirt);\n"
    "        color = mix(color, tar, paved);\n"
    "        bump = mix(bump, tb * mix(0.3, 0.8, near), paved);\n"
    "        shine = mix(shine, tr, paved);\n"
    "        occ = mix(occ, 1.0, paved);\n"
    "        soft *= 1.0 - paved;\n"
    /* what is lower fills first: holes, tyre tracks, the edges */
    "        float low = noise(w * 0.15 + 7.0) * 0.55 + noise(w * 0.52 + 21.0) * 0.33 + n1 * 0.06 + t.a * 0.05;\n"
    "        low += 0.10 * smoothstep(landLines.x * 0.62, landLines.x, side) + 0.05 * tyre + 0.55 * hole;\n"
    "        water = smoothstep(0.0, 0.03, low - (1.0 - 0.72 * full));\n"
    "        wet = smoothstep(-0.20, 0.0, low - (1.0 - 0.72 * full));\n"
    "        water *= 1.0 - smoothstep(0.2, 0.45, verge + 0.9 * rough);\n"
    "    } else if (k[3] > 0.4) {\n"
    "        float low = noise(w * 0.21 + 7.0) * 0.55 + noise(w * 0.61 + 21.0) * 0.35 + 0.12 * (1.0 - c.a);\n"
    "        float on = smoothstep(0.4, 0.8, k[3]);\n"
    "        water = smoothstep(0.0, 0.04, low - (1.0 - 0.62 * full)) * on;\n"
    "        wet = smoothstep(-0.22, 0.0, low - (1.0 - 0.62 * full)) * on;\n"
    "    }\n"
    "    if (full <= 0.0) { wet = 0.0; water = 0.0; }\n"
    /* rain: all of it is damp, but what stands under a roof */
    "    if (lrgWetOn != 0) {\n"
    "        water *= smoothstep(0.0, 0.5, open.y);\n"
    "        wet = max(wet, lrgWetState.x * mix(0.62, 0.35, soft)) * open.y;\n"
    "    }\n"
    "    color *= 1.0 - 0.42 * wet;\n"
    "    shine = mix(shine, 0.42, wet * 0.8);\n"
    "    shine = mix(shine, 0.045, water);\n"
    "    bump *= 1.0 - water;\n"
    "    if (water > 0.0 && (lrgWetOn & 2) != 0) {\n"
    "        vec3 r = lrg_wet_ripples(p, open.x);\n"
    "        bump += r.xz * (water / 0.8);\n"
    "        ng = normalize(mix(ng, vec3(0.0, 1.0, 0.0), water));\n"
    "    }\n"

    /* the brook */
    "    if (bank < 0.4) {\n"
    "        float in0 = 1.0 - smoothstep(-0.1, 0.14, bank + 0.35 * rough);\n"
    "        vec2 q = w * 2.3 + vec2(0.0, 0.0);\n"
    /* folded into the period of noise(), where time starts again too */
    "        float t = landTime * 0.9004125;\n"
    "        vec2 run = mod(t * vec2(1.0, 0.3), 256.0), over = mod(t * vec2(0.4, 1.0), 256.0);\n"
    "        float e = 0.08;\n"
    "        float h0 = noise(q + run) + 0.5 * noise(q * 2.7 - over);\n"
    "        float hx = noise(q + run + vec2(e, 0.0)) + 0.5 * noise((q + vec2(e, 0.0)) * 2.7 - over);\n"
    "        float hy = noise(q + run + vec2(0.0, e)) + 0.5 * noise((q + vec2(0.0, e)) * 2.7 - over);\n"
    "        color = mix(color, vec3(0.20, 0.21, 0.15), in0);\n"
    "        bump = mix(bump, vec2(h0 - hx, h0 - hy) * 1.1, in0);\n"
    "        shine = mix(shine, 0.05, in0);\n"
    "        soft *= 1.0 - in0;\n"
    "        occ = mix(occ, 1.0, in0);\n"
    "        ng = normalize(mix(ng, vec3(0.0, 1.0, 0.0), in0));\n"
    "    }\n"
    "    LrgSurface s;\n"
    "    s.albedo = vec4(lrg_to_linear(color), 1.0);\n"
    "    s.normal = normalize(ng + vec3(bump.x, 0.0, bump.y) * 0.8);\n"
    /* turf, stubble and clods stand up: seen at a flat angle they show their
     * sides and no glare */
    "    vec3 v = normalize(mapCamera - p);\n"
    "    s.normal = normalize(s.normal + soft * (1.0 - water) * (0.35 + 0.25 * max(dot(v, sunDirection), 0.0)) * v);\n"
    "    s.metallic = 0.0;\n"
    "    s.roughness = clamp(shine, 0.04, 1.0);\n"
    "    s.occlusion = occ;\n"
    "    s.emission = vec3(0.0);\n"
    LAND_GROUND_LIT
    "}\n";

/* ==========================================================================
 * Grass
 * ========================================================================== */

/* A square of tufts at a time; where a tuft stands, how tall it is and
 * whether it stands at all follows from its number. */
#define LAND_GRASS_PLACE_GLSL \
    LAND_HEIGHT_GLSL \
    LAND_MAPS_GLSL \
    "uniform vec4 grassPatch;\n"      /* corner, cell, tufts along a side */ \
    "uniform vec4 grassRing;\n"       /* distances: grows from, to; shrinks from, to */ \
    "uniform vec4 grassForm;\n"       /* height of tall grass, width, density */ \
    "uniform vec3 grassWind;\n" \
    "uniform vec3 grassWave;\n"         /* the way its waves go: does not change with each gust */ \
    "uint grass_hash(uint x) {\n" \
    "    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;\n" \
    "    return x;\n" \
    "}\n" \
    "void land_place(out vec3 p, out vec3 n, out vec2 uv, out vec4 data) {\n" \
    "    int side = int(grassPatch.w + 0.5);\n" \
    "    vec2 at = grassPatch.xy + vec2(float(gl_InstanceID % side), float(gl_InstanceID / side)) * grassPatch.z;\n" \
    "    ivec2 number = ivec2(floor(at / grassPatch.z + 0.5)) + 16384;\n" \
    "    uint h = grass_hash(uint(number.x) * 0x9e3779b9u ^ grass_hash(uint(number.y) + 77u));\n" \
    "    vec4 r = vec4(float(h & 255u), float((h >> 8u) & 255u), float((h >> 16u) & 255u), float(h >> 24u)) / 255.0;\n" \
    "    vec2 c = at + r.xy * grassPatch.z;\n" \
    "    vec2 m = land_uv(c);\n" \
    "    vec4 map = textureLod(landMap, m, 0.0);\n" \
    "    vec4 splat = textureLod(landSplat, m, 0.0);\n" \
    "    vec4 tint = textureLod(landTint, m, 0.0);\n" \
    "    float road = textureLod(landRoad, m, 0.0).r;\n" \
    "    if (abs(road) < landLines.x + 3.4) road = land_side(landRoad, m, 0, 0.0, 1.0);\n" \
    "    road = abs(road) - landLines.x;\n" \
    "    float bank = abs(map.b - 0.5) * 32.0 - landLines.z;\n" \
    "    if (bank < 0.7) bank = abs(land_side(landMap, m, 2, 0.5, 32.0)) - landLines.z;\n" \
    "    float path = abs(tint.a - 0.5) * 32.0;\n" \
    "    if (path < landLines.w) path = abs(land_side(landTint, m, 3, 0.5, 32.0));\n" \
    "    path = abs(path - 0.27 * landLines.w);\n" \
    "    float away = distance(c + landOrigin.xz, landEye.xz);\n" \
    "    float tall = map.a / 0.7;\n" \
    /* mown beside the road, high behind the ditch */ \
    "    tall = mix(0.42, tall, smoothstep(0.8, 3.4, road));\n" \
    "    float grown = smoothstep(landLines.y * 0.55, landLines.y * 1.6 + 0.01, road + 0.7 * (r.w - 0.5));\n" \
    "    grown *= smoothstep(0.15, 0.7, bank) * smoothstep(0.12, 0.42, path / max(landLines.w, 0.01) + 0.1 * r.z);\n" \
    "    grown *= (1.0 - smoothstep(0.35, 0.75, splat.g)) * (1.0 - smoothstep(0.2, 0.5, splat.b)) * (1.0 - smoothstep(0.3, 0.6, splat.a));\n" \
    "    grown *= smoothstep(grassRing.x, grassRing.y, away) * (1.0 - smoothstep(grassRing.z, grassRing.w, away));\n" \
    "    bool gone = r.w * 0.96 > grassForm.z * min(0.55 + tall, 1.0) || grown < 0.05;\n" \
    "    float yaw = r.z * 6.2831853;\n" \
    "    mat2 turn = mat2(cos(yaw), sin(yaw), -sin(yaw), cos(yaw));\n" \
    "    vec2 w = c + turn * vertexTexCoord * grassPatch.z * 1.7;\n" \
    "    vec2 way = turn * vertexNormal.xy;\n" \
    "    float t = vertexPosition.y;\n" \
    "    bool flower = vertexColor.b > 0.5;\n" \
    /* flowers grow in company */ \
    "    float bed = fract(sin(dot(floor(c / 3.7), vec2(12.9898, 78.233))) * 43758.5453);\n" \
    "    if (flower && (bed < 0.62 || r.x > 0.55 || splat.r > 0.5)) gone = true;\n" \
    "    float len = grassForm.x * (0.30 + 0.85 * tall) * vertexColor.g * (0.65 + 0.6 * r.y) * sqrt(grown);\n" \
    "    if (flower) len *= 1.15;\n" \
    /* half of what is asked for does not stand; it needs no height and wind */ \
    "    if (gone) {\n" \
    "        p = vec3(w.x, -4000.0, w.y) + landOrigin;\n" \
    "        n = vec3(0.0, 1.0, 0.0); uv = c; data = vec4(0.0);\n" \
    "        return;\n" \
    "    }\n" \
    "    vec2 gust = grassWind.xy * (0.55 + 0.45 * sin(landTime * 1.7 - dot(c, grassWave.xy) * 0.35 + 2.0 * sin(c.x * 0.13 + c.y * 0.09)));\n" \
    "    vec2 lean = way * vertexNormal.z + gust * (0.6 + 0.8 * vertexColor.r) + 0.05 * grassWind.z * vec2(sin(landTime * 5.1 + r.x * 40.0), cos(landTime * 4.3 + r.y * 40.0));\n" \
    "    float bend = min(length(lean), 1.2);\n" \
    "    vec2 out2 = lean * t * t * len * 0.8;\n" \
    "    vec2 across = vec2(-way.y, way.x);\n" \
    "    p.xz = w + out2 + across * vertexPosition.x * grassForm.y;\n" \
    "    p.y = landHeight(w) - 0.015 + len * t * (1.0 - 0.32 * bend * bend * t);\n" \
    "    p += landOrigin;\n" \
    "    n = normalize(vec3(way.x * 0.55 + across.x * vertexPosition.z, 0.75, way.y * 0.55 + across.y * vertexPosition.z));\n" \
    "    uv = c;\n" \
    "    data = vec4(t, vertexColor.r, flower ? 1.0 + floor(bed * 97.0) : 0.0, r.z);\n" \
    "}\n"

/* Leaves and blades are bent to the round thing they are part of, so the
 * normal of a card says little about which side of it is seen.  @ng comes out
 * on the side of the eye, or the lit library would turn both normals away from
 * it and a leaf would glare like snow; the other one leans to the eye, more so
 * with the sun behind the leaf, where it is the dark side that is seen. */
#define LAND_LEAF_NORMAL_GLSL \
    "vec3 land_leaf_normal(vec3 p, vec3 n, vec3 v, float to, inout vec3 ng) {\n" \
    "    vec3 f = cross(dFdx(p), dFdy(p));\n" \
    "    f *= (dot(f, v) < 0.0 ? -1.0 : 1.0) * inversesqrt(max(dot(f, f), 1e-20));\n" \
    "    ng -= 2.0 * min(dot(f, ng), 0.0) * f;\n" \
    "    return normalize(n + (to + 0.9 * max(dot(v, sunDirection), 0.0) - min(dot(n, v), 0.0)) * v);\n" \
    "}\n"

static const gchar land_grass_fragment[] =
    LAND_LEAF_NORMAL_GLSL
    "uniform sampler2D landHeights;\n"
    "uniform sampler2D landFine;\n"
    "uniform vec4 landGrid;\n"
    "uniform vec3 landOrigin;\n"
    LAND_MAPS_GLSL
    LAND_NORMAL_GLSL
    "uniform vec3 grassColor;\n"
    "void main() {\n"
    "    vec2 m = land_uv(fragTexCoord);\n"
    "    vec4 map = texture(landMap, m);\n"
    "    vec4 splat = texture(landSplat, m);\n"
    "    vec4 tint = texture(landTint, m);\n"
    "    float t = fragColor.x;\n"
    "    vec3 ng = land_normal(fragTexCoord, map, 100.0);\n"
    "    vec3 blade = normalize(fragNormal);\n"
    "    vec3 v = normalize(mapCamera - fragPosition);\n"
    "    if (dot(blade, v) < 0.0) blade = reflect(blade, v);\n"
    "    vec3 base = mix(grassColor, vec3(0.62, 0.55, 0.34), splat.r * 0.75) * tint.rgb * 2.0;\n"
    /* no two blades the same; some are dead */
    "    base *= 0.80 + 0.40 * fragColor.y;\n"
    "    base = mix(base, vec3(0.60, 0.53, 0.33), step(0.86, fract(fragColor.y * 7.3 + fragColor.w * 3.1)) * 0.65);\n"
    "    vec3 color = mix(base * 0.70, base * vec3(1.34, 1.30, 1.06), t);\n"
    "    if (fragColor.z > 0.5 && t > 0.86) {\n"
    "        float kind = mod(fragColor.z, 4.0);\n"
    "        color = kind < 1.0 ? vec3(0.93, 0.92, 0.86) : kind < 2.0 ? vec3(0.94, 0.78, 0.16) : kind < 3.0 ? vec3(0.62, 0.42, 0.74) : vec3(0.80, 0.20, 0.13);\n"
    "    }\n"
    "    LrgSurface s;\n"
    "    s.albedo = vec4(lrg_to_linear(color), 1.0);\n"
    "    s.normal = land_leaf_normal(fragPosition, ng + blade * 0.55, v, 0.3, ng);\n"
    "    s.metallic = 0.0;\n"
    "    s.roughness = 0.75;\n"
    "    s.occlusion = mix(0.45, 1.0, t);\n"
    "    s.emission = vec3(0.0);\n"
    "    finalColor = lrg_light_surface(fragPosition, ng, fragTexCoord, s);\n"
    "}\n";

/* ==========================================================================
 * Trees, bushes, walls and rocks
 * ========================================================================== */

#define LAND_PLANT_PLACE_GLSL \
    "layout(location = 10) in vec4 plantAt;\n"       /* where, and scale */ \
    "layout(location = 11) in vec4 plantTurn;\n"     /* cosine, sine, fade, variant and chance */ \
    "uniform vec3 landOrigin;\n" \
    "uniform vec3 plantWind;\n" \
    "uniform vec2 plantMorph;\n"         /* what of the leaves stays, and how large it gets; 0 for none */ \
    "uniform float landTime;\n" \
    "void land_place(out vec3 p, out vec3 n, out vec2 uv, out vec4 data) {\n" \
    /* leaves turn into those of the next detail: most shrink, some grow */ \
    "    vec3 local = vertexPosition;\n" \
    "    float turned = clamp(plantTurn.z, 0.0, 1.0);\n" \
    "    if (plantMorph.y > 0.0 && turned > 0.0) {\n" \
    "        float size = vertexTangent.w < plantMorph.x ? mix(1.0, plantMorph.y, turned) : 1.0 - turned;\n" \
    "        local = vertexTangent.xyz + (local - vertexTangent.xyz) * size;\n" \
    "    }\n" \
    "    vec3 q = local * plantAt.w;\n" \
    "    vec2 cs = plantTurn.xy;\n" \
    "    q = vec3(cs.x * q.x + cs.y * q.z, q.y, cs.x * q.z - cs.y * q.x);\n" \
    "    n = vec3(cs.x * vertexNormal.x + cs.y * vertexNormal.z, vertexNormal.y, cs.x * vertexNormal.z - cs.y * vertexNormal.x);\n" \
    "    vec3 foot = plantAt.xyz + landOrigin;\n" \
    "    float chance = fract(plantTurn.w);\n" \
    "    float sway = vertexTexCoord2.x * plantAt.w;\n" \
    "    float slow = sin(landTime * 0.9 + chance * 40.0 + foot.x * 0.05) * 0.5 + 0.7;\n" \
    "    float quick = sin(landTime * 3.7 + vertexTexCoord2.y * 6.2831853 + chance * 20.0);\n" \
    "    q.xz += plantWind.xy * sway * slow;\n" \
    "    q += plantWind.z * 0.10 * min(sway, 0.35) * quick * vec3(cs.y, 0.6, cs.x);\n" \
    "    p = foot + q;\n" \
    "    uv = vertexTexCoord;\n" \
    "    data = vec4(vertexColor.rgb * (0.86 + 0.28 * chance), plantTurn.z);\n" \
    "}\n"

/* What is cut out: smaller copies of the picture keep as much of it as is
 * seen up close. */
#define LAND_PLANT_ALPHA_GLSL \
    "uniform float plantCut;\n" \
    /* leaves too small for the picture to tell apart: a number for each */ \
    "float land_leaf(vec2 at, float lod) {\n" \
    "    ivec2 c = ivec2(floor(at / exp2(floor(lod) + 1.0)));\n" \
    "    uint h = uint(c.x & 4095) * 374761393u + uint(c.y & 4095) * 668265263u;\n" \
    "    h = (h ^ (h >> 13u)) * 1274126177u;\n" \
    "    return float((h ^ (h >> 16u)) & 255u) / 255.0;\n" \
    "}\n" \
    "bool land_cut(sampler2D map, vec2 uv, out float leaf) {\n" \
    "    leaf = 0.5;\n" \
    "    if (plantCut <= 0.0) return false;\n" \
    "    vec2 size = vec2(textureSize(map, 0));\n" \
    "    vec2 dx = dFdx(uv * size), dy = dFdy(uv * size);\n" \
    "    float lod = max(0.5 * log2(max(dot(dx, dx), dot(dy, dy))), 0.0);\n" \
    "    leaf = mix(0.5, land_leaf(uv * size, lod), smoothstep(1.0, 3.0, lod));\n" \
    "    return texture(map, uv).a < mix(plantCut, 0.30, smoothstep(1.5, 4.5, lod)) + 0.45 * (leaf - 0.5);\n" \
    "}\n"

static const gchar land_plant_fragment[] =
    LAND_LEAF_NORMAL_GLSL
    LAND_PLANT_ALPHA_GLSL
    "uniform sampler2D plantNormals;\n"
    "uniform sampler2D plantColors;\n"
    "uniform float plantBump;\n"
    "void main() {\n"
    "    float leaf;\n"
    "    if (land_cut(plantColors, fragTexCoord, leaf)) discard;\n"
    "    vec3 p = fragPosition;\n"
    "    vec3 ng = normalize(fragNormal);\n"
    "    vec4 c = texture(plantColors, fragTexCoord);\n"
    "    vec4 d = texture(plantNormals, fragTexCoord);\n"
    "    vec3 p1 = dFdx(p), p2 = dFdy(p);\n"
    "    vec2 u1 = dFdx(fragTexCoord), u2 = dFdy(fragTexCoord);\n"
    "    vec3 b1 = cross(p2, ng), b2 = cross(ng, p1);\n"
    "    vec3 tt = b1 * u1.x + b2 * u2.x, bb = b1 * u1.y + b2 * u2.y;\n"
    "    float inv = inversesqrt(max(max(dot(tt, tt), dot(bb, bb)), 1e-20));\n"
    "    vec2 k = (d.xy * 2.0 - 1.0) * plantBump;\n"
    "    vec3 n = normalize(ng + tt * inv * k.x - bb * inv * k.y);\n"
    "    LrgSurface s;\n"
    "    s.albedo = vec4(lrg_to_linear(c.rgb) * fragColor.rgb * (0.62 + 0.76 * leaf), 1.0);\n"
    "    s.normal = n;\n"
    "    s.metallic = 0.0;\n"
    "    s.roughness = d.z;\n"
    /* a leaf seen from its edge does not shine like glass */
    "    if (plantCut > 0.0) s.normal = land_leaf_normal(p, n, normalize(mapCamera - p), 0.45, ng);\n"
    "    s.occlusion = clamp(fragColor.g, 0.0, 1.0);\n"
    "    s.emission = vec3(0.0);\n"
    "    finalColor = lrg_light_surface(p, ng, fragTexCoord, s);\n"
    "}\n";

/* ==========================================================================
 * Impostors: a tree as one of eight pictures of it
 * ========================================================================== */

#define LAND_IMPOSTOR_PLACE_GLSL \
    "layout(location = 10) in vec4 plantAt;\n" \
    "layout(location = 11) in vec4 plantTurn;\n" \
    "uniform vec3 landOrigin;\n" \
    "uniform vec4 impostorForm[32];\n"    /* half width, foot, height */ \
    "uniform vec4 impostorFace;\n"        /* the eye, or with w = 1 the way light travels */ \
    "void land_place(out vec3 p, out vec3 n, out vec2 uv, out vec4 data) {\n" \
    "    int layer = int(plantTurn.w);\n" \
    "    vec4 form = impostorForm[layer] * plantAt.w;\n" \
    "    vec3 foot = plantAt.xyz + landOrigin;\n" \
    "    vec2 to = impostorFace.w > 0.5 ? -impostorFace.xz : impostorFace.xz - foot.xz;\n" \
    "    to = length(to) > 1e-3 ? normalize(to) : vec2(0.0, 1.0);\n" \
    "    vec2 across = vec2(to.y, -to.x);\n" \
    "    p = foot + vec3(across.x, 0.0, across.y) * vertexPosition.x * form.x;\n" \
    "    p.y += form.y + vertexPosition.y * form.z;\n" \
    "    n = vec3(to.x, 0.0, to.y);\n" \
    "    uv = vec2(vertexPosition.x * 0.5 + 0.5, vertexPosition.y);\n" \
    "    data = vec4(plantTurn.x, plantTurn.y, plantTurn.w, plantTurn.z);\n" \
    "}\n"

/* The two pictures nearest to where the tree is seen from, and how much of the
 * second; what shows is what both together cover, so one turns into the
 * other. */
#define LAND_IMPOSTOR_ALPHA_GLSL \
    "uniform sampler2DArray impostorColors;\n" \
    "vec3 land_cell(vec2 uv, float f, float layer) {\n" \
    "    f = mod(f, 8.0);\n" \
    "    vec2 cell = vec2(mod(f, 4.0), floor(f / 4.0));\n" \
    "    return vec3((cell + clamp(uv, 0.004, 0.996)) * vec2(0.25, 0.5), layer);\n" \
    "}\n" \
    "float land_frames(vec2 uv, vec2 to, vec4 data, out vec3 a, out vec3 b) {\n" \
    "    vec2 seen = vec2(data.x * to.x - data.y * to.y, data.y * to.x + data.x * to.y);\n" \
    "    float turn = atan(seen.y, seen.x) / 6.2831853 * 8.0 + 8.0;\n" \
    "    a = land_cell(uv, floor(turn), floor(data.z));\n" \
    "    b = land_cell(uv, floor(turn) + 1.0, floor(data.z));\n" \
    "    return smoothstep(0.2, 0.8, fract(turn));\n" \
    "}\n" \
    "float land_lod(vec2 uv) {\n" \
    "    vec2 dx = dFdx(uv) * 256.0, dy = dFdy(uv) * 256.0;\n" \
    "    return clamp(0.5 * log2(max(dot(dx, dx), dot(dy, dy))), 0.0, 5.0);\n" \
    "}\n" \
    /* it grows out of its middle where it takes over from the mesh */ \
    "bool land_gone(float alpha, float lod, float fade, float leaf) {\n" \
    "    return alpha * (1.0 + 0.10 * lod) < mix(0.98, 0.5 + 0.6 * (leaf - 0.5), clamp(fade, 0.0, 1.0));\n" \
    "}\n" \
    "float land_leaf(vec2 at, float lod) {\n" \
    "    ivec2 c = ivec2(floor(at / exp2(floor(lod) + 0.6)));\n" \
    "    uint h = uint(c.x & 4095) * 374761393u + uint(c.y & 4095) * 668265263u;\n" \
    "    h = (h ^ (h >> 13u)) * 1274126177u;\n" \
    "    return float((h ^ (h >> 16u)) & 255u) / 255.0;\n" \
    "}\n"

static const gchar land_impostor_fragment[] =
    LAND_LEAF_NORMAL_GLSL
    LAND_IMPOSTOR_ALPHA_GLSL
    "uniform sampler2DArray impostorNormals;\n"
    "void main() {\n"
    "    vec3 to = normalize(vec3(fragNormal.x, 0.0, fragNormal.z));\n"
    "    vec3 a, b;\n"
    "    float k = land_frames(fragTexCoord, to.xz, fragColor, a, b);\n"
    "    float lod = land_lod(fragTexCoord);\n"
    "    vec4 ca = textureLod(impostorColors, a, lod), cb = textureLod(impostorColors, b, lod);\n"
    "    float wa = ca.a * (1.0 - k), wb = cb.a * k;\n"
    "    float leaf = land_leaf(fragTexCoord * 256.0 + floor(fragColor.z) * 7.0, lod);\n"
    "    if (land_gone(wa + wb, lod, fragColor.a, leaf)) discard;\n"
    "    float share = wb / max(wa + wb, 1e-4);\n"
    "    vec3 c = mix(ca.rgb, cb.rgb, share);\n"
    "    vec3 n = mix(textureLod(impostorNormals, a, lod).xyz, textureLod(impostorNormals, b, lod).xyz, share) * 2.0 - 1.0;\n"
    "    vec2 cs = fragColor.xy;\n"
    "    n = normalize(vec3(cs.x * n.x + cs.y * n.z, n.y, cs.x * n.z - cs.y * n.x));\n"
    "    float chance = fract(fragColor.z);\n"
    "    LrgSurface s;\n"
    "    s.albedo = vec4(lrg_to_linear(c) * (0.86 + 0.28 * chance) * (0.62 + 0.76 * leaf), 1.0);\n"
    "    s.normal = land_leaf_normal(fragPosition, n, normalize(mapCamera - fragPosition), 0.45, n);\n"
    "    s.metallic = 0.0;\n"
    "    s.roughness = 0.85;\n"
    "    s.occlusion = 0.6;\n"
    "    s.emission = vec3(0.0);\n"
    "    finalColor = lrg_light_surface(fragPosition, n, fragTexCoord, s);\n"
    "}\n";

/* ==========================================================================
 * The three programs around land_place()
 * ========================================================================== */

#define LAND_LIT_MAIN_GLSL \
    "void main() {\n" \
    "    vec3 p, n;\n" \
    "    vec2 uv;\n" \
    "    vec4 data;\n" \
    "    land_place(p, n, uv, data);\n" \
    "    fragPosition = p;\n" \
    "    fragNormal = n;\n" \
    "    fragTexCoord = uv;\n" \
    "    fragColor = data;\n" \
    "    gl_Position = mvp * vec4(p, 1.0);\n" \
    "}\n"

#define LAND_DEPTH_VERTEX(place) \
    LRG_GLSL_HEADER \
    "in vec3 vertexPosition;\n" \
    "in vec2 vertexTexCoord;\n" \
    "in vec3 vertexNormal;\n" \
    "in vec4 vertexColor;\n" \
    "in vec2 vertexTexCoord2;\n" \
    "in vec4 vertexTangent;\n" \
    "uniform mat4 mvp;\n" \
    "out vec3 fragPosition;\n" \
    "out vec3 fragNormal;\n" \
    "out vec2 fragTexCoord;\n" \
    "out vec4 fragColor;\n" \
    place \
    LAND_LIT_MAIN_GLSL

#define LAND_DEPTH_FRAGMENT(functions, cut) \
    LRG_GLSL_HEADER \
    "in vec3 fragPosition;\n" \
    "in vec3 fragNormal;\n" \
    "in vec2 fragTexCoord;\n" \
    "in vec4 fragColor;\n" \
    "uniform mat4 landView;\n" \
    "uniform int landPass;\n"         /* 0 the prepass, 1 a shadow map, 2 one of a point light */ \
    "uniform vec4 landLight;\n" \
    "out vec4 finalColor;\n" \
    functions \
    "void main() {\n" \
    cut \
    "    if (landPass == 0) {\n" \
    "        vec3 n = mat3(landView) * normalize(fragNormal);\n" \
    /* the side that is seen; an eye that looks up a little still sees the ground from above */ \
    "        if (dot(n, (landView * vec4(fragPosition, 1.0)).xyz) > 0.0) n = -n;\n" \
    "        finalColor = vec4(n * 0.5 + 0.5, 1.0);\n" \
    "    } else {\n" \
    "        float d = landPass == 2 ? length(fragPosition - landLight.xyz) / landLight.w : gl_FragCoord.z;\n" \
    "        finalColor = vec4(d, 0.0, 0.0, 1.0);\n" \
    "    }\n" \
    "}\n"
