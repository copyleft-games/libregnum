/* lrg-water-sea-glsl.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shaders of lrg-water-sea.c.  Colours are linear in them; what goes out is
 * display-encoded unless the frame is linear.
 */

#pragma once

#include "lrg-glsl-private.h"
#include "lrg-light-set-private.h"
#include "../lighting/lrg-environment-glsl-private.h"

/* The sum of the waves at rest places @q (from the origin): the way of the
 * water, how it tilts and how it is drawn together.  Waves shorter than @cell can
 * show are left out of @move. */
#define SEA_WAVES_GLSL \
	"uniform int waveCount;\n" \
	/* two rows of a picture: as uniforms they would take all that a vertex shader \
	 * is sure to have */ \
	"uniform sampler2D waveTex;\n" \
	"vec4 wave_a(int i) { return texelFetch(waveTex, ivec2(i, 0), 0); }\n" \
	"vec4 wave_b(int i) { return texelFetch(waveTex, ivec2(i, 1), 0); }\n" \
	"uniform vec4 seaLevel;\n"          /* level, lift, significant height, breaks */ \
	"uniform int hasGround;\n" \
	"uniform vec4 groundMap;\n"         /* corner from the origin, 1 / cell, cells */ \
	"uniform sampler2D groundTex;\n" \
	"uniform float groundBase;\n"      /* what its numbers count from */ \
	"uniform vec4 nearMap;\n" \
	"uniform sampler2D nearTex;\n" \
	"uniform vec4 surfMap;\n" \
	"uniform sampler2D surfTex;\n" \
	"vec2 map_uv(vec2 p, vec4 m) { return ((p - m.xy) * m.z + 0.5) / max(m.w, 1.0); }\n" \
	"float map_in(vec2 uv, vec4 m) {\n" \
	"    if (m.w < 1.0) return 0.0;\n" \
	"    vec2 e = min(uv, 1.0 - uv) * m.w;\n" \
	"    return clamp(min(e.x, e.y) - 1.0, 0.0, 1.0);\n" \
	"}\n" \
	/* how much of the waves a depth leaves (_lrg_surf_share()) */ \
	"float ground_share(vec2 p) {\n" \
	"    if (hasGround == 0) return 1.0;\n" \
	"    float d = seaLevel.x - groundBase - textureLod(groundTex, clamp(map_uv(p, groundMap), 0.0, 1.0), 0.0).r;\n" \
	"    if (d <= 0.0) return 0.0;\n" \
	"    return d > 5.0 * seaLevel.z ? 1.0 : tanh(0.6 * d / max(seaLevel.z, 1e-3));\n" \
	"}\n" \
	"vec4 surf_at(vec2 p) {\n" \
	"    vec2 uv = map_uv(p, surfMap);\n" \
	"    float w = map_in(uv, surfMap);\n" \
	"    if (w <= 0.0) return vec4(0.0);\n" \
	"    vec4 s = textureLod(surfTex, uv, 0.0);\n" \
	"    s.z *= w;\n" \
	"    return s;\n" \
	"}\n" \
	"float near_at(vec2 q) {\n" \
	"    vec2 uv = map_uv(q, nearMap);\n" \
	"    float w = map_in(uv, nearMap);\n" \
	"    return w > 0.0 ? w * textureLod(nearTex, uv, 0.0).r : 0.0;\n" \
	"}\n"

/* How the surface tilts at a place at rest (x, y), how much it is drawn together
 * (z), and the slope variance of the waves a pixel is too large for (w). */
#define SEA_SLOPES_GLSL \
	/* cosine and sine to a thousandth, from parabolas */ \
	"vec2 turned(float t) {\n" \
	"    vec2 f = fract(vec2(t, t - 1.5707963) * 0.15915494 + 0.75) - 0.5;\n" \
	"    vec2 y = f * (8.0 - 16.0 * abs(f));\n" \
	"    return y * (0.775 + 0.225 * abs(y));\n" \
	"}\n" \
	"vec4 sum_slopes(vec2 q, float pixel) {\n" \
	"    vec2 rise = vec2(0.0);\n" \
	"    vec3 pull = vec3(0.0);\n" \
	"    float gone = 0.0;\n" \
	"    for (int i = 0; i < waveCount; i++) {\n" \
	"        vec4 a = wave_a(i);\n" \
	"        vec4 b = wave_b(i);\n" \
	/* the longest come first: from here on none is to be seen */ \
	"        if (pixel * a.w > 2.3) { gone += b.z; break; }\n" \
	"        float ka = a.w * a.z;\n" \
	"        float seen = clamp((2.3 - pixel * a.w) / 1.3, 0.0, 1.0);\n" \
	"        gone += 0.5 * ka * ka * (1.0 - seen * seen);\n" \
	"        vec2 cs = turned(a.w * dot(a.xy, q) + b.x);\n" \
	"        rise += a.xy * (ka * seen * cs.x);\n" \
	"        pull -= (ka * seen * b.y * cs.y) * vec3(a.x * a.x, a.y * a.y, a.x * a.y);\n" \
	"    }\n" \
	"    float jac = (1.0 + pull.x) * (1.0 + pull.y) - pull.z * pull.z;\n" \
	"    return vec4(vec2((1.0 + pull.y) * rise.x - pull.z * rise.y, (1.0 + pull.x) * rise.y - pull.z * rise.x) / max(jac, 0.2), jac, gone);\n" \
	"}\n"

/* The slopes of the water around the camera, once for all pixels that see it:
 * three squares side by side, each twice as wide as the one before. */
static const gchar slopes_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform vec4 square;\n"           /* corner from the origin, metres a pixel, first pixel */
	SEA_WAVES_GLSL
	SEA_SLOPES_GLSL
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    vec2 q = square.xy + (gl_FragCoord.xy - vec2(square.w, 0.0)) * square.z;\n"
	"    finalColor = sum_slopes(q, square.z);\n"
	"}\n";

static const gchar sea_vs[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"uniform mat4 mvp;\n"
	"uniform vec4 ring;\n"              /* place of its middle from the origin, cell, half its width in cells */
	"uniform vec4 eyeRel;\n"            /* the camera from the origin, x and z; the origin in the world */
	"uniform int lit;\n"
	SEA_WAVES_GLSL
	LRG_LIGHT_SAMPLE_GLSL
	"out vec3 fragPosition;\n"
	"out vec2 rest;\n"
	"out vec3 vLight;\n"
	"void main() {\n"
	"    vec2 grid = vertexPosition.xz;\n"
	"    vec2 q = ring.xy + grid * ring.z;\n"
	/* towards the edge of a ring its odd points slide onto the even ones, so
	 * that it fits the next one, whose cells are twice as large */
	"    vec2 far = abs(grid) / ring.w;\n"
	"    float k = smoothstep(0.75, 0.95, max(far.x, far.y));\n"
	"    q -= (fract(grid * 0.5) * 2.0) * ring.z * k;\n"
	"    float cell = ring.z * (1.0 + k);\n"
	"    vec3 move = vec3(0.0);\n"
	"    for (int i = 0; i < waveCount; i++) {\n"
	"        vec4 w = wave_a(i);\n"
	"        float seen = clamp(3.1415927 / (w.w * cell) - 1.0, 0.0, 1.0);\n"
	"        if (seen <= 0.0) continue;\n"
	"        vec4 b = wave_b(i);\n"
	"        float t = w.w * dot(w.xy, q) + b.x;\n"
	"        float a = w.z * seen;\n"
	"        move.xz += b.y * a * cos(t) * w.xy;\n"
	"        move.y += a * sin(t);\n"
	"    }\n"
	"    float share = ground_share(q);\n"
	"    vec2 p = q + move.xz * share;\n"
	"    float y = seaLevel.x + share * (seaLevel.y + move.y);\n"
	"    vec4 surf = surf_at(p);\n"
	"    y = mix(y, seaLevel.x + surf.x, surf.z) + share * near_at(q);\n"
	"    fragPosition = vec3(p.x + eyeRel.z, y, p.y + eyeRel.w);\n"
	"    rest = q;\n"
	"    vLight = lit == 1 ? lrg_light_sample(fragPosition) : vec3(1.0);\n"
	"    gl_Position = mvp * vec4(fragPosition, 1.0);\n"
	"}\n";

/* What water does to light, shared by what is seen through the surface and by
 * what is seen in it. */
#define SEA_WATER_GLSL \
	"uniform vec3 absorb;\n" \
	"uniform vec3 scatter;\n" \
	"uniform vec4 lightDown;\n"         /* the sun's way in the water (down), its share of the light */ \
	"uniform float causticSize;\n"      /* m */ \
	"uniform float causticShare;\n" \
	"uniform sampler2D causticTex;\n" \
	"uniform vec3 glintColor;\n" \
	"uniform vec3 daylight;\n"          /* linear */ \
	/* what fades with depth (Kirk 1984: the root of a2 + 0.256 a b, over the cosine) */ \
	"vec3 fade_down() { return sqrt(absorb * absorb + 0.256 * absorb * scatter) / max(-lightDown.y, 0.6); }\n" \
	/* what is lost on the way to the eye; most of what is scattered goes on nearly straight */ \
	"vec3 lost() { return absorb + 0.35 * scatter; }\n" \
	/* what deep water sends back up (Morel and Prieur 1977: 0.33 bb / a, bb 2 % of b) */ \
	"vec3 sent_back() { return 0.33 * 0.02 * scatter / (absorb + 0.02 * scatter + 1e-5); }\n" \
	/* how bright water without end is, seen along r from a depth of z */ \
	"vec3 glow(vec3 r, float z) {\n" \
	"    float up = smoothstep(-0.6, 1.0, r.y);\n" \
	"    float sun = pow(max(dot(r, -lightDown.xyz), 0.0), 6.0);\n" \
	"    return sent_back() * (1.0 + 4.0 * up * up + 5.0 * sun * lightDown.w) * exp(-fade_down() * max(z, 0.0)) * daylight;\n" \
	"}\n" \
	/* what a way of len from an eye at depth z has scattered into it */ \
	"vec3 filled(vec3 way, float z, float len) {\n" \
	"    vec3 k = lost();\n" \
	"    vec3 all = max(k - fade_down() * way.y, 0.05 * k + 1e-4);\n" \
	"    return min(glow(way, z) * k / all * (1.0 - exp(-all * min(len, 1e3))), vec3(8.0));\n" \
	"}\n" \
	/* the sun's pattern in the water on the way, as beams */ \
	"float beams(vec3 eye, vec3 way, float len, float level) {\n" \
	"    if (causticShare <= 0.0) return 1.0;\n" \
	"    float sum = 0.0;\n" \
	"    float reach = min(len, 14.0);\n" \
	"    float shake = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n" \
	"    for (int i = 0; i < 8; i++) {\n" \
	"        vec3 q = eye + way * (reach * (float(i) + shake) / 8.0);\n" \
	"        float deep = level - q.y;\n" \
	"        if (deep <= 0.0) { sum += 1.0; continue; }\n" \
	"        vec2 at = (q.xz - lightDown.xz / max(-lightDown.y, 0.3) * deep) / causticSize;\n" \
	"        vec4 s = textureLod(causticTex, at * 0.6, 3.0);\n" \
	"        sum += mix(1.0, mix(s.g, s.b, clamp(deep / 8.0, 0.0, 1.0)), exp(-0.06 * deep));\n" \
	"    }\n" \
	"    return mix(1.0, sum / 8.0, 0.75 * causticShare * lightDown.w * (1.0 - exp(-0.5 * reach)));\n" \
	"}\n" \
	/* the light that comes to a place z under the surface, 1 at the top */ \
	"vec3 caustic_light(vec3 p, float z) {\n" \
	"    vec3 deep = exp(-fade_down() * max(z, 0.0));\n" \
	"    if (causticShare <= 0.0 || z <= 0.0) return deep;\n" \
	"    vec2 uv = (p.xz - lightDown.xz / max(-lightDown.y, 0.3) * z) / causticSize;\n" \
	/* two copies that repeat at other places: the eye finds no square */ \
	"    vec4 c = texture(causticTex, uv) * texture(causticTex, mat2(0.79, 0.61, -0.61, 0.79) * uv * 0.73 + 0.31);\n" \
	/* pictures for 1/2, 2, 8 and 32 m */ \
	"    float s = clamp(log2(max(z, 0.5)) * 0.5 + 0.5, 0.0, 3.0);\n" \
	"    float f = s < 1.0 ? mix(c.r, c.g, s) : (s < 2.0 ? mix(c.g, c.b, s - 1.0) : mix(c.b, c.a, s - 2.0));\n" \
	"    f = mix(1.0, f, clamp(z / 0.3, 0.0, 1.0) * causticShare * lightDown.w * exp(-0.08 * z));\n" \
	"    return deep * f;\n" \
	"}\n"

static const gchar sea_fs[] =
	LRG_GLSL_HEADER
	"in vec3 fragPosition;\n"
	"in vec2 rest;\n"
	"in vec3 vLight;\n"
	"uniform vec4 inner;\n"             /* what finer rings draw: middle, half its width */
	"uniform vec4 eyeRel;\n"
	"uniform vec4 surfacePlane;\n"     /* as in the pass for what is in the water */
	"uniform vec3 viewPos;\n"
	"uniform vec3 foamColor;\n"
	"uniform vec3 skyHorizon;\n"
	"uniform vec3 skyZenith;\n"
	"uniform vec3 sunDir;\n"
	"uniform vec4 optics;\n"
	"uniform int hasScene;\n"
	"uniform sampler2D sceneTex;\n"
	"uniform vec2 screenSize;\n"
	"uniform mat4 viewProj;\n"
	"uniform mat4 invViewProj;\n"
	"uniform int hasDepth;\n"
	"uniform sampler2D depthTex;\n"
	"uniform vec3 depthLin;\n"
	"uniform int marched;\n"
	"uniform vec3 surfaceEx;\n"         /* environment share, roughness, index of refraction */
	"uniform vec4 ripple;\n"            /* slope, 1 / size, time, scene mip levels */
	"uniform int outputLinear;\n"
	"uniform sampler2D rippleTex;\n"
	"uniform vec4 foamMap;\n"
	"uniform sampler2D foamTex;\n"
	"uniform int hullCount;\n"
	"uniform vec4 hulls[8];\n"          /* what floats: middle, half its length and width */
	"uniform vec4 hullWay[8];\n"        /* where its length points */
	SEA_WAVES_GLSL
	SEA_SLOPES_GLSL
	SEA_WATER_GLSL
	LRG_FOG_GLSL
	"uniform vec4 squares[3];\n"       /* corner from the origin, 1 / metres a pixel, first pixel; z 0: none */
	"uniform sampler2D slopeTex;\n"
	"vec4 slopes(vec2 q, float pixel) {\n"
	"    for (int i = 0; i < 3; i++) {\n"
	"        vec2 at = (q - squares[i].xy) * squares[i].z;\n"
	"        if (squares[i].z > 0.0 && min(at.x, at.y) > 1.0 && max(at.x, at.y) < 255.0 && pixel * squares[i].z < 3.0)\n"
	"            return textureLod(slopeTex, vec2(at.x + squares[i].w, at.y) / vec2(768.0, 256.0), 0.0);\n"
	"    }\n"
	"    return sum_slopes(q, pixel);\n"
	"}\n"
	"const float LRG_PI = 3.14159265;\n"
	"vec3 lrg_to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"
	"vec3 lrg_to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
	LRG_ENV_GLSL
	"out vec4 finalColor;\n"
	"vec3 scene(vec2 uv, float lod) {\n"
	"    vec3 c = textureLod(sceneTex, uv, lod).rgb;\n"
	"    return outputLinear == 1 ? c : lrg_to_linear(c);\n"
	"}\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return depthLin.z > 0.5 ? (depthLin.y - z) / depthLin.x : depthLin.y / (z + depthLin.x);\n"
	"}\n"
	"vec3 project(vec3 p, out bool front) {\n"
	"    vec4 c = viewProj * vec4(p, 1.0);\n"
	"    front = c.w > 1e-4;\n"
	"    return c.xyz / max(c.w, 1e-4) * 0.5 + 0.5;\n"
	"}\n"
	"vec3 unproject(vec2 uv, float d) {\n"
	"    vec4 p = invViewProj * vec4(vec3(uv, d) * 2.0 - 1.0, 1.0);\n"
	"    return p.xyz / p.w;\n"
	"}\n"
	"vec2 fold_uv(vec2 s) { return vec2(1.0 - abs(1.0 - mod(s.x, 2.0)), s.y); }\n"
	/* the way r from p against the captured depth; z: how much to trust it, w: how far */
	"vec4 march(vec3 p, vec3 r, float most, int steps) {\n"
	"    float reach = clamp(optics.w, 0.01, most);\n"
	"    float t0 = 0.0;\n"
	"    for (int i = 1; i <= steps; i++) {\n"
	"        float k = float(i) / float(steps);\n"
	"        float t = reach * k * k;\n"
	"        bool front;\n"
	"        vec3 s = project(p + r * t, front);\n"
	"        if (!front || s.x < -0.25 || s.x > 1.25 || s.y < 0.0 || s.y > 1.0 || s.z > 1.0) return vec4(0.0);\n"
	"        float d = textureLod(depthTex, fold_uv(s.xy), 0.0).r;\n"
	"        float behind = view_dist(s.z) - view_dist(d);\n"
	"        if (d < 1.0 && behind > 0.0 && behind < 1.5 * (t - t0) + 0.05 * reach * k) {\n"
	"            float a = t0;\n"
	"            float b = t;\n"
	"            for (int j = 0; j < 5; j++) {\n"
	"                float m = 0.5 * (a + b);\n"
	"                vec3 q = project(p + r * m, front);\n"
	"                if (view_dist(q.z) > view_dist(textureLod(depthTex, fold_uv(q.xy), 0.0).r)) b = m; else a = m;\n"
	"            }\n"
	"            s = project(p + r * b, front);\n"
	"            vec2 e = smoothstep(vec2(-0.25, 0.0), vec2(0.0, 0.04), s.xy) * (1.0 - smoothstep(vec2(1.0, 0.96), vec2(1.25, 1.0), s.xy));\n"
	"            return vec4(fold_uv(s.xy), e.x * e.y * (1.0 - smoothstep(0.8, 1.0, k)), b);\n"
	"        }\n"
	"        t0 = t;\n"
	"    }\n"
	"    return vec4(0.0);\n"
	"}\n"
	"float hash12(vec2 p) {\n"
	"    vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
	"    p3 += dot(p3, p3.yzx + 33.33);\n"
	"    return fract((p3.x + p3.y) * p3.z);\n"
	"}\n"
	"float vnoise(vec2 p) {\n"
	"    vec2 i = floor(p);\n"
	"    vec2 f = fract(p);\n"
	"    vec2 u = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x), mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x), u.y);\n"
	"}\n"
	/* the share of light that comes back from between two clear things (Fresnel) */
	"float fresnel(float ci, float n) {\n"
	"    float s2 = (1.0 - ci * ci) / (n * n);\n"
	"    if (s2 >= 1.0) return 1.0;\n"
	"    float ct = sqrt(1.0 - s2);\n"
	"    float rs = (ci - n * ct) / (ci + n * ct);\n"
	"    float rp = (n * ci - ct) / (n * ci + ct);\n"
	"    return 0.5 * (rs * rs + rp * rp);\n"
	"}\n"
	"vec3 sky_at(vec3 r, float rough, vec3 at) {\n"
	"    vec3 sky = lrg_to_linear(mix(skyHorizon, skyZenith, sqrt(clamp(r.y, 0.0, 1.0))));\n"
	"    if (surfaceEx.x > 0.0 && lrg_env_active()) {\n"
	"        lrg_env_set_point(at);\n"
	"        sky = mix(sky, lrg_env_specular(r, r, rough), surfaceEx.x);\n"
	"    }\n"
	"    return sky;\n"
	"}\n"
	"void main() {\n"
	"    vec2 off = abs(rest - inner.xy);\n"
	"    if (max(off.x, off.y) < inner.z) discard;\n"
	/* there is no water where a hull is */
	"    for (int i = 0; i < hullCount; i++) {\n"
	"        vec2 d = fragPosition.xz - eyeRel.zw - hulls[i].xy;\n"
	"        vec2 h = abs(vec2(dot(d, hullWay[i].xy), dot(d, vec2(-hullWay[i].y, hullWay[i].x))));\n"
	"        if (h.x < hulls[i].z && h.y < hulls[i].w) discard;\n"
	"    }\n"
	"    vec2 fw = fwidth(rest);\n"
	"    float pixel = max(fw.x, fw.y);\n"
	"    float share = ground_share(rest);\n"
	"    vec4 tilt = slopes(rest, pixel);\n"
	"    vec2 slope = tilt.xy * share;\n"
	"    float jac = 1.0 + (tilt.z - 1.0) * share;\n"
	"    float gone = tilt.w * share * share;\n"
	"    vec2 place = fragPosition.xz - eyeRel.zw;\n"
	"    vec4 surf = surf_at(place);\n"
	"    if (surf.z > 0.0) {\n"
	"        float h = 1.0 / surfMap.z;\n"
	"        vec2 g = vec2(surf_at(place + vec2(h, 0.0)).x - surf_at(place - vec2(h, 0.0)).x,\n"
	"                      surf_at(place + vec2(0.0, h)).x - surf_at(place - vec2(0.0, h)).x) / (2.0 * h);\n"
	"        slope = mix(slope, clamp(g, -1.5, 1.5), surf.z);\n"
	"    }\n"
	"    if (nearMap.w >= 1.0) {\n"
	"        float h = 1.0 / nearMap.z;\n"
	"        slope += share * vec2(near_at(rest + vec2(h, 0.0)) - near_at(rest - vec2(h, 0.0)),\n"
	"                              near_at(rest + vec2(0.0, h)) - near_at(rest - vec2(0.0, h))) / (2.0 * h);\n"
	"    }\n"
	/* where the ground stands out of the water there is none */
	"    if (hasGround == 1 && surf.z > 0.5 && surf.y < 0.004) discard;\n"
	"    if (ripple.x > 0.0) {\n"
	"        vec2 q = rest * ripple.y;\n"
	"        vec3 a = texture(rippleTex, q + vec2(0.083, 0.056) * ripple.z).rgb;\n"
	"        vec3 b = texture(rippleTex, mat2(0.8, 0.6, -0.6, 0.8) * q * 2.17 - vec2(0.080, 0.150) * ripple.z).rgb;\n"
	"        vec2 sa = a.rg * 2.0 - 1.0;\n"
	"        vec2 sb = b.rg * 2.0 - 1.0;\n"
	"        float k = ripple.x * 0.7;\n"
	"        slope += k * (sa + vec2(0.8 * sb.x + 0.6 * sb.y, 0.8 * sb.y - 0.6 * sb.x));\n"
	"        gone += k * k * (max(2.0 * a.b - dot(sa, sa), 0.0) + max(2.0 * b.b - dot(sb, sb), 0.0));\n"
	"    }\n"
	"    vec3 n = normalize(vec3(-slope.x, 1.0, -slope.y));\n"
	"    vec3 toEye = viewPos - fragPosition;\n"
	"    float away = length(toEye);\n"
	"    vec3 v = toEye / max(away, 1e-4);\n"
	"    bool under = !gl_FrontFacing;\n"
	"    float rough = clamp(sqrt(sqrt(pow(surfaceEx.y, 4.0) + gone)), 0.0, 1.0);\n"
	"    vec2 suv = gl_FragCoord.xy / screenSize;\n"
	"    float lod = rough * ripple.w;\n"
	/* foam: what lasts near the player, elsewhere where the waves fall over */
	"    vec2 fuv = map_uv(rest, foamMap);\n"
	"    float known = map_in(fuv, foamMap);\n"
	"    float broken = 1.0 - smoothstep(seaLevel.w - 0.05, seaLevel.w + 0.03, jac);\n"
	/* far away one pixel holds many caps: the share the wind makes of them */
	"    float raw = textureLod(foamTex, fuv, 0.0).r * known;\n"
	"    float other = max(broken * (1.0 - smoothstep(1.0, 6.0, pixel)) * (1.0 - known), surf.w * surf.z);\n"
	"    if (hasGround == 1 && surf.z > 0.0) other = max(other, surf.z * 0.5 * (1.0 - smoothstep(0.0, 0.12, surf.y)));\n"
	/* on a beach further off than the surf's square the edge is white too */
	"    if (hasGround == 1 && surf.z < 1.0 && pixel < 4.0) {\n"
	"        float shoal = fragPosition.y - groundBase - textureLod(groundTex, clamp(map_uv(place, groundMap), 0.0, 1.0), 0.0).r;\n"
	"        other = max(other, 0.5 * (1.0 - surf.z) * (1.0 - smoothstep(0.0, 0.12, shoal)));\n"
	"    }\n"
	"    float foam = 0.0;\n"
	"    float fine = 0.5;\n"
	"    if (max(raw, other) > 0.002) {\n"
	/* the water stirs it: nothing of the map's cells is seen, nor of the noise's */
	"        vec2 warp = vec2(vnoise(rest * 1.3 + 3.1), vnoise(rest * 1.3 + 17.7)) - 0.5;\n"
	"        vec2 curl = vec2(vnoise(rest * 4.1 + 5.3), vnoise(rest * 4.1 + 29.1)) - 0.5;\n"
	"        float there = textureLod(foamTex, map_uv(rest + 1.1 * warp + 0.45 * curl, foamMap), 0.0).r * known;\n"
	"        foam = max(there * smoothstep(0.0, 0.03, raw), other);\n"
	/* it is a net of bubbles that thins out as it gets old */
	"        vec2 q = rest + 0.6 * warp + 0.22 * curl;\n"
	"        float lace = 1.0 - abs(vnoise(mat2(0.8, 0.6, -0.6, 0.8) * q * 2.1 + ripple.z * 0.1) * 2.0 - 1.0);\n"
	"        fine = 1.0 - abs(vnoise(mat2(0.28, 0.96, -0.96, 0.28) * q * 6.3 - ripple.z * 0.07) * 2.0 - 1.0);\n"
	"        float close = 1.0 - smoothstep(0.02, 0.08, pixel);\n"
	"        float tiny = close > 0.0 ? mix(0.5, 1.0 - abs(vnoise(mat2(0.6, 0.8, -0.8, 0.6) * q * 17.0) * 2.0 - 1.0), close) : 0.5;\n"
	"        float grain = close > 0.0 ? mix(0.5, vnoise(rest * 53.0), close) : 0.5;\n"
	"        float net = 0.42 * lace + 0.34 * fine + 0.24 * tiny;\n"
	"        foam = smoothstep(1.0 - foam, 1.28 - 0.5 * foam, net + 0.35 * foam) * smoothstep(0.0, 0.1, foam) * (0.75 + 0.25 * grain);\n"
	"        fine = 0.5 * (fine + tiny);\n"
	"    }\n"
	"    vec3 white = lrg_to_linear(foamColor) * vLight * (0.45 + 0.45 * clamp(dot(n, -normalize(sunDir)), 0.0, 1.0)) * (0.75 + 0.25 * fine);\n"
	"    vec3 c;\n"
	"    if (!under) {\n"
	"        if (dot(n, v) < 0.02) n = normalize(n + v * (0.02 - dot(n, v)));\n"
	"        float cosv = clamp(dot(n, v), 0.0, 1.0);\n"
	/* rough water sends less back at low angles than a mirror does */
	"        float f = fresnel(cosv, surfaceEx.z);\n"
	"        f = mix(f, min(f, 0.02 + 0.98 * pow(1.0 - cosv, 5.0) / (1.0 + 22.0 * rough * rough)), 0.85);\n"
	"        vec3 r = reflect(-v, n);\n"
	"        r.y = abs(r.y);\n"
	"        vec3 refl = sky_at(r, rough, fragPosition);\n"
	"        vec3 body = sent_back() * daylight * vLight;\n"
	/* a crest with the sun behind it lets light through */
	"        float crest = clamp((fragPosition.y - seaLevel.x) / max(seaLevel.z, 0.3), 0.0, 1.5);\n"
	"        float through = pow(clamp(dot(-v, -normalize(sunDir)) * 0.5 + 0.5, 0.0, 1.0), 4.0) * crest * (1.0 - cosv);\n"
	"        body += through * 1.2 * exp(-absorb * 6.0) * scatter / (absorb + scatter) * 0.12 * daylight * vLight;\n"
	"        vec3 refr = body;\n"
	"        if (hasScene == 1) {\n"
	"            if (marched == 1 && hasDepth == 1 && f > 0.03 && away < 200.0) {\n"
	"                vec4 hit = march(fragPosition + n * 0.02, r, 1e4, 16);\n"
	"                if (hit.z > 0.0) refl = mix(refl, scene(hit.xy, lod), hit.z * optics.y);\n"
	"            }\n"
	"            vec2 tuv = clamp(suv + n.xz * optics.z, vec2(0.001), vec2(0.999));\n"
	"            if (hasDepth == 1) {\n"
	"                float here = view_dist(gl_FragCoord.z);\n"
	"                float d = textureLod(depthTex, suv, 0.0).r;\n"
	"                tuv = clamp(suv + n.xz * optics.z * clamp((view_dist(d) - here) * 2.0, 0.0, 1.0), vec2(0.001), vec2(0.999));\n"
	"                float dt = textureLod(depthTex, tuv, 0.0).r;\n"
	"                if (view_dist(dt) < here) { tuv = suv; dt = d; }\n"
	"                vec3 bed = unproject(tuv, dt);\n"
	"                float len = dt >= 1.0 ? 1e4 : distance(bed, fragPosition);\n"
	"                float z = max(fragPosition.y - bed.y, 0.0);\n"
	"                vec3 t = exp(-lost() * len);\n"
	"                refr = scene(tuv, 0.0) * t * caustic_light(bed, z) + body * (1.0 - t * exp(-fade_down() * min(z, 1e3)));\n"
	"            } else\n"
	"                refr = mix(body, scene(tuv, 0.0), 0.3 * optics.x);\n"
	"        }\n"
	"        c = mix(refr, refl, f);\n"
	/* the sun as a lobe as wide as the slopes that are too small to see */
	"        vec3 h = normalize(v - normalize(sunDir));\n"
	"        float a2 = max(pow(rough, 4.0), 2e-5);\n"
	"        float nh = max(dot(n, h), 0.0);\n"
	"        float dd = nh * nh * (a2 - 1.0) + 1.0;\n"
	"        float ndf = a2 / (LRG_PI * dd * dd);\n"
	"        float spec = ndf * fresnel(max(dot(v, h), 0.0), surfaceEx.z) / (4.0 * max(cosv, 0.1));\n"
	"        c += lrg_to_linear(glintColor) * min(spec * 3.0, 60.0) * step(0.0, -sunDir.y);\n"
	"        c = mix(c, white, foam * 0.9);\n"
	"        float mist = lrg_fog_amount(fragPosition);\n"
	"        c = mix(c, lrg_to_linear(fogColor.rgb), mist);\n"
	"    } else {\n"
	/* from below: Snell's window, and beyond it a mirror */
	"        n = -n;\n"
	"        float ci = clamp(dot(n, v), 0.0, 1.0);\n"
	"        float back = fresnel(ci, 1.0 / surfaceEx.z);\n"
	"        float z = max(surfacePlane.z - viewPos.y, 0.0);\n"
	"        vec3 kept = exp(-lost() * away);\n"
	"        bool seen = max(kept.r, max(kept.g, kept.b)) > 0.02;\n"
	"        vec3 r = reflect(-v, n);\n"
	"        vec3 mirror = glow(r, 0.0);\n"
	"        vec3 above = vec3(0.0);\n"
	"        if (back < 1.0 && seen) {\n"
	"            vec3 t = refract(-v, n, surfaceEx.z);\n"
	"            t.y = max(t.y, 0.0);\n"
	"            above = sky_at(t, rough, fragPosition);\n"
	"            vec3 l = -normalize(sunDir);\n"
	"            float s = max(dot(normalize(t), l), 0.0);\n"
	"            above += lrg_to_linear(glintColor) * (40.0 * smoothstep(0.9992, 0.9999, s) + 2.5 * pow(s, 90.0));\n"
	"            if (hasScene == 1 && hasDepth == 1 && away < 30.0) {\n"
	/* what stands above the water, where the frame has it */
	"                vec4 hit = march(fragPosition - n * 0.02, normalize(t), 12.0, 8);\n"
	"                if (hit.z > 0.0) above = mix(above, scene(hit.xy, 0.0), hit.z);\n"
	"            }\n"
	"        }\n"
	"        if (hasScene == 1 && hasDepth == 1 && back > 0.05 && away < 40.0) {\n"
	"            vec4 hit = march(fragPosition + n * 0.02, r, 16.0, 10);\n"
	"            if (hit.z > 0.0) {\n"
	"                vec3 t = exp(-lost() * hit.w);\n"
	"                mirror = mix(mirror, scene(hit.xy, 0.0) * t + glow(r, 0.0) * (1.0 - t), hit.z);\n"
	"            }\n"
	"        }\n"
	"        c = mix(above, mirror, back);\n"
	/* foam from below is a shadow with light around it */
	"        c = mix(c, 0.35 * daylight * sent_back() * 6.0 + 0.10 * daylight, foam * 0.6);\n"
	"        c = c * kept + filled(-v, z, away) * beams(viewPos, -v, away, surfacePlane.z);\n"
	"    }\n"
	"    finalColor = vec4(outputLinear == 1 ? c : lrg_to_display(c), 1.0);\n"
	"}\n";

static const gchar sea_depth_fs[] =
	LRG_GLSL_HEADER
	"in vec3 fragPosition;\n"
	"in vec2 rest;\n"
	"in vec3 vLight;\n"
	"uniform vec4 inner;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    vec2 off = abs(rest - inner.xy);\n"
	"    if (max(off.x, off.y) < inner.z) discard;\n"
	"    finalColor = vec4(fragPosition + 0.0 * vLight, 1.0);\n"
	"}\n";

static const gchar full_vs[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"out vec2 uv;\n"
	"void main() {\n"
	"    uv = vertexPosition.xy * 0.5 + 0.5;\n"
	"    gl_Position = vec4(vertexPosition.xy, 0.0, 1.0);\n"
	"}\n";

/* What stands in the water, seen from in it. */
static const gchar below_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D sceneTex;\n"
	"uniform sampler2D depthTex;\n"
	"uniform mat4 invViewProj;\n"
	"uniform vec3 viewPos;\n"
	"uniform vec4 surfacePlane;\n"      /* the surface at the eye: slopes, height, 0 */
	"uniform int outputLinear;\n"
	SEA_WATER_GLSL
	"out vec4 finalColor;\n"
	"vec3 lrg_to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"
	"vec3 lrg_to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
	"vec3 unproject(vec2 at, float d) {\n"
	"    vec4 p = invViewProj * vec4(vec3(at, d) * 2.0 - 1.0, 1.0);\n"
	"    return p.xyz / p.w;\n"
	"}\n"
	"void main() {\n"
	"    vec3 near = unproject(uv, 0.0);\n"
	"    float wet = surfacePlane.z + dot(surfacePlane.xy, near.xz - viewPos.xz) - near.y;\n"
	"    if (wet < 0.0) discard;\n"
	"    float d = textureLod(depthTex, uv, 0.0).r;\n"
	"    vec3 c = textureLod(sceneTex, uv, 0.0).rgb;\n"
	"    if (outputLinear == 0) c = lrg_to_linear(c);\n"
	"    vec3 p = unproject(uv, d);\n"
	"    vec3 way = p - viewPos;\n"
	"    float len = length(way);\n"
	"    way /= max(len, 1e-4);\n"
	"    float level = surfacePlane.z;\n"
	"    float z = level - p.y;\n"
	"    float eyeDeep = max(level - viewPos.y, 0.0);\n"
	/* a way that ends above the water leaves it at the surface */
	"    if (z < 0.0 && way.y > 1e-4) len = min(len, eyeDeep / way.y);\n"
	"    if (d >= 1.0) { len = 1e4; }\n"
	"    vec3 k = lost();\n"
	"    vec3 t = exp(-k * len);\n"
	/* the surface will be drawn over this: no beams for what nobody sees */
	"    bool hidden = way.y > 0.2 && (d >= 1.0 || z < -1.0);\n"
	"    if (d < 1.0 && z > 0.0) {\n"
	/* only what faces up gets the sun's pattern */
	"        vec3 n = normalize(cross(dFdx(p), dFdy(p)) + vec3(0.0, 1e-6, 0.0));\n"
	"        if (dot(n, way) > 0.0) n = -n;\n"
	"        vec3 flatLight = exp(-fade_down() * z);\n"
	"        c *= mix(flatLight, caustic_light(p, z), clamp(n.y * 1.4 - 0.1, 0.0, 1.0));\n"
	"    }\n"
	/* light that is scattered into the way, which fades with its own depth */
	"    vec3 fog = filled(way, eyeDeep, len);\n"
	"    if (!hidden) fog *= beams(viewPos, way, len, level);\n"
	"    c = c * t + fog;\n"
	/* the edge of the water on the glass */
	"    c *= 0.25 + 0.75 * smoothstep(0.0, 0.004, wet);\n"
	"    finalColor = vec4(outputLinear == 1 ? c : lrg_to_display(c), 1.0);\n"
	"}\n";

/* Water that runs off the lens. */
static const gchar lens_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"uniform sampler2D sceneTex;\n"
	"uniform vec2 screenSize;\n"
	"uniform vec2 lens;\n"              /* how much, time */
	"out vec4 finalColor;\n"
	"float hash12(vec2 p) {\n"
	"    vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
	"    p3 += dot(p3, p3.yzx + 33.33);\n"
	"    return fract((p3.x + p3.y) * p3.z);\n"
	"}\n"
	/* one drop in some of the cells: its slope */
	"vec3 drops(vec2 p, float size, float run, float share) {\n"
	"    vec2 q = p / size;\n"
	"    float col = floor(q.x);\n"
	"    q.y += run * (0.5 + hash12(vec2(col, 7.0)));\n"
	"    vec2 cell = vec2(col, floor(q.y));\n"
	"    float a = hash12(cell + 3.7);\n"
	"    if (a > share) return vec3(0.0);\n"
	"    vec2 mid = vec2(0.5) + 0.25 * (vec2(hash12(cell + 1.3), hash12(cell + 9.1)) - 0.5);\n"
	"    vec2 d = fract(q) - mid;\n"
	"    d.y *= 0.8;\n"
	"    float r = 0.16 + 0.18 * hash12(cell + 5.5);\n"
	"    float x = length(d) / r;\n"
	"    if (x >= 1.0) return vec3(0.0);\n"
	"    return vec3(d / r * x, 1.0 - smoothstep(0.85, 1.0, x));\n"
	"}\n"
	"void main() {\n"
	"    vec2 p = vec2(uv.x * screenSize.x / screenSize.y, uv.y);\n"
	"    vec3 a = drops(p, 0.045, lens.y * 0.6, 0.3 * lens.x);\n"
	"    vec3 b = drops(p + 0.37, 0.11, lens.y * 2.0, 0.35 * lens.x * lens.x);\n"
	/* a film that drains, right after coming up */
	"    float film = max(lens.x - 0.85, 0.0) * 6.7;\n"
	"    vec2 wave = film * 0.006 * vec2(sin(p.y * 23.0 + lens.y * 9.0 + 4.0 * sin(p.x * 11.0)), 0.6 * sin(p.x * 17.0 + p.y * 9.0 - lens.y * 11.0));\n"
	"    vec2 bend = -(a.xy * a.z * 0.05 + b.xy * b.z * 0.11) + wave;\n"
	"    if (a.z + b.z + film <= 0.0) discard;\n"
	"    vec3 c = textureLod(sceneTex, clamp(uv + bend, vec2(0.002), vec2(0.998)), 0.0).rgb;\n"
	"    float rim = max(a.z * dot(a.xy, a.xy), b.z * dot(b.xy, b.xy));\n"
	"    c *= 1.0 - 0.12 * rim;\n"
	"    finalColor = vec4(c, 1.0);\n"
	"}\n";

/* The sun through a square of ripples that repeats: each piece of the surface
 * sends its light to where it is bent to, and is as much brighter there as it is
 * smaller. */
static const gchar caustic_vs[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"uniform sampler2D rippleTex;\n"
	"uniform vec4 bend;\n"              /* slope, how far aside a slope of 1 throws in parts of the square, time */
	"out vec2 from;\n"
	"void main() {\n"
	"    vec2 p = vertexPosition.xy;\n"
	/* two layers that both fit the square */
	"    vec2 s = (textureLod(rippleTex, p + vec2(0.083, 0.056) * bend.z, 1.0).rg * 2.0 - 1.0)\n"
	"           + 0.6 * (textureLod(rippleTex, p.yx * 2.0 - vec2(0.13, 0.09) * bend.z, 1.0).gr * 2.0 - 1.0);\n"
	"    from = p;\n"
	"    vec2 to = p - s * bend.x * bend.y;\n"
	"    gl_Position = vec4(to * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static const gchar caustic_fs[] =
	LRG_GLSL_HEADER
	"in vec2 from;\n"
	"uniform vec4 bend;\n"              /* w: pixels a side */
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    vec2 dx = dFdx(from);\n"
	"    vec2 dy = dFdy(from);\n"
	"    float area = abs(dx.x * dy.y - dx.y * dy.x) * bend.w * bend.w;\n"
	"    finalColor = vec4(min(area, 40.0));\n"
	"}\n";
