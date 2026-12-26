/* lrg-realtime-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shaders of lrg-realtime.c, in the subset GLSL 3.30 and GLSL ES 3.00
 * share.  Included there only.  Pictures are display encoded (gamma 2.2)
 * and may be brighter than 1.
 *
 * The velocity texture holds, per pixel of the prepass: where it was a
 * frame ago (uv now minus uv then), how far away it is and how far away it
 * was, along the view direction.
 */

#pragma once

#include "../graphics/lrg-glsl-private.h"

#define RT_FS \
	LRG_GLSL_HEADER \
	"in vec2 uv;\n" \
	"out vec4 finalColor;\n"

#define RT_NOISE \
	"float rt_noise(float k) {\n" \
	"    return fract(52.9829189 * fract(dot(gl_FragCoord.xy + 5.588238 * k, vec2(0.06711056, 0.00583715))));\n" \
	"}\n"

#define RT_LINEAR \
	"vec3 rt_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"

/* view position of a pixel from its distance: lens = (tan half width, tan
 * half height) */
#define RT_POSITION \
	"uniform vec2 lens;\n" \
	"vec3 rt_position(vec2 at, float z) { return vec3((at * 2.0 - 1.0) * lens * z, -z); }\n"

/* one triangle over the whole target */
static const gchar rt_screen_vs[] =
	LRG_GLSL_HEADER
	"out vec2 uv;\n"
	"void main() {\n"
	"    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
	"    uv = p;\n"
	"    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

/* --- velocity ------------------------------------------------------------ */

static const gchar rt_camera_fs[] =
	RT_FS
	"uniform sampler2D depthMap;\n"
	"uniform mat4 again;\n"        /* clip now -> clip then */
	"uniform mat4 againSky;\n"     /* the same infinitely far away */
	"uniform vec4 range;\n"        /* m10, m14 of the projection, jitter in uv */
	"void main() {\n"
	"    float d = textureLod(depthMap, uv, 0.0).r;\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    float w = min(range.y / (z + range.x), 60000.0);\n"
	"    vec4 c = vec4(uv * 2.0 - 1.0, z, 1.0);\n"
	"    vec4 q = d >= 1.0 ? againSky * c : again * c;\n"
	"    vec2 then = q.xy / q.w * 0.5 + 0.5;\n"
	"    if (q.w <= 0.0) then = vec2(-10.0);\n"
	"    finalColor = vec4(uv - range.zw - then, w, d >= 1.0 ? w : min(q.w * w, 60000.0));\n"
	"}\n";

static const gchar rt_moving_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec3 vertexPosition;\n"
	"layout(location = 1) in vec3 beforePosition;\n"
	"uniform mat4 mvp;\n"
	"uniform mat4 nowMvp;\n"
	"uniform mat4 beforeMvp;\n"
	"out vec4 vNow;\n"
	"out vec4 vBefore;\n"
	"void main() {\n"
	"    vNow = nowMvp * vec4(vertexPosition, 1.0);\n"
	"    vBefore = beforeMvp * vec4(beforePosition, 1.0);\n"
	"    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
	"}\n";

/* only where the prepass shows this very surface */
static const gchar rt_moving_fs[] =
	LRG_GLSL_HEADER
	"in vec4 vNow;\n"
	"in vec4 vBefore;\n"
	"out vec4 finalColor;\n"
	"uniform sampler2D depthMap;\n"
	"void main() {\n"
	"    float d = texelFetch(depthMap, ivec2(gl_FragCoord.xy), 0).r;\n"
	"    float slack = 2.0 * fwidth(gl_FragCoord.z) + 2e-6;\n"
	"    if (abs(gl_FragCoord.z - d) > slack) discard;\n"
	"    vec2 then = vBefore.w > 0.0 ? vBefore.xy / vBefore.w * 0.5 + 0.5 : vec2(-10.0);\n"
	"    finalColor = vec4(vNow.xy / vNow.w * 0.5 + 0.5 - then, vNow.w, max(vBefore.w, 0.0));\n"
	"}\n";

/* --- light from the screen ------------------------------------------------ */

/* Contact shadows and the distance, for the lit shader.  sun = (toward the
 * sun in view space, length), 0 length: only the distance. */
static const gchar rt_contact_fs[] =
	RT_FS
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D normalMap;\n"
	"uniform vec4 sun;\n"
	"uniform vec2 taps;\n"         /* steps, noise frame */
	RT_POSITION
	RT_NOISE
	"void main() {\n"
	"    float z = textureLod(velocityMap, uv, 0.0).z;\n"
	"    finalColor = vec4(1.0, z, 0.0, 1.0);\n"
	"    if (sun.w <= 0.0 || z > 50000.0) return;\n"
	"    vec3 n = normalize(textureLod(normalMap, uv, 0.0).xyz * 2.0 - 1.0);\n"
	"    if (dot(n, sun.xyz) <= 0.0) return;\n"
	"    float len = sun.w * max(1.0, z * 0.04);\n"
	"    vec3 p = rt_position(uv, z) + n * (0.002 * z);\n"
	"    int count = int(taps.x + 0.5);\n"
	"    float grain = rt_noise(taps.y);\n"
	"    for (int i = 0; i < 32; i++) {\n"
	"        if (i >= count) break;\n"
	"        float f = (float(i) + grain) / taps.x;\n"
	"        vec3 q = p + sun.xyz * (len * f);\n"
	"        if (q.z >= -1e-3) break;\n"
	"        vec2 at = q.xy / (-q.z * lens) * 0.5 + 0.5;\n"
	"        if (at.x < 0.0 || at.y < 0.0 || at.x > 1.0 || at.y > 1.0) break;\n"
	"        float gap = -q.z - textureLod(velocityMap, at, 0.0).z;\n"
	"        if (gap > 0.003 * z && gap < 2.0 * len / taps.x + 0.003 * z) {\n"
	"            finalColor.r = smoothstep(0.6, 1.0, f);\n"
	"            break;\n"
	"        }\n"
	"    }\n"
	"}\n";

/*
 * Occlusion and one bounce of light.  Every slice through the view
 * direction is cut into 32 sectors of equal worth: the cosine to the normal
 * times the solid angle, whose integral over the angle is known (Jimenez et
 * al., "Practical Realtime Strategies for Accurate Indirect Occlusion").
 * What the depth buffer shows blocks the sectors between its front and its
 * back (Therrien et al., "Screen Space Indirect Lighting with Visibility
 * Bitmask"): the sectors left open are the visibility, and each sector newly
 * blocked brings the light of what blocks it, as it was in the last picture.
 *
 * At half the resolution the middle of a texel is a corner of four pixels.
 * This pass and those that average and smooth its result look at the pixel
 * that stands for the texel instead (lrg_coarse_shift()), so that all mean
 * the same surface.
 */
static const gchar rt_indirect_fs[] =
	RT_FS
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D normalMap;\n"
	"uniform sampler2D colorMap;\n"
	"uniform vec4 search;\n"       /* radius, thickness, bounce (0: none), power of the occlusion */
	"uniform vec4 counts;\n"       /* slices, steps, noise frame, pixels across the height */
	"uniform vec2 own;\n"          /* size of the target */
	LRG_GLSL_COARSE_SHIFT
	RT_POSITION
	RT_NOISE
	RT_LINEAR
	"const float PI = 3.14159265;\n"
	"float worth(float h, float n) { return 0.25 * (cos(n) - cos(2.0 * h - n) + 2.0 * h * sin(n)); }\n"
	"float ones(uint v) {\n"
	"    v = v - ((v >> 1) & 0x55555555u);\n"
	"    v = (v & 0x33333333u) + ((v >> 2) & 0x33333333u);\n"
	"    return float((((v + (v >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24);\n"
	"}\n"
	"uint sectors(float low, float high, float dither) {\n"
	"    int a = int(clamp(floor(low * 32.0 + dither), 0.0, 32.0));\n"
	"    int b = int(clamp(floor(high * 32.0 + dither), 0.0, 32.0));\n"
	"    if (b <= a) return 0u;\n"
	"    if (b - a >= 32) return 0xFFFFFFFFu;\n"
	"    return ((1u << uint(b - a)) - 1u) << uint(a);\n"
	"}\n"
	"void main() {\n"
	"    vec2 here = uv + lrg_coarse_shift(ivec2(gl_FragCoord.xy), ivec2(own), textureSize(velocityMap, 0));\n"
	"    float z = textureLod(velocityMap, here, 0.0).z;\n"
	"    finalColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
	"    if (z > 50000.0) return;\n"
	"    vec3 n = normalize(textureLod(normalMap, here, 0.0).xyz * 2.0 - 1.0);\n"
	"    vec3 p = rt_position(here, z);\n"
	"    vec3 v = normalize(-p);\n"
	"    p += n * (0.002 * z);\n"
	"    vec2 reach = search.x * 0.5 / (lens * z);\n"
	"    reach *= min(1.0, 0.35 / max(reach.y, 1e-6));\n"
	"    float px = reach.y * counts.w;\n"
	"    if (px < 1.0) return;\n"
	"    float g1 = rt_noise(counts.z);\n"
	"    float g2 = rt_noise(counts.z + 17.0);\n"
	"    float g3 = rt_noise(counts.z + 41.0);\n"
	"    int slices = int(counts.x + 0.5);\n"
	"    int steps = int(counts.y + 0.5);\n"
	"    float seen = 0.0;\n"
	"    float total = 0.0;\n"
	"    vec3 light = vec3(0.0);\n"
	"    for (int s = 0; s < 8; s++) {\n"
	"        if (s >= slices) break;\n"
	"        float phi = (float(s) + g1) / counts.x * PI;\n"
	"        vec2 w = vec2(cos(phi), sin(phi));\n"
	"        vec3 dir = vec3(w, 0.0);\n"
	"        vec3 ortho = dir - v * dot(dir, v);\n"
	"        vec3 axis = normalize(cross(ortho, v));\n"
	"        vec3 pn = n - axis * dot(n, axis);\n"
	"        float pl = max(length(pn), 1e-5);\n"
	"        float tilt = sign(dot(ortho, pn)) * acos(clamp(dot(pn, v) / pl, 0.0, 1.0));\n"
	"        float first = worth(tilt - 0.5 * PI, tilt);\n"
	"        float whole = first + worth(tilt + 0.5 * PI, tilt);\n"
	"        uint blocked = 0u;\n"
	"        vec3 brought = vec3(0.0);\n"
	"        for (int side = 0; side < 2; side++) {\n"
	"            float sg = side == 0 ? 1.0 : -1.0;\n"
	"            for (int i = 0; i < 16; i++) {\n"
	"                if (i >= steps) break;\n"
	"                float f = (float(i) + g2) / counts.y;\n"
	"                f = f * f + 1.0 / px;\n"
	"                vec2 at = here + w * sg * reach * f;\n"
	"                if (at.x < 0.0 || at.y < 0.0 || at.x > 1.0 || at.y > 1.0) break;\n"
	"                vec4 there = textureLod(velocityMap, at, 0.0);\n"
	"                if (there.z > 50000.0) continue;\n"
	"                vec3 d = rt_position(at, there.z) - p;\n"
	"                float len = length(d);\n"
	"                if (len < 1e-5 || len > 4.0 * search.x) continue;\n"
	"                vec3 front = d / len;\n"
	"                vec3 back = normalize(d - v * search.y);\n"
	"                float hf = clamp(sg * acos(clamp(dot(front, v), -1.0, 1.0)), tilt - 0.5 * PI, tilt + 0.5 * PI);\n"
	"                float hb = clamp(sg * acos(clamp(dot(back, v), -1.0, 1.0)), tilt - 0.5 * PI, tilt + 0.5 * PI);\n"
	"                float a = (first + sign(hf) * worth(hf, tilt)) / whole;\n"
	"                float b = (first + sign(hb) * worth(hb, tilt)) / whole;\n"
	"                uint fresh = sectors(min(a, b), max(a, b), g3) & ~blocked;\n"
	"                blocked |= fresh;\n"
	"                if (search.z > 0.0 && fresh != 0u) {\n"
	"                    vec3 nt = textureLod(normalMap, at, 0.0).xyz * 2.0 - 1.0;\n"
	"                    float faces = smoothstep(0.0, 0.15, dot(nt, -front));\n"
	"                    vec2 then = at - there.xy;\n"
	"                    if (faces > 0.0 && then.x > 0.0 && then.y > 0.0 && then.x < 1.0 && then.y < 1.0) {\n"
	"                        vec3 c = rt_linear(textureLod(colorMap, then, clamp(log2(px * f * 0.25), 0.0, 4.0)).rgb);\n"
	"                        brought += min(c, vec3(8.0)) * (ones(fresh) / 32.0 * faces);\n"
	"                    }\n"
	"                }\n"
	"            }\n"
	"        }\n"
	"        float share = pl * whole;\n"
	"        seen += share * (1.0 - ones(blocked) / 32.0);\n"
	"        light += share * brought;\n"
	"        total += share;\n"
	"    }\n"
	"    total = max(total, 1e-5);\n"
	"    finalColor = vec4(light / total * search.z, pow(clamp(seen / total, 0.0, 1.0), search.w));\n"
	"}\n";

/* The average of the indirect light over the frames. */
static const gchar rt_gather_fs[] =
	RT_FS
	"uniform sampler2D freshMap;\n"
	"uniform sampler2D beforeMap;\n"
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D oldVelocityMap;\n"
	"uniform vec4 size;\n"         /* of the fresh map and 1 over it */
	"uniform vec2 blend;\n"        /* share of the fresh one, 1 without history */
	LRG_GLSL_COARSE_SHIFT
	"void main() {\n"
	"    vec4 c = textureLod(freshMap, uv, 0.0);\n"
	"    vec2 shift = lrg_coarse_shift(ivec2(gl_FragCoord.xy), ivec2(size.xy), textureSize(velocityMap, 0));\n"
	"    vec4 v = textureLod(velocityMap, uv + shift, 0.0);\n"
	"    vec2 then = uv - v.xy;\n"
	"    float k = blend.x;\n"
	"    if (blend.y > 0.5 || then.x < 0.0 || then.y < 0.0 || then.x > 1.0 || then.y > 1.0) k = 1.0;\n"
	"    float was = textureLod(oldVelocityMap, then + shift, 0.0).z;\n"
	"    if (abs(was - v.w) > 0.05 * v.w) k = 1.0;\n"
	"    if (k >= 1.0) { finalColor = c; return; }\n"
	"    vec4 m = vec4(0.0);\n"
	"    vec4 q = vec4(0.0);\n"
	"    for (int y = -1; y <= 1; y++) {\n"
	"        for (int x = -1; x <= 1; x++) {\n"
	"            vec4 t = textureLod(freshMap, uv + vec2(float(x), float(y)) * 2.0 * size.zw, 0.0);\n"
	"            m += t;\n"
	"            q += t * t;\n"
	"        }\n"
	"    }\n"
	"    m /= 9.0;\n"
	"    vec4 dev = sqrt(max(q / 9.0 - m * m, vec4(0.0))) * 2.0 + 0.02;\n"
	"    vec4 h = clamp(textureLod(beforeMap, then, 0.0), m - dev, m + dev);\n"
	"    finalColor = mix(h, c, k);\n"
	"}\n";

/* Smooths the indirect light along surfaces, never across their edges.  Each
 * tap is one texel of the source, weighed by the pixel that stands for it:
 * between texels, the filter of the source would mix two surfaces.  Where the
 * target is finer than the source, "snap" leads to the middle of the texel a
 * pixel is in, and the taps are weighed by how far they really are. */
static const gchar rt_smooth_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D normalMap;\n"
	"uniform vec3 spread;\n"       /* a texel of the source, times the distance of the taps */
	"uniform vec2 own;\n"          /* size of the target */
	RT_POSITION
	LRG_GLSL_COARSE_SHIFT
	"void main() {\n"
	"    ivec2 pixel = ivec2(gl_FragCoord.xy);\n"
	"    ivec2 source = textureSize(sourceMap, 0);\n"
	"    ivec2 full = textureSize(velocityMap, 0);\n"
	"    vec2 here = uv + lrg_coarse_shift(pixel, ivec2(own), full);\n"
	"    ivec2 texel = lrg_coarse_texel(pixel, ivec2(own), source);\n"
	"    vec2 snap = lrg_coarse_shift(pixel, ivec2(own), source);\n"
	"    vec2 off_by = snap * vec2(source) / spread.z;\n"
	"    float z = textureLod(velocityMap, here, 0.0).z;\n"
	"    vec3 n = textureLod(normalMap, here, 0.0).xyz * 2.0 - 1.0;\n"
	"    vec3 p = rt_position(here, z);\n"
	"    vec4 sum = vec4(0.0);\n"
	"    float total = 0.0;\n"
	"    for (int y = -2; y <= 2; y++) {\n"
	"        for (int x = -2; x <= 2; x++) {\n"
	"            vec2 way = vec2(float(x), float(y));\n"
	"            vec2 at = uv + snap + way * spread.xy * spread.z;\n"
	"            vec2 seen = at + lrg_coarse_shift(texel + ivec2(x, y) * int(spread.z + 0.5), source, full);\n"
	"            float zt = textureLod(velocityMap, seen, 0.0).z;\n"
	"            float off = abs(dot(rt_position(seen, zt) - p, n));\n"
	"            way += off_by;\n"
	"            float w = exp(-off / (0.01 * z + 1e-4)) * exp(-0.2 * dot(way, way));\n"
	"            w *= pow(max(dot(n, textureLod(normalMap, seen, 0.0).xyz * 2.0 - 1.0), 0.0), 8.0);\n"
	"            sum += textureLod(sourceMap, at, 0.0) * w;\n"
	"            total += w;\n"
	"        }\n"
	"    }\n"
	"    finalColor = total > 1e-4 ? sum / total : textureLod(sourceMap, uv, 0.0);\n"
	"}\n";

/* --- the average over frames ---------------------------------------------- */

static const gchar rt_copy_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"void main() {\n"
	"    vec3 c = textureLod(sourceMap, uv, 0.0).rgb;\n"
	"    if (!(dot(c, c) >= 0.0)) c = vec3(0.0);\n"
	"    finalColor = vec4(min(max(c, vec3(0.0)), vec3(200.0)), 1.0);\n"
	"}\n";

/*
 * Temporal antialiasing, and upscaling when the target is larger.  Each
 * frame looks at another point of every pixel; the samples near the middle
 * of the output pixel are weighed by their distance to it, and the average
 * of the frames before follows the velocity of the nearest surface around.
 * It is cut to the colours found around the pixel now (variance clipping)
 * and dropped where something else was in front.
 */
/* How much the see-through things that move (rain, sparks) changed a pixel:
 * there is no velocity for them, so the average must take them as they are. */
static const gchar rt_changed_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D solidMap;\n"
	"void main() {\n"
	"    ivec2 t = ivec2(gl_FragCoord.xy);\n"
	"    vec3 a = max(texelFetch(sourceMap, t, 0).rgb, vec3(0.0));\n"
	"    vec3 b = max(texelFetch(solidMap, t, 0).rgb, vec3(0.0));\n"
	"    vec3 d = abs(a - b) / (max(a, b) + 0.05);\n"
	"    float most = max(d.r, max(d.g, d.b));\n"
	"    finalColor = vec4(most >= 0.0 ? smoothstep(0.01, 0.12, most) : 0.0, 0.0, 0.0, 1.0);\n"
	"}\n";

static const gchar rt_temporal_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D beforeMap;\n"
	"uniform sampler2D oldVelocityMap;\n"
	"uniform vec4 size;\n"         /* of the source and 1 over it */
	"uniform vec4 outSize;\n"
	"uniform vec4 blend;\n"        /* jitter in uv, share of the new frame, 1 without history */
	"uniform sampler2D changedMap;\n"     /* see rt_changed_fs: now and a frame ago */
	"uniform sampler2D oldChangedMap;\n"
	"uniform vec2 changed;\n"      /* 1 where the map holds something */
	"vec3 to_ycc(vec3 c) { return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25))); }\n"
	"vec3 to_rgb(vec3 c) { return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }\n"
	"vec3 fetch(ivec2 t) {\n"
	"    vec3 c = texelFetch(sourceMap, clamp(t, ivec2(0), ivec2(size.xy) - 1), 0).rgb;\n"
	"    if (!(dot(c, c) >= 0.0)) c = vec3(0.0);\n"
	"    return to_ycc(min(max(c, vec3(0.0)), vec3(200.0)));\n"
	"}\n"
	"vec3 before(vec2 at) {\n"     /* Catmull-Rom in five reads (Jimenez) */
	"    vec2 pos = at * outSize.xy;\n"
	"    vec2 c = floor(pos - 0.5) + 0.5;\n"
	"    vec2 f = pos - c;\n"
	"    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));\n"
	"    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n"
	"    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));\n"
	"    vec2 w3 = f * f * (-0.5 + 0.5 * f);\n"
	"    vec2 w12 = w1 + w2;\n"
	"    vec2 t0 = (c - 1.0) * outSize.zw;\n"
	"    vec2 t3 = (c + 2.0) * outSize.zw;\n"
	"    vec2 t12 = (c + w2 / w12) * outSize.zw;\n"
	"    vec4 s = vec4(textureLod(beforeMap, t12, 0.0).rgb, 1.0) * (w12.x * w12.y);\n"
	"    s += vec4(textureLod(beforeMap, vec2(t12.x, t0.y), 0.0).rgb, 1.0) * (w12.x * w0.y);\n"
	"    s += vec4(textureLod(beforeMap, vec2(t0.x, t12.y), 0.0).rgb, 1.0) * (w0.x * w12.y);\n"
	"    s += vec4(textureLod(beforeMap, vec2(t3.x, t12.y), 0.0).rgb, 1.0) * (w3.x * w12.y);\n"
	"    s += vec4(textureLod(beforeMap, vec2(t12.x, t3.y), 0.0).rgb, 1.0) * (w12.x * w3.y);\n"
	"    return max(s.rgb / s.a, vec3(0.0));\n"
	"}\n"
	"void main() {\n"
	"    vec2 pos = (uv + blend.xy) * size.xy;\n"
	"    ivec2 mid = ivec2(floor(pos));\n"
	"    vec3 sum = vec3(0.0);\n"
	"    vec3 m1 = vec3(0.0);\n"
	"    vec3 m2 = vec3(0.0);\n"
	"    float total = 0.0;\n"
	"    float best = 0.0;\n"
	"    vec4 v = vec4(0.0, 0.0, 1e9, 1e9);\n"
	"    for (int y = -1; y <= 1; y++) {\n"
	"        for (int x = -1; x <= 1; x++) {\n"
	"            ivec2 t = mid + ivec2(x, y);\n"
	"            vec3 c = fetch(t);\n"
	"            vec2 d = vec2(t) + 0.5 - pos;\n"
	"            float w = exp(-2.29 * dot(d, d));\n"
	"            sum += c * w;\n"
	"            total += w;\n"
	"            best = max(best, w);\n"
	"            m1 += c;\n"
	"            m2 += c * c;\n"
	"            vec4 q = texelFetch(velocityMap, clamp(t, ivec2(0), ivec2(size.xy) - 1), 0);\n"
	"            if (q.z < v.z) v = q;\n"
	"        }\n"
	"    }\n"
	"    vec3 now = sum / total;\n"
	"    vec2 then = uv - v.xy;\n"
	"    float k = blend.z;\n"
	"    if (blend.w > 0.5 || then.x < 0.0 || then.y < 0.0 || then.x > 1.0 || then.y > 1.0) k = 1.0;\n"
	"    if (k < 1.0) {\n"
	/* was this surface in sight there a frame ago? */
	"        vec2 step1 = size.zw;\n"
	"        float lo = 1e9;\n"
	"        float hi = 0.0;\n"
	"        for (int i = 0; i < 5; i++) {\n"
	"            vec2 o = i == 0 ? vec2(0.0) : i == 1 ? vec2(1.0, 1.0) : i == 2 ? vec2(-1.0, 1.0)\n"
	"                     : i == 3 ? vec2(1.0, -1.0) : vec2(-1.0, -1.0);\n"
	"            float was = textureLod(oldVelocityMap, then + o * step1, 0.0).z;\n"
	"            lo = min(lo, was);\n"
	"            hi = max(hi, was);\n"
	"        }\n"
	"        if (v.w < lo * 0.92 || v.w > hi * 1.08) k = 1.0;\n"
	"    }\n"
	"    if (k >= 1.0) { finalColor = vec4(max(to_rgb(now), vec3(0.0)), 1.0); return; }\n"
	"    m1 /= 9.0;\n"
	"    float speed = length(v.xy * outSize.xy);\n"
	"    vec3 dev = sqrt(max(m2 / 9.0 - m1 * m1, vec3(0.0))) * mix(1.5, 0.9, clamp(speed * 0.25, 0.0, 1.0)) + 0.002;\n"
	"    vec3 h = to_ycc(before(then));\n"
	"    vec3 away = h - m1;\n"
	"    vec3 far = abs(away) / dev;\n"
	"    float most = max(far.x, max(far.y, far.z));\n"
	"    if (most > 1.0) h = m1 + away / most;\n"
	/* a sample far from the middle of the output pixel says little */
	"    k *= mix(1.0, best, clamp((outSize.x / size.x - 1.0) * 4.0, 0.0, 1.0));\n"
	"    k = max(k, 0.015);\n"
	/* what moves without a velocity shows now, and is gone when it is gone */
	"    if (changed.x > 0.5) k = max(k, 0.9 * textureLod(changedMap, uv + blend.xy, 0.0).r);\n"
	"    if (changed.y > 0.5) k = max(k, textureLod(oldChangedMap, then, 0.0).r);\n"
	"    float wn = k / (1.0 + now.x);\n"
	"    float wh = (1.0 - k) / (1.0 + h.x);\n"
	"    finalColor = vec4(max(to_rgb((now * wn + h * wh) / (wn + wh)), vec3(0.0)), 1.0);\n"
	"}\n";

/* --- shutter -------------------------------------------------------------- */

/* The longest way of a tile, in pixels of the picture. */
static const gchar rt_tile_fs[] =
	RT_FS
	"uniform sampler2D velocityMap;\n"
	"uniform vec4 way;\n"          /* uv to pixels while the shutter is open, longest, tile in texels */
	"void main() {\n"
	"    ivec2 most = textureSize(velocityMap, 0) - 1;\n"
	"    int n = int(way.w + 0.5);\n"
	"    ivec2 base = ivec2(gl_FragCoord.xy) * n;\n"
	"    vec2 v = vec2(0.0);\n"
	"    float top = 0.0;\n"
	"    for (int y = 0; y < 64; y++) {\n"
	"        if (y >= n) break;\n"
	"        for (int x = 0; x < 64; x++) {\n"
	"            if (x >= n) break;\n"
	"            vec2 q = texelFetch(velocityMap, min(base + ivec2(x, y), most), 0).xy * way.xy;\n"
	"            float l = dot(q, q);\n"
	"            if (l > top) { top = l; v = q; }\n"
	"        }\n"
	"    }\n"
	"    float len = sqrt(top);\n"
	"    if (len > way.z) v *= way.z / len;\n"
	"    finalColor = vec4(v, 0.0, 1.0);\n"
	"}\n";

static const gchar rt_around_fs[] =
	RT_FS
	"uniform sampler2D tileMap;\n"
	"void main() {\n"
	"    ivec2 most = textureSize(tileMap, 0) - 1;\n"
	"    ivec2 at = ivec2(gl_FragCoord.xy);\n"
	"    vec2 v = vec2(0.0);\n"
	"    for (int y = -1; y <= 1; y++) {\n"
	"        for (int x = -1; x <= 1; x++) {\n"
	"            vec2 q = texelFetch(tileMap, clamp(at + ivec2(x, y), ivec2(0), most), 0).xy;\n"
	"            if (dot(q, q) > dot(v, v)) v = q;\n"
	"        }\n"
	"    }\n"
	"    finalColor = vec4(v, 0.0, 1.0);\n"
	"}\n";

/* Taps along the longest way around.  Each stands for a moment the shutter
 * is open: it brings its own colour when it lies in front and its way
 * reaches this pixel then, or behind and this pixel has moved away; else the
 * pixel keeps its own.  So an edge fades over as many pixels as it crosses. */
static const gchar rt_motion_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D tileMap;\n"
	"uniform vec4 way;\n"
	"uniform vec4 outSize;\n"
	"uniform vec2 taps;\n"         /* how many, noise frame */
	RT_NOISE
	"vec3 half_way(vec2 at) {\n"   /* half the pixel's way and its distance */
	"    vec4 v = textureLod(velocityMap, at, 0.0);\n"
	"    vec2 q = v.xy * way.xy;\n"
	"    return vec3(min(length(q), way.z) * 0.5, v.z, 0.0);\n"
	"}\n"
	"float cylinder(float d, float l) { return 1.0 - smoothstep(0.95 * l, 1.05 * l + 1e-3, d); }\n"
	"void main() {\n"
	"    vec4 c = textureLod(sourceMap, uv, 0.0);\n"
	"    float grain = rt_noise(taps.y) - 0.5;\n"
	"    vec2 longest = textureLod(tileMap, uv + vec2(grain, -grain) * 0.35 / vec2(textureSize(tileMap, 0)), 0.0).xy;\n"
	"    float len = length(longest);\n"
	"    if (len < 0.75) { finalColor = c; return; }\n"
	"    vec3 me = half_way(uv);\n"
	"    vec3 sum = vec3(0.0);\n"
	"    int n = int(taps.x + 0.5);\n"
	"    for (int i = 0; i < 64; i++) {\n"
	"        if (i >= n) break;\n"
	"        float t = (float(i) + 0.5 + grain) / taps.x - 0.5;\n"
	"        vec2 at = uv + longest * t * outSize.zw;\n"
	"        if (at.x < 0.0 || at.y < 0.0 || at.x > 1.0 || at.y > 1.0) { sum += c.rgb; continue; }\n"
	"        vec3 it = half_way(at);\n"
	"        float d = abs(t) * len;\n"
	"        float soft = 0.03 * min(me.y, it.y) + 1e-3;\n"
	"        float front = clamp(1.0 - (it.y - me.y) / soft, 0.0, 1.0);\n"
	"        float behind = clamp(1.0 - (me.y - it.y) / soft, 0.0, 1.0);\n"
	"        float k = clamp(front * cylinder(d, it.x) + behind * cylinder(d, me.x), 0.0, 1.0);\n"
	"        sum += mix(c.rgb, textureLod(sourceMap, at, 0.0).rgb, k);\n"
	"    }\n"
	"    finalColor = vec4(sum / float(n), c.a);\n"
	"}\n";

/* --- exposure ------------------------------------------------------------- */

/* A histogram of the picture's brightness in stops, the middle weighed more.
 * The darkest 15 % and the brightest 5 % do not count: a lamp in view or a
 * black wall should not drive the exposure.  Like an eye it adapts most of
 * the way, not all of it: a bright scene still looks brighter. */
static const gchar rt_meter_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D beforeMap;\n"
	"uniform vec4 meter;\n"        /* mip level, 1 without history, share to light, share to dark */
	"uniform vec2 bounds;\n"       /* stops */
	RT_LINEAR
	"void main() {\n"
	"    float bins[48];\n"
	"    float sums[48];\n"
	"    for (int i = 0; i < 48; i++) { bins[i] = 0.0; sums[i] = 0.0; }\n"
	"    float total = 0.0;\n"
	"    for (int y = 0; y < 24; y++) {\n"
	"        for (int x = 0; x < 40; x++) {\n"
	"            vec2 at = (vec2(float(x), float(y)) + 0.5) / vec2(40.0, 24.0);\n"
	"            float l = dot(rt_linear(textureLod(sourceMap, at, meter.x).rgb), vec3(0.2126, 0.7152, 0.0722));\n"
	"            float s = clamp(log2(max(l, 1e-6)), -15.9, 7.9);\n"
	"            vec2 o = at * 2.0 - 1.0;\n"
	"            float w = exp(-1.2 * dot(o, o));\n"
	"            int b = int((s + 16.0) * 2.0);\n"
	"            bins[b] += w;\n"
	"            sums[b] += w * s;\n"
	"            total += w;\n"
	"        }\n"
	"    }\n"
	"    float low = total * 0.15;\n"
	"    float high = total * 0.95;\n"
	"    float run = 0.0;\n"
	"    float sum = 0.0;\n"
	"    float used = 0.0;\n"
	"    for (int i = 0; i < 48; i++) {\n"
	"        float take = max(min(run + bins[i], high) - max(run, low), 0.0);\n"
	"        if (take > 0.0) { sum += sums[i] / bins[i] * take; used += take; }\n"
	"        run += bins[i];\n"
	"    }\n"
	"    float mean = used > 0.0 ? sum / used : -2.47;\n"
	"    float goal = clamp(0.8 * (-2.47 - mean), bounds.x, bounds.y);\n"
	"    float old = texelFetch(beforeMap, ivec2(0), 0).r;\n"
	"    float k = meter.y > 0.5 ? 1.0 : goal < old ? meter.z : meter.w;\n"
	"    finalColor = vec4(k >= 1.0 ? goal : mix(old, goal, k), mean, goal, 1.0);\n"
	"}\n";

static const gchar rt_expose_fs[] =
	RT_FS
	"uniform sampler2D sourceMap;\n"
	"uniform sampler2D meterMap;\n"
	"uniform vec2 stops;\n"        /* added, 1 with a meter */
	"void main() {\n"
	"    vec4 c = textureLod(sourceMap, uv, 0.0);\n"
	"    float e = stops.x;\n"
	"    if (stops.y > 0.5) e += texelFetch(meterMap, ivec2(0), 0).r;\n"
	"    finalColor = vec4(min(max(c.rgb, vec3(0.0)) * exp2(e / 2.2), vec3(1000.0)), c.a);\n"
	"}\n";
