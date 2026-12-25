/* lrg-water-surface.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The water shader and its CPU twin. Patches are kept on the CPU (rest
 * positions and shore factors) and uploaded as raylib meshes on the
 * first draw after a change. The waves (Gerstner, GPU Gems 1 ch. 1)
 * are summed in the vertex shader from uniforms; wave_sum() below is
 * the same arithmetic, the reference the tests check and the answer
 * for anything that floats.
 *
 * Two programs: the plain one (water_vs, water_fs: four waves, one
 * screen-space look) and the extended one (water_ex_vs, water_ex_fs) that
 * is compiled and used once an option of the "Realistic water" group is
 * on, so the plain surface keeps drawing exactly what it always did.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <gio/gio.h>
#include <raylib.h>
#include <rlgl.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "graphics/lrg-water-surface.h"
#include "lrg-water-surface-private.h"
#include "graphics/lrg-water-sea-private.h"
#include "graphics/lrg-depth-prepass-private.h"
#include "graphics/lrg-light-set-private.h"
#include "graphics/lrg-hash-noise-private.h"
#include "lighting/lrg-environment-glsl-private.h"
#include "graphics/lrg-draw-cull-private.h"
#include "lrg-log.h"
#include "core/lrg-math3d.h"
#include "core/lrg-prewarm.h"
#include "graphics/lrg-glsl-private.h"
#include "graphics/lrg-raylib-free-private.h"

/* the material map the scene copy is bound to (raylib binds every map
 * with a texture to its own unit); the albedo map stays the default */
#define SCENE_MAP           (MATERIAL_MAP_METALNESS)
#define RIPPLE_MAP          (MATERIAL_MAP_NORMAL)
#define DEPTH_MAP           (MATERIAL_MAP_ROUGHNESS)
#define GL_COLOR_BIT        (0x00004000)
#define GL_FRAMEBUFFER_BIND (0x8D40)
#define GL_TEXTURE_2D_ENUM  (0x0DE1)
#define GL_ONE_FACTOR       (1)
#define GL_ADD_EQUATION     (0x8006)

#define TOTAL_WAVES         (LRG_WATER_SURFACE_MAX_WAVES + LRG_WATER_SURFACE_MAX_EXTRA_WAVES)

/* the ripple texture: side, and the highest wave number along an axis */
#define RIPPLE_SIZE         (256)
#define RIPPLE_WAVES        (56)
#define RIPPLE_MAX_K        (24)

/* the vertex shader for @N waves (a string literal) */
#define WATER_VS(N) \
    LRG_GLSL_HEADER \
    "in vec3 vertexPosition;\n" \
    "in vec2 vertexTexCoord;\n" \
    "in vec4 vertexColor;\n" \
    "uniform mat4 mvp;\n" \
    "uniform mat4 matModel;\n" \
    "uniform int waveCount;\n" \
    "uniform vec4 waveA[" N "];\n" \
    "uniform vec4 waveB[" N "];\n" \
    "uniform float time;\n" \
    "uniform int lit;\n" \
    "uniform float moving;\n" \
    LRG_LIGHT_SAMPLE_GLSL \
    "out vec3 fragPosition;\n" \
    "out vec2 restXZ;\n" \
    "out float shore;\n" \
    "out float crest;\n" \
    "out vec3 vLight;\n" \
    "out vec2 slope;\n" \
    "void main() {\n" \
    "    vec3 wp = vec3(matModel * vec4(vertexPosition, 1.0));\n" \
    "    vec2 q = wp.xz;\n" \
    "    vec3 off = vec3(0.0);\n" \
    "    float amp = 0.0;\n" \
    "    for (int i = 0; i < " N "; i++) {\n" \
    "        if (i >= waveCount) break;\n" \
    "        float th = waveA[i].w * dot(waveA[i].xy, q) + waveB[i].z - waveB[i].x * time;\n" \
    "        off.xz += waveB[i].y * waveA[i].z * waveA[i].xy * cos(th);\n" \
    "        off.y += waveA[i].z * sin(th);\n" \
    "        amp += waveA[i].z;\n" \
    "    }\n" \
    "    crest = amp > 0.0 ? clamp(off.y / amp, -1.0, 1.0) : 0.0;\n" \
    "    fragPosition = wp + off;\n" \
    "    restXZ = q;\n" \
    "    slope = vertexTexCoord * moving;\n" \
    "    shore = vertexColor.r;\n" \
    "    vLight = lit == 1 ? lrg_light_sample(fragPosition) : vec3(1.0);\n" \
    "    gl_Position = mvp * vec4(vertexPosition + off, 1.0);\n" \
    "}\n"

static const gchar water_vs[] = WATER_VS ("4");
static const gchar water_ex_vs[] = WATER_VS ("32");

static const gchar water_fs[] =
    LRG_GLSL_HEADER
    "in vec3 fragPosition;\n"
    "in vec2 restXZ;\n"
    "in float shore;\n"
    "in float crest;\n"
    "in vec3 vLight;\n"
    "in vec2 slope;\n"
    "uniform int waveCount;\n"
    "uniform vec4 waveA[4];\n"
    "uniform vec4 waveB[4];\n"
    "uniform float time;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 shallowColor;\n"
    "uniform vec3 deepColor;\n"
    "uniform vec3 foamColor;\n"
    "uniform vec3 skyHorizon;\n"
    "uniform vec3 skyZenith;\n"
    "uniform vec3 sunDir;\n"
    "uniform vec3 sunColor;\n"
    "uniform vec4 optics;\n"
    "uniform int hasScene;\n"
    "uniform sampler2D sceneTex;\n"
    "uniform vec2 screenSize;\n"
    "uniform mat4 viewProj;\n"
    LRG_FOG_GLSL
    "out vec4 finalColor;\n"
    "float hash12(vec2 p) {\n"
    "    vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
    "    p3 += dot(p3, p3.yzx + 33.33);\n"
    "    return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "float vnoise(vec2 p) {\n"
    "    vec2 i = floor(p);\n"
    "    vec2 f = fract(p);\n"
    "    vec2 u = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),\n"
    "               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x), u.y);\n"
    "}\n"
    "void main() {\n"
    "    vec3 n = vec3(0.0, 1.0, 0.0);\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        if (i >= waveCount) break;\n"
    "        float th = waveA[i].w * dot(waveA[i].xy, restXZ) + waveB[i].z - waveB[i].x * time;\n"
    "        float wa = waveA[i].w * waveA[i].z;\n"
    "        n.xz -= waveA[i].xy * wa * cos(th);\n"
    "        n.y -= waveB[i].y * wa * sin(th);\n"
    "    }\n"
    "    vec2 r1 = restXZ * 1.7 + vec2(time * 0.31, time * 0.17);\n"
    "    vec2 r2 = restXZ * 2.9 - vec2(time * 0.23, -time * 0.29);\n"
    "    n.xz += 0.06 * vec2(cos(r1.x + sin(r1.y)), cos(r2.y + sin(r2.x)));\n"
    "    n.xz -= slope;\n"
    "    n = normalize(n);\n"
    "    vec3 v = normalize(viewPos - fragPosition);\n"
    "    if (dot(v, n) < 0.0 && v.y < 0.0) n = -n;\n"
    "    float cosv = clamp(abs(dot(n, v)), 0.0, 1.0);\n"
    "    float fres = 0.02 + 0.98 * pow(1.0 - cosv, 5.0);\n"
    "    vec3 r = reflect(-v, n);\n"
    "    vec3 sky = mix(skyHorizon, skyZenith, sqrt(clamp(r.y, 0.0, 1.0)));\n"
    "    vec3 refl = sky;\n"
    "    vec2 suv = gl_FragCoord.xy / screenSize;\n"
    "    vec3 body = mix(deepColor, shallowColor, clamp(shore, 0.0, 1.0)) * vLight;\n"
    "    vec3 refr = body;\n"
    "    if (hasScene == 1) {\n"
    "        vec4 clip = viewProj * vec4(fragPosition + r * optics.w, 1.0);\n"
    "        if (clip.w > 0.0) {\n"
    "            vec2 ruv = clip.xy / clip.w * 0.5 + 0.5;\n"
    "            vec2 edge = smoothstep(vec2(0.0), vec2(0.08), ruv) * (1.0 - smoothstep(vec2(0.92), vec2(1.0), ruv));\n"
    "            float w = edge.x * edge.y * step(suv.y, ruv.y) * optics.y;\n"
    "            refl = mix(sky, texture(sceneTex, ruv).rgb, clamp(w, 0.0, 1.0));\n"
    "        }\n"
    "        vec2 tuv = clamp(suv + n.xz * optics.z, vec2(0.001), vec2(0.999));\n"
    "        refr = mix(texture(sceneTex, tuv).rgb, body, 0.45 + 0.35 * (1.0 - shore));\n"
    "    }\n"
    "    vec3 c = mix(refr, refl, fres);\n"
    "    float glint = pow(max(dot(r, -normalize(sunDir)), 0.0), 220.0);\n"
    "    c += sunColor * glint * 1.5;\n"
    "    float grain = vnoise(restXZ * 1.3 + vec2(time * 0.21, -time * 0.13));\n"
    "    float foam = smoothstep(0.35, 0.95, shore + 0.45 * (grain - 0.5) + 0.12 * sin(time * 1.3 + restXZ.x * 0.7));\n"
    "    foam = max(foam, smoothstep(0.75, 1.0, crest) * smoothstep(0.4, 0.9, grain));\n"
    "    c = mix(c, foamColor * vLight, foam * 0.85);\n"
    "    float alpha = hasScene == 1 ? 1.0 : mix(1.0 - optics.x, 1.0, max(fres, foam));\n"
    "    finalColor = vec4(mix(c, fogColor.rgb, lrg_fog_amount(fragPosition)), alpha);\n"
    "}\n";

/*
 * The extended fragment shader. In order: the normal (waves that shrink
 * below two pixels fade into roughness, ripple slopes with the variance
 * their mipmaps averaged away), what is reflected (sky colours or the
 * environment, over it the marched or single look into the captured
 * frame), what is seen through (the captured frame, absorbed by the
 * length of water in front of it), then glint, foam and fog as in the
 * plain shader. All colours are display-encoded like the plain one's;
 * light is only absorbed in linear. When the bound light set writes
 * linear colour (for a tonemap after it) the result is converted at the
 * end, as the lit shader does.
 */
static const gchar water_ex_fs[] =
    LRG_GLSL_HEADER
    "in vec3 fragPosition;\n"
    "in vec2 restXZ;\n"
    "in float shore;\n"
    "in float crest;\n"
    "in vec3 vLight;\n"
    "in vec2 slope;\n"
    "uniform int waveCount;\n"
    "uniform vec4 waveA[32];\n"
    "uniform vec4 waveB[32];\n"
    "uniform float time;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 shallowColor;\n"
    "uniform vec3 deepColor;\n"
    "uniform vec3 foamColor;\n"
    "uniform vec3 skyHorizon;\n"
    "uniform vec3 skyZenith;\n"
    "uniform vec3 sunDir;\n"
    "uniform vec3 sunColor;\n"
    "uniform vec4 optics;\n"
    "uniform int hasScene;\n"
    "uniform sampler2D sceneTex;\n"
    "uniform vec2 screenSize;\n"
    "uniform mat4 viewProj;\n"
    "uniform mat4 invViewProj;\n"
    "uniform int hasDepth;\n"
    "uniform sampler2D depthTex;\n"
    "uniform vec3 depthLin;\n"      /* projection m10, m14; 1 = orthographic */
    "uniform int marched;\n"
    "uniform vec3 absorption;\n"
    "uniform vec2 surfaceEx;\n"     /* environment share, roughness */
    "uniform vec4 ripple;\n"        /* strength, 1 / size, drift, scene mip levels */
    "uniform vec4 rippleShift;\n"   /* the origin's phase in both layers */
    "uniform int outputLinear;\n"
    "uniform sampler2D rippleTex;\n"
    "uniform int bodied;\n"        /* what is seen has the liquid before it already */
    "uniform int holeCount;\n"
    "uniform vec4 holeA[8];\n"
    "uniform vec4 holeB[8];\n"
    LRG_FOG_GLSL
    "const float LRG_PI = 3.14159265;\n"
    "vec3 lrg_to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"
    "vec3 lrg_to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
    LRG_ENV_GLSL
    "out vec4 finalColor;\n"
    /* the captured frame, display-encoded also when the frame is linear */
    "vec3 scene(vec2 uv, float lod) {\n"
    "    vec3 c = textureLod(sceneTex, uv, lod).rgb;\n"
    "    return outputLinear == 1 ? lrg_to_display(c) : c;\n"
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
    "    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),\n"
    "               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x), u.y);\n"
    "}\n"
    /* window depth to the distance in front of the camera */
    "float view_dist(float d) {\n"
    "    float z = d * 2.0 - 1.0;\n"
    "    return depthLin.z > 0.5 ? (depthLin.y - z) / depthLin.x : depthLin.y / (z + depthLin.x);\n"
    "}\n"
    "vec3 project(vec3 p, out bool front) {\n"
    "    vec4 c = viewProj * vec4(p, 1.0);\n"
    "    front = c.w > 1e-4;\n"
    "    return c.xyz / max(c.w, 1e-4) * 0.5 + 0.5;\n"
    "}\n"
    /* the reflected ray against the captured depth: steps that grow with
     * the distance, then halving to the crossing; w is how much to trust
     * it (0: nothing met).  Past the left and right side the frame goes on
     * mirrored for a quarter of its width and fades out there, so there is
     * no band where the picture ends */
    "vec2 fold(vec2 s) { return vec2(1.0 - abs(1.0 - mod(s.x, 2.0)), s.y); }\n"
    "vec3 march(vec3 p, vec3 r) {\n"
    "    float reach = max(optics.w, 0.01);\n"
    "    float t0 = 0.0;\n"
    "    for (int i = 1; i <= 40; i++) {\n"
    "        float k = float(i) / 40.0;\n"
    "        float t = reach * k * k;\n"
    "        bool front;\n"
    "        vec3 s = project(p + r * t, front);\n"
    "        if (!front || s.x < -0.25 || s.x > 1.25 || s.y < 0.0 || s.y > 1.0 || s.z > 1.0) return vec3(0.0);\n"
    "        float d = textureLod(depthTex, fold(s.xy), 0.0).r;\n"
    "        float behind = view_dist(s.z) - view_dist(d);\n"
    "        if (d < 1.0 && behind > 0.0 && behind < 1.5 * (t - t0) + 0.05 * reach * k) {\n"
    "            float a = t0;\n"
    "            float b = t;\n"
    "            for (int j = 0; j < 6; j++) {\n"
    "                float m = 0.5 * (a + b);\n"
    "                vec3 q = project(p + r * m, front);\n"
    "                if (view_dist(q.z) > view_dist(textureLod(depthTex, fold(q.xy), 0.0).r)) b = m; else a = m;\n"
    "            }\n"
    "            s = project(p + r * b, front);\n"
    "            vec2 e = smoothstep(vec2(-0.25, 0.0), vec2(0.0, 0.04), s.xy)\n"
    "                   * (1.0 - smoothstep(vec2(1.0, 0.96), vec2(1.25, 1.0), s.xy));\n"
    "            return vec3(fold(s.xy), e.x * e.y * (1.0 - smoothstep(0.8, 1.0, k)));\n"
    "        }\n"
    "        t0 = t;\n"
    "    }\n"
    "    return vec3(0.0);\n"
    "}\n"
    "void main() {\n"
    "    for (int i = 0; i < 8; i++) {\n"
    "        if (i >= holeCount) break;\n"
    "        if (distance(fragPosition.xz, holeA[i].xy) < holeA[i].z && fragPosition.y > holeB[i].x && fragPosition.y < holeB[i].y + 0.25) discard;\n"
    "    }\n"
    "    vec3 n = vec3(0.0, 1.0, 0.0);\n"
    "    vec2 fw = fwidth(restXZ);\n"
    "    float pixel = max(fw.x, fw.y);\n"
    "    float lost = 0.0;\n"
    "    for (int i = 0; i < 32; i++) {\n"
    "        if (i >= waveCount) break;\n"
    "        float th = waveA[i].w * dot(waveA[i].xy, restXZ) + waveB[i].z - waveB[i].x * time;\n"
    "        float wa = waveA[i].w * waveA[i].z;\n"
    "        float seen = 1.0 - smoothstep(0.25, 0.5, pixel * waveA[i].w / 6.2831853);\n"
    "        n.xz -= waveA[i].xy * (wa * seen * cos(th));\n"
    "        n.y -= waveB[i].y * wa * seen * sin(th);\n"
    "        lost += 0.5 * wa * wa * (1.0 - seen * seen);\n"
    "    }\n"
    "    if (ripple.x > 0.0) {\n"
    "        vec2 q1 = restXZ * ripple.y;\n"
    "        vec2 q2 = vec2(0.8 * restXZ.x - 0.6 * restXZ.y, 0.6 * restXZ.x + 0.8 * restXZ.y) * (ripple.y * 2.17);\n"
    "        vec3 a = texture(rippleTex, q1 + rippleShift.xy + vec2(0.83, 0.56) * (ripple.z * time)).rgb;\n"
    "        vec3 b = texture(rippleTex, q2 + rippleShift.zw - vec2(0.47, 0.88) * (ripple.z * 1.7 * time)).rgb;\n"
    "        vec2 sa = a.rg * 2.0 - 1.0;\n"
    "        vec2 sb = b.rg * 2.0 - 1.0;\n"
    "        float k = ripple.x * 0.7;\n"
    "        n.xz -= k * (sa + vec2(0.8 * sb.x + 0.6 * sb.y, 0.8 * sb.y - 0.6 * sb.x));\n"
    "        lost += k * k * (max(2.0 * a.b - dot(sa, sa), 0.0) + max(2.0 * b.b - dot(sb, sb), 0.0));\n"
    "    } else {\n"
    "        vec2 r1 = restXZ * 1.7 + vec2(time * 0.31, time * 0.17);\n"
    "        vec2 r2 = restXZ * 2.9 - vec2(time * 0.23, -time * 0.29);\n"
    "        n.xz += 0.06 * vec2(cos(r1.x + sin(r1.y)), cos(r2.y + sin(r2.x)));\n"
    "    }\n"
    "    n.xz -= slope;\n"
    "    n = normalize(n);\n"
    "    vec3 v = normalize(viewPos - fragPosition);\n"
    "    bool under = dot(v, n) < 0.0 && v.y < 0.0;\n"
    "    if (under) n = -n;\n"
    /* the slopes a pixel cannot show, as GGX roughness: alpha^2 is the mean
     * squared slope over both axes, which is what lost sums */
    "    float rough = clamp(sqrt(sqrt(pow(surfaceEx.y, 4.0) + lost)), 0.0, 1.0);\n"
    "    float cosv = clamp(abs(dot(n, v)), 0.0, 1.0);\n"
    "    float fres = 0.02 + max(0.98 - rough, 0.0) * pow(1.0 - cosv, 5.0);\n"
    "    vec3 r = reflect(-v, n);\n"
    "    if (!under) r.y = abs(r.y);\n"
    "    vec3 sky = mix(skyHorizon, skyZenith, sqrt(clamp(r.y, 0.0, 1.0)));\n"
    "    if (surfaceEx.x > 0.0 && lrg_env_active()) {\n"
    "        lrg_env_set_point(fragPosition);\n"
    "        sky = mix(sky, lrg_to_display(lrg_env_specular(r, r, rough)), surfaceEx.x);\n"
    "    }\n"
    "    vec2 suv = gl_FragCoord.xy / screenSize;\n"
    "    vec3 body = mix(deepColor, shallowColor, clamp(shore, 0.0, 1.0)) * vLight;\n"
    /* from below it is a mirror beyond 49 degrees, and what it shows is
     * the liquid */
    "    if (under && bodied == 1) {\n"
    "        fres = max(fres, 1.0 - smoothstep(0.60, 0.70, cosv));\n"
    "        sky = body;\n"
    "    }\n"
    "    vec3 refl = sky;\n"
    "    vec3 refr = body;\n"
    "    if (hasScene == 1 && under && bodied == 1) {\n"
    "        vec4 clip = viewProj * vec4(fragPosition + r * 1.5, 1.0);\n"
    "        vec2 ruv = clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;\n"
    "        vec2 edge = smoothstep(vec2(0.0), vec2(0.1), ruv) * (1.0 - smoothstep(vec2(0.9), vec2(1.0), ruv));\n"
    "        refl = mix(body, scene(clamp(ruv, 0.0, 1.0), 0.0), clip.w > 0.0 ? 0.75 * edge.x * edge.y : 0.0);\n"
    "        refr = scene(clamp(suv + n.xz * optics.z, vec2(0.001), vec2(0.999)), 0.0);\n"
    "    } else if (hasScene == 1) {\n"
    "        float lod = rough * ripple.w;\n"
    "        if (marched == 1 && hasDepth == 1) {\n"
    "            vec3 hit = march(fragPosition + n * 0.02, r);\n"
    "            if (hit.z > 0.0) refl = mix(sky, scene(hit.xy, lod), hit.z * optics.y);\n"
    "        } else {\n"
    "            vec4 clip = viewProj * vec4(fragPosition + r * optics.w, 1.0);\n"
    "            if (clip.w > 0.0) {\n"
    "                vec2 ruv = clip.xy / clip.w * 0.5 + 0.5;\n"
    "                vec2 edge = smoothstep(vec2(0.0), vec2(0.08), ruv) * (1.0 - smoothstep(vec2(0.92), vec2(1.0), ruv));\n"
    "                if (marched == 1) {\n"
    "                    edge.x = 1.0;\n"
    "                    ruv.x = 1.0 - abs(1.0 - mod(ruv.x, 2.0));\n"
    "                }\n"
    "                float w = edge.x * edge.y * step(suv.y, ruv.y) * optics.y;\n"
    "                refl = mix(sky, scene(ruv, lod), clamp(w, 0.0, 1.0));\n"
    "            }\n"
    "        }\n"
    "        vec2 tuv = clamp(suv + n.xz * optics.z, vec2(0.001), vec2(0.999));\n"
    "        if (hasDepth == 1 && dot(absorption, absorption) > 0.0) {\n"
    "            float here = view_dist(gl_FragCoord.z);\n"
    "            float d = textureLod(depthTex, suv, 0.0).r;\n"
    /* less shift over shallow water, and none onto what stands in front */
    "            tuv = clamp(suv + n.xz * optics.z * clamp((view_dist(d) - here) * 2.0, 0.0, 1.0),\n"
    "                        vec2(0.001), vec2(0.999));\n"
    "            float dt = textureLod(depthTex, tuv, 0.0).r;\n"
    "            if (view_dist(dt) < here) { tuv = suv; dt = d; }\n"
    "            vec4 bed = invViewProj * vec4(vec3(tuv, dt) * 2.0 - 1.0, 1.0);\n"
    "            float len = bodied == 1 ? 0.0 : distance(bed.xyz / bed.w, fragPosition);\n"
    "            vec3 through = exp(-absorption * len);\n"
    "            refr = lrg_to_display(lrg_to_linear(scene(tuv, 0.0)) * through\n"
    "                                  + lrg_to_linear(body) * (1.0 - through));\n"
    "        } else {\n"
    "            refr = mix(scene(tuv, 0.0), body, 0.45 + 0.35 * (1.0 - shore));\n"
    "        }\n"
    "    }\n"
    "    vec3 c = mix(refr, refl, fres);\n"
    /* the plain glint's exponent, lowered as the surface gets rougher */
    "    float a2 = max(rough * rough * rough * rough, 0.0);\n"
    "    float ex = min(220.0, 2.0 / max(a2, 1e-4));\n"
    "    float glint = pow(max(dot(r, -normalize(sunDir)), 0.0), ex) * (ex + 2.0) / 222.0;\n"
    "    c += sunColor * glint * 1.5;\n"
    "    float grain = vnoise(restXZ * 1.3 + vec2(time * 0.21, -time * 0.13));\n"
    "    float foam = smoothstep(0.35, 0.95, shore + 0.45 * (grain - 0.5) + 0.12 * sin(time * 1.3 + restXZ.x * 0.7));\n"
    "    foam = max(foam, smoothstep(0.75, 1.0, crest) * smoothstep(0.4, 0.9, grain));\n"
    "    c = mix(c, foamColor * vLight, foam * 0.85);\n"
    "    float alpha = hasScene == 1 ? 1.0 : mix(1.0 - optics.x, 1.0, max(fres, foam));\n"
    "    c = mix(c, fogColor.rgb, lrg_fog_amount(fragPosition));\n"
    "    finalColor = vec4(outputLinear == 1 ? lrg_to_linear(c) : c, alpha);\n"
    "}\n";

/*
 * How much liquid lies before each pixel, whatever way it is seen: every face
 * of the closed mesh round it adds its distance where the line of sight leaves
 * the liquid and takes it away where it enters, never further than what is
 * seen there.  The sum does not depend on the order.  Where it lies on the
 * ground no face is needed: the ground is seen.
 */
static const gchar water_thick_vs[] =
    LRG_GLSL_HEADER
    "in vec3 vertexPosition;\n"
    "uniform mat4 mvp;\n"
    "out vec3 at;\n"
    "void main() {\n"
    "    at = vertexPosition;\n"
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

static const gchar water_thick_fs[] =
    LRG_GLSL_HEADER
    "in vec3 at;\n"
    "uniform vec3 viewPos;\n"
    "uniform mat4 invViewProj;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D depthTex;\n"
    "out vec4 finalColor;\n"
    "void main() {\n"
    "    vec2 uv = gl_FragCoord.xy / screenSize;\n"
    "    vec4 bed = invViewProj * vec4(vec3(uv, textureLod(depthTex, uv, 0.0).r) * 2.0 - 1.0, 1.0);\n"
    "    float d = min(distance(at, viewPos), distance(bed.xyz / bed.w, viewPos));\n"
    /* and how often it went in and did not come out: into the ground */
    "    finalColor = gl_FrontFacing ? vec4(-d, 1.0, 0.0, 1.0) : vec4(d, -1.0, 0.0, 1.0);\n"
    "}\n";

/* The liquid itself over the whole picture: what is behind it is absorbed by
 * its length and the liquid's own colour takes its place. */
static const gchar water_fill_vs[] =
    LRG_GLSL_HEADER
    "in vec3 vertexPosition;\n"
    "uniform vec3 bodyAt;\n"
    "uniform int lit;\n"
    LRG_LIGHT_SAMPLE_GLSL
    "out vec3 vLight;\n"
    "void main() {\n"
    "    vLight = lit == 1 ? lrg_light_sample(bodyAt) : vec3(1.0);\n"
    "    gl_Position = vec4(vertexPosition.xy, 0.0, 1.0);\n"
    "}\n";

static const gchar water_fill_fs[] =
    LRG_GLSL_HEADER
    "in vec3 vLight;\n"
    "uniform vec3 viewPos;\n"
    "uniform vec3 deepColor;\n"
    "uniform mat4 invViewProj;\n"
    "uniform vec2 screenSize;\n"
    "uniform sampler2D sceneTex;\n"
    "uniform sampler2D depthTex;\n"
    "uniform sampler2D rippleTex;\n"     /* the lengths */
    "uniform vec3 absorption;\n"
    "uniform int outputLinear;\n"
    "uniform int under;\n"
    "uniform int holeCount;\n"
    "uniform vec4 holeA[8];\n"           /* x, z, radius */
    "uniform vec4 holeB[8];\n"           /* bottom, top */
    LRG_FOG_GLSL
    "out vec4 finalColor;\n"
    "vec3 lrg_to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }\n"
    "vec3 lrg_to_display(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }\n"
    "void main() {\n"
    "    vec2 uv = gl_FragCoord.xy / screenSize;\n"
    "    vec2 sum = textureLod(rippleTex, uv, 0.0).rg;\n"
    "    vec4 bed = invViewProj * vec4(vec3(uv, textureLod(depthTex, uv, 0.0).r) * 2.0 - 1.0, 1.0);\n"
    "    vec3 to = bed.xyz / bed.w - viewPos;\n"
    "    float far = length(to);\n"
    "    vec3 dir = to / max(far, 1e-6);\n"
    "    float len = sum.x + (sum.y + float(under)) * far;\n"
    "    if (len <= 1e-4) discard;\n"
    "    for (int i = 0; i < 8; i++) {\n"
    "        if (i >= holeCount) break;\n"
    "        vec2 o = viewPos.xz - holeA[i].xy;\n"
    "        float a = dot(dir.xz, dir.xz);\n"
    "        float b = dot(o, dir.xz);\n"
    "        float q = b * b - a * (dot(o, o) - holeA[i].z * holeA[i].z);\n"
    "        if (q <= 0.0 || a < 1e-9) continue;\n"
    "        q = sqrt(q);\n"
    "        float t0 = (-b - q) / a;\n"
    "        float t1 = (-b + q) / a;\n"
    "        if (abs(dir.y) > 1e-6) {\n"
    "            float y0 = (holeB[i].x - viewPos.y) / dir.y;\n"
    "            float y1 = (holeB[i].y - viewPos.y) / dir.y;\n"
    "            t0 = max(t0, min(y0, y1));\n"
    "            t1 = min(t1, max(y0, y1));\n"
    "        } else if (viewPos.y < holeB[i].x || viewPos.y > holeB[i].y) continue;\n"
    "        len -= max(min(t1, far) - max(t0, 0.0), 0.0);\n"
    "    }\n"
    "    if (len <= 1e-4) discard;\n"
    "    vec3 through = exp(-absorption * len);\n"
    "    vec3 body = deepColor * vLight;\n"
    "    body = mix(body, fogColor.rgb, lrg_fog_amount(viewPos + dir * min(far, 20.0)));\n"
    "    vec3 c = textureLod(sceneTex, uv, 0.0).rgb;\n"
    "    vec3 l = outputLinear == 1 ? c : lrg_to_linear(c);\n"
    "    l = l * through + lrg_to_linear(body) * (1.0 - through);\n"
    "    finalColor = vec4(outputLinear == 1 ? l : lrg_to_display(l), 1.0);\n"
    "}\n";

/* the depth-only draw */
static const gchar water_depth_fs[] =
    LRG_GLSL_HEADER
    "in vec3 fragPosition;\n"
    "out vec4 finalColor;\n"
    "void main() { finalColor = vec4(fragPosition, 1.0); }\n";

/* one program and everything looked up in it */
typedef struct
{
    gboolean      tried;
    gboolean      ok;
    Shader        shader;
    Material      material;
    gint          loc_wave_count;
    gint          loc_wave_a;
    gint          loc_wave_b;
    gint          loc_time;
    gint          loc_lit;
    gint          loc_moving;
    gint          loc_bodied;
    gint          loc_hole_count;
    gint          loc_hole_a;
    gint          loc_hole_b;
    gint          loc_body_at;
    gint          loc_under;
    gint          loc_view;
    gint          loc_shallow;
    gint          loc_deep;
    gint          loc_foam;
    gint          loc_horizon;
    gint          loc_zenith;
    gint          loc_sun_dir;
    gint          loc_sun_color;
    gint          loc_optics;
    gint          loc_has_scene;
    gint          loc_screen;
    gint          loc_view_proj;
    /* the extended program only (-1 in the others) */
    gint          loc_inv_view_proj;
    gint          loc_has_depth;
    gint          loc_depth_lin;
    gint          loc_marched;
    gint          loc_absorption;
    gint          loc_surface_ex;
    gint          loc_ripple;
    gint          loc_ripple_shift;
    gint          loc_output_linear;
    LrgLightSetSampleLocations light_locs;
    LrgLightSetFogLocations    fog_locs;
} Program;

typedef struct
{
    guint    columns;
    guint    rows;
    gfloat  *positions;   /* (columns + 1) * (rows + 1) * 3 */
    gfloat  *foam;        /* one per vertex */
    guint8  *cells;       /* columns * rows wet flags (heightfields), NULL: all */
    gfloat   min[3];      /* box of the rest positions (patch_bounds()) */
    gfloat   max[3];
    Mesh     mesh;
    gboolean uploaded;
} Patch;

/* A part of the moving mesh with numbers that fit 16 bits. */
typedef struct
{
    GArray  *positions;   /* 3 floats a vertex */
    GArray  *slopes;      /* 2 */
    GArray  *colors;      /* 4 bytes */
    GArray  *indices;     /* gushort */
    gfloat   min[3];
    gfloat   max[3];
    Mesh     mesh;
    guint    room[2];     /* vertices and indices the buffers hold */
    gboolean dirty;
    gsize      tops;        /* indices that are the top of the body */
} Moving;

struct _LrgWaterSurface
{
    GObject       parent_instance;

    LrgWaterWave  waves[LRG_WATER_SURFACE_MAX_WAVES];
    guint         n_waves;
    gfloat        wave_scale;
    gdouble       origin[2];

    gfloat        shallow[3];
    gfloat        deep[3];
    gfloat        foam[3];
    gfloat        horizon[3];
    gfloat        zenith[3];
    gfloat        sun_dir[3];
    gfloat        sun_color[3];
    gfloat        optics[4];   /* transparency, reflection, refraction, distance */

    GPtrArray    *patches;     /* Patch * */
    GPtrArray    *moving;      /* Moving *, the mesh that changes */
    GArray       *body;        /* gfloat: triangles all round it */
    gboolean      body_dirty;
    gfloat        body_at[3];  /* its middle */
    Mesh          body_mesh;
    gint          body_room;   /* vertices */
    gfloat        holes[LRG_WATER_SURFACE_MAX_HOLES][5];
    guint         n_holes;
    gsize         loose;       /* indices of the next moving mesh that are its top */
    gboolean      under;       /* the eye is in it */

    /* the realistic group, all off by default */
    LrgWaterWave   extra[LRG_WATER_SURFACE_MAX_EXTRA_WAVES];
    guint          n_extra;
    LrgEnvironment *environment;
    gfloat         env_reflection;
    gfloat         roughness;
    gfloat         ripples[3];   /* strength, size, speed */
    gfloat         absorption[3];
    LrgWaterReflection reflection;

    /* GPU */
    Program         plain;
    Program         extended;
    Program         depth_only;
    Program         thick;
    Program         fill;
    RenderTexture2D lengths;       /* metres of liquid before each pixel */
    Mesh            page;          /* a triangle over the whole picture */
    Texture2D       ripple_tex;

    RenderTexture2D scene;
    gboolean        scene_valid;   /* captured for the next draw */
    gboolean        scene_half;    /* the copy is half float (extended) */
    gint            scene_mips;    /* mipmap levels of the copy, 1: none */
    Texture2D       scene_depth;   /* the frame's depth, extended only */
    guint           scene_depth_fbo;    /* scene_depth alone */
    guint           scene_depth_format; /* 0: the driver's choice */
    gboolean        depth_told;    /* logged that there is no depth */
    gboolean        scene_depth_valid;

    WaterSea       *sea;           /* open water instead of the patches, or NULL */
    gfloat          sea_eye[3];    /* of the last draw */
};

GType
lrg_water_reflection_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_WATER_REFLECTION_SIMPLE, "LRG_WATER_REFLECTION_SIMPLE", "simple" },
            { LRG_WATER_REFLECTION_MARCHED, "LRG_WATER_REFLECTION_MARCHED", "marched" },
            { 0, NULL, NULL }
        };
        GType id = g_enum_register_static (g_intern_static_string ("LrgWaterReflection"), values);

        g_once_init_leave (&type_id, id);
    }
    return (GType)type_id;
}

static void lrg_water_surface_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWaterSurface, lrg_water_surface, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE,
                                                      lrg_water_surface_prewarmable_init))

static void
patch_free (gpointer data)
{
    Patch *patch = data;

    /* a mesh only goes with a live context */
    if (patch->uploaded && IsWindowReady ())
        UnloadMesh (patch->mesh);
    else
    {
        /* UnloadMesh() would free these (and the vboId table of an
         * uploaded mesh); without GL free them here */
        lrg_mesh_free_cpu (&patch->mesh);
    }
    g_free (patch->positions);
    g_free (patch->foam);
    g_free (patch->cells);
    g_free (patch);
}

/* moving_release: gives the buffers of a part back; the numbers stay */
static void
moving_release (Moving *m)
{
    if (m->room[0] > 0 && IsWindowReady ())
        UnloadMesh (m->mesh);
    else
        lrg_mesh_free_cpu (&m->mesh);
    memset (&m->mesh, 0, sizeof (m->mesh));
    m->room[0] = m->room[1] = 0;
    m->dirty = TRUE;
}

static void
moving_free (gpointer data)
{
    Moving *m = data;

    moving_release (m);
    g_array_unref (m->positions);
    g_array_unref (m->slopes);
    g_array_unref (m->colors);
    g_array_unref (m->indices);
    g_free (m);
}

static void
program_free_cpu (Program *p)
{
    if (!p->ok)
        return;
    MemFree (p->material.maps);
    p->material.maps = NULL;
    lrg_shader_free_cpu (&p->shader);
    p->ok = FALSE;
}

/* program_release: frees @p with a live context; the next use builds it */
static void
program_release (Program *p)
{
    if (p->ok)
    {
        MemFree (p->material.maps);
        UnloadShader (p->shader);
    }
    memset (p, 0, sizeof (*p));
}

static void
lrg_water_surface_finalize (GObject *object)
{
    LrgWaterSurface *self = LRG_WATER_SURFACE (object);

    if (IsWindowReady ())
        lrg_water_surface_release_gpu (self);
    else
    {
        /* the window went first: free what raylib allocated on the CPU
         * for the shaders and their materials (patch_free does the meshes) */
        program_free_cpu (&self->plain);
        program_free_cpu (&self->extended);
        program_free_cpu (&self->depth_only);
        program_free_cpu (&self->thick);
        program_free_cpu (&self->fill);
        MemFree (self->body_mesh.vertices);
        MemFree (self->body_mesh.vboId);
        MemFree (self->page.vertices);
        MemFree (self->page.vboId);
    }
    g_clear_object (&self->environment);
    g_clear_pointer (&self->sea, _lrg_water_sea_free);
    g_clear_pointer (&self->patches, g_ptr_array_unref);
    g_clear_pointer (&self->moving, g_ptr_array_unref);
    g_clear_pointer (&self->body, g_array_unref);

    G_OBJECT_CLASS (lrg_water_surface_parent_class)->finalize (object);
}

static void
lrg_water_surface_class_init (LrgWaterSurfaceClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_water_surface_finalize;
}

static void
rgb_set (gfloat *out,
         gfloat  r,
         gfloat  g,
         gfloat  b)
{
    out[0] = r;
    out[1] = g;
    out[2] = b;
}

static void
lrg_water_surface_init (LrgWaterSurface *self)
{
    LrgWaterWave wave;

    self->wave_scale = 1.0f;
    self->patches = g_ptr_array_new_with_free_func (patch_free);
    self->moving = g_ptr_array_new_with_free_func (moving_free);
    self->body = g_array_new (FALSE, FALSE, sizeof (gfloat));
    self->loose = G_MAXSIZE;
    rgb_set (self->shallow, 0.22f, 0.42f, 0.40f);
    rgb_set (self->deep, 0.05f, 0.16f, 0.22f);
    rgb_set (self->foam, 0.92f, 0.95f, 0.96f);
    rgb_set (self->horizon, 0.72f, 0.80f, 0.86f);
    rgb_set (self->zenith, 0.32f, 0.48f, 0.72f);
    rgb_set (self->sun_dir, -0.3f, -0.8f, -0.5f);
    rgb_set (self->sun_color, 1.0f, 0.95f, 0.85f);
    self->optics[0] = 0.35f;
    self->optics[1] = 0.8f;
    self->optics[2] = 0.03f;
    self->optics[3] = 25.0f;
    self->ripples[1] = 4.0f;
    self->ripples[2] = 0.25f;

    /* three gentle waves at uneven angles, wavelengths and speeds */
    wave.direction[0] = 1.0f; wave.direction[1] = 0.25f;
    wave.amplitude = 0.12f; wave.wavelength = 9.0f; wave.speed = 1.6f; wave.steepness = 0.5f;
    lrg_water_surface_set_wave (self, 0, &wave);
    wave.direction[0] = 0.4f; wave.direction[1] = 1.0f;
    wave.amplitude = 0.07f; wave.wavelength = 5.0f; wave.speed = 1.2f; wave.steepness = 0.5f;
    lrg_water_surface_set_wave (self, 1, &wave);
    wave.direction[0] = -0.7f; wave.direction[1] = 0.6f;
    wave.amplitude = 0.04f; wave.wavelength = 2.6f; wave.speed = 0.9f; wave.steepness = 0.4f;
    lrg_water_surface_set_wave (self, 2, &wave);

    /* build the GPU resources behind a loading screen, not on the
     * first draw (see lrg_prewarm_track()) */
    lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgWaterSurface *
lrg_water_surface_new (void)
{
    return g_object_new (LRG_TYPE_WATER_SURFACE, NULL);
}

/* --- waves --- */

/* wave_clean: @in clamped to what the sum can take, in @w */
static void
wave_clean (LrgWaterWave       *w,
            const LrgWaterWave *in)
{
    gfloat len;

    *w = *in;
    len = sqrtf (w->direction[0] * w->direction[0] + w->direction[1] * w->direction[1]);
    if (!(len > 1e-6f) || !isfinite (len))
    {
        w->direction[0] = 1.0f;
        w->direction[1] = 0.0f;
    }
    else
    {
        w->direction[0] /= len;
        w->direction[1] /= len;
    }
    w->amplitude = isfinite (w->amplitude) ? MAX (w->amplitude, 0.0f) : 0.0f;
    w->wavelength = isfinite (w->wavelength) ? MAX (w->wavelength, 0.01f) : 1.0f;
    w->speed = isfinite (w->speed) ? w->speed : 0.0f;
    w->steepness = isfinite (w->steepness) ? CLAMP (w->steepness, 0.0f, 1.0f) : 0.0f;
}

/* total_waves: the set waves, then the extra ones */
static guint
total_waves (LrgWaterSurface *self)
{
    return self->n_waves + self->n_extra;
}

void
lrg_water_surface_set_wave (LrgWaterSurface    *self,
                            guint               index,
                            const LrgWaterWave *wave)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (wave != NULL);
    g_return_if_fail (index < LRG_WATER_SURFACE_MAX_WAVES);

    wave_clean (&self->waves[index], wave);
    self->n_waves = MAX (self->n_waves, index + 1);
}

gboolean
lrg_water_surface_get_wave (LrgWaterSurface *self,
                            guint            index,
                            LrgWaterWave    *out_wave)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    g_return_val_if_fail (out_wave != NULL, FALSE);

    if (index >= self->n_waves)
        return FALSE;
    *out_wave = self->waves[index];
    return TRUE;
}

void
lrg_water_surface_set_wave_count (LrgWaterSurface *self,
                                  guint            count)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->n_waves = MIN (count, (guint)LRG_WATER_SURFACE_MAX_WAVES);
}

guint
lrg_water_surface_get_wave_count (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0);
    return self->n_waves;
}

void
lrg_water_surface_set_wave_scale (LrgWaterSurface *self,
                                  gfloat           scale)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->wave_scale = isfinite (scale) ? MAX (scale, 0.0f) : 0.0f;
}

gfloat
lrg_water_surface_get_wave_scale (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 1.0f);
    return self->wave_scale;
}

void
lrg_water_surface_set_origin (LrgWaterSurface *self,
                              gdouble          x,
                              gdouble          z)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->origin[0] = isfinite (x) ? x : 0.0;
    self->origin[1] = isfinite (z) ? z : 0.0;
}

/*
 * wave_params:
 * The shader's per-wave uniforms: (dir.x, dir.z, amplitude, k) and
 * (omega, Q, phase).  k = 2 pi / L, omega = speed * k, and the steepness is
 * shared out over the waves (Q = s / (k A n)) so the horizontal pull
 * never folds the surface over itself.
 */
static void
wave_params (LrgWaterSurface *self,
             guint            i,
             gfloat          *a,
             gfloat          *b)
{
    const LrgWaterWave *w = i < self->n_waves ? &self->waves[i] : &self->extra[i - self->n_waves];
    gfloat amp;
    gfloat k;

    amp = w->amplitude * self->wave_scale;
    k = (gfloat)(2.0 * G_PI) / w->wavelength;
    a[0] = w->direction[0];
    a[1] = w->direction[1];
    a[2] = amp;
    a[3] = k;
    b[0] = w->speed * k;
    b[1] = amp > 0.0f ? w->steepness / (k * amp * (gfloat)MAX (total_waves (self), 1u)) : 0.0f;
    /* the origin enters as a phase, reduced in double on the CPU, so
     * the shader works on small draw-space coordinates only */
    b[2] = (gfloat)fmod ((gdouble)k * ((gdouble)w->direction[0] * self->origin[0] +
                                       (gdouble)w->direction[1] * self->origin[1]),
                         2.0 * G_PI);
    b[3] = 0.0f;
}

void
lrg_water_surface_evaluate (LrgWaterSurface *self,
                            gfloat           x,
                            gfloat           z,
                            gfloat           time,
                            gfloat          *out_offset,
                            gfloat          *out_normal)
{
    gfloat off[3] = { 0.0f, 0.0f, 0.0f };
    gfloat n[3] = { 0.0f, 1.0f, 0.0f };
    gfloat len;
    guint i;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));

    for (i = 0; i < total_waves (self); i++)
    {
        gfloat a[4];
        gfloat b[4];
        gdouble th;
        gfloat c;
        gfloat s;

        wave_params (self, i, a, b);
        th = (gdouble)a[3] * ((gdouble)a[0] * x + (gdouble)a[1] * z) + (gdouble)b[2] -
             (gdouble)b[0] * time;
        c = (gfloat)cos (th);
        s = (gfloat)sin (th);
        off[0] += b[1] * a[2] * a[0] * c;
        off[2] += b[1] * a[2] * a[1] * c;
        off[1] += a[2] * s;
        n[0] -= a[0] * a[3] * a[2] * c;
        n[2] -= a[1] * a[3] * a[2] * c;
        n[1] -= b[1] * a[3] * a[2] * s;
    }
    if (out_offset != NULL)
        memcpy (out_offset, off, sizeof (off));
    if (out_normal != NULL)
    {
        len = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(len > 1e-9f))
        {
            n[0] = 0.0f;
            n[1] = 1.0f;
            n[2] = 0.0f;
            len = 1.0f;
        }
        out_normal[0] = n[0] / len;
        out_normal[1] = n[1] / len;
        out_normal[2] = n[2] / len;
    }
}

gfloat
lrg_water_surface_get_max_height (LrgWaterSurface *self)
{
    gfloat sum;
    guint i;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0.0f);

    sum = 0.0f;
    for (i = 0; i < self->n_waves; i++)
        sum += self->waves[i].amplitude * self->wave_scale;
    for (i = 0; i < self->n_extra; i++)
        sum += self->extra[i].amplitude * self->wave_scale;
    return sum;
}

/* --- looks --- */

static void
color_rgb (const GrlColor *c,
           gfloat         *out)
{
    out[0] = (gfloat)c->r / 255.0f;
    out[1] = (gfloat)c->g / 255.0f;
    out[2] = (gfloat)c->b / 255.0f;
}

void
lrg_water_surface_set_colors (LrgWaterSurface *self,
                              const GrlColor  *shallow,
                              const GrlColor  *deep,
                              const GrlColor  *foam)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (shallow != NULL && deep != NULL && foam != NULL);

    color_rgb (shallow, self->shallow);
    color_rgb (deep, self->deep);
    color_rgb (foam, self->foam);
}

void
lrg_water_surface_set_sky (LrgWaterSurface *self,
                           const GrlColor  *horizon,
                           const GrlColor  *zenith)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (horizon != NULL && zenith != NULL);

    color_rgb (horizon, self->horizon);
    color_rgb (zenith, self->zenith);
}

void
lrg_water_surface_set_sun (LrgWaterSurface *self,
                           const gfloat    *direction,
                           const GrlColor  *color)
{
    gfloat len;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (direction != NULL && color != NULL);

    len = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] +
                 direction[2] * direction[2]);
    if (len > 1e-6f && isfinite (len))
        rgb_set (self->sun_dir, direction[0] / len, direction[1] / len, direction[2] / len);
    color_rgb (color, self->sun_color);
}

void
lrg_water_surface_set_optics (LrgWaterSurface *self,
                              gfloat           transparency,
                              gfloat           reflection,
                              gfloat           refraction,
                              gfloat           reflect_distance)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));

    self->optics[0] = isfinite (transparency) ? CLAMP (transparency, 0.0f, 1.0f) : 0.0f;
    self->optics[1] = isfinite (reflection) ? CLAMP (reflection, 0.0f, 1.0f) : 0.0f;
    self->optics[2] = isfinite (refraction) ? CLAMP (refraction, 0.0f, 0.2f) : 0.0f;
    self->optics[3] = isfinite (reflect_distance) && reflect_distance > 0.0f ? reflect_distance : 1.0f;
}

/* --- geometry --- */

void
lrg_water_surface_clear (LrgWaterSurface *self)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_ptr_array_set_size (self->patches, 0);
}

/* patch_bounds: the box of @patch's rest positions */
static void
patch_bounds (Patch *patch)
{
    gsize n;
    gsize i;
    guint k;

    n = (gsize)(patch->columns + 1) * (patch->rows + 1);
    for (k = 0; k < 3; k++)
    {
        patch->min[k] = G_MAXFLOAT;
        patch->max[k] = -G_MAXFLOAT;
    }
    for (i = 0; i < n; i++)
    {
        for (k = 0; k < 3; k++)
        {
            patch->min[k] = MIN (patch->min[k], patch->positions[i * 3 + k]);
            patch->max[k] = MAX (patch->max[k], patch->positions[i * 3 + k]);
        }
    }
}

gboolean
lrg_water_surface_add_grid (LrgWaterSurface   *self,
                            gfloat             x0,
                            gfloat             z0,
                            gfloat             x1,
                            gfloat             z1,
                            gfloat             y,
                            guint              columns,
                            guint              rows,
                            LrgWaterFoamFunc   foam_func,
                            gpointer           user_data,
                            GError           **error)
{
    Patch *patch;
    guint64 n;
    guint r;
    guint c;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    n = (guint64)(columns + 1) * (guint64)(rows + 1);
    if (columns == 0 || rows == 0 || n > LRG_WATER_SURFACE_MAX_PATCH_VERTICES)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "water patch of %u x %u cells: 1 .. %u vertices allowed",
                     columns, rows, (guint)LRG_WATER_SURFACE_MAX_PATCH_VERTICES);
        return FALSE;
    }
    if (!isfinite (x0) || !isfinite (z0) || !isfinite (x1) || !isfinite (z1) || !isfinite (y) ||
        x0 == x1 || z0 == z1)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "water patch has no area or a non-finite corner");
        return FALSE;
    }

    patch = g_new0 (Patch, 1);
    patch->columns = columns;
    patch->rows = rows;
    patch->positions = g_new (gfloat, n * 3);
    patch->foam = g_new (gfloat, n);
    for (r = 0; r <= rows; r++)
    {
        for (c = 0; c <= columns; c++)
        {
            gsize i;
            gfloat x;
            gfloat z;

            i = (gsize)r * (columns + 1) + c;
            x = x0 + (x1 - x0) * (gfloat)c / (gfloat)columns;
            z = z0 + (z1 - z0) * (gfloat)r / (gfloat)rows;
            patch->positions[i * 3 + 0] = x;
            patch->positions[i * 3 + 1] = y;
            patch->positions[i * 3 + 2] = z;
            patch->foam[i] = foam_func != NULL ? CLAMP (foam_func (x, z, user_data), 0.0f, 1.0f) : 0.0f;
        }
    }
    patch_bounds (patch);
    g_ptr_array_add (self->patches, patch);
    return TRUE;
}

/* patch_triangles: the triangles a patch draws (2 per wet cell) */
static guint
patch_triangles (const Patch *p)
{
    guint n;
    guint k;

    if (p->cells == NULL)
        return p->columns * p->rows * 2;
    n = 0;
    for (k = 0; k < p->columns * p->rows; k++)
        n += p->cells[k] != 0 ? 2 : 0;
    return n;
}

gboolean
lrg_water_surface_add_heightfield (LrgWaterSurface   *self,
                                   gfloat             x0,
                                   gfloat             z0,
                                   gfloat             x1,
                                   gfloat             z1,
                                   guint              columns,
                                   guint              rows,
                                   const gfloat      *heights,
                                   const guint8      *cells,
                                   LrgWaterFoamFunc   foam_func,
                                   gpointer           user_data,
                                   GError           **error)
{
    Patch  *patch;
    guint64 n;
    guint   k;
    guint   wet;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    g_return_val_if_fail (heights != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    n = (guint64)(columns + 1) * (guint64)(rows + 1);
    if (columns == 0 || rows == 0 || n > LRG_WATER_SURFACE_MAX_PATCH_VERTICES)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "water patch of %u x %u cells: 1 .. %u vertices allowed",
                     columns, rows, (guint)LRG_WATER_SURFACE_MAX_PATCH_VERTICES);
        return FALSE;
    }
    for (k = 0; k < (guint)n; k++)
    {
        if (!isfinite (heights[k]))
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                         "water heightfield: height %u is not finite", k);
            return FALSE;
        }
    }
    wet = columns * rows;
    if (cells != NULL)
    {
        wet = 0;
        for (k = 0; k < columns * rows; k++)
            wet += cells[k] != 0 ? 1u : 0u;
    }
    if (wet == 0)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                             "water heightfield has no wet cell");
        return FALSE;
    }
    /* the grid's corners and checks, then the heights over the plane */
    if (!lrg_water_surface_add_grid (self, x0, z0, x1, z1, 0.0f, columns, rows, foam_func,
                                     user_data, error))
        return FALSE;
    patch = g_ptr_array_index (self->patches, self->patches->len - 1);
    for (k = 0; k < (guint)n; k++)
        patch->positions[k * 3 + 1] = heights[k];
    if (cells != NULL)
        patch->cells = g_memdup2 (cells, (gsize)columns * rows);
    patch_bounds (patch);
    return TRUE;
}

guint
lrg_water_surface_get_patch_count (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0);
    return self->patches->len;
}

guint
lrg_water_surface_get_vertex_count (LrgWaterSurface *self)
{
    guint sum;
    guint i;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0);

    sum = 0;
    for (i = 0; i < self->patches->len; i++)
    {
        Patch *p = g_ptr_array_index (self->patches, i);

        sum += (p->columns + 1) * (p->rows + 1);
    }
    return sum;
}

guint
lrg_water_surface_get_triangle_count (LrgWaterSurface *self)
{
    guint sum;
    guint i;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0);

    sum = 0;
    for (i = 0; i < self->patches->len; i++)
    {
        Patch *p = g_ptr_array_index (self->patches, i);

        sum += patch_triangles (p);
    }
    return sum;
}

const gfloat *
lrg_water_surface_get_patch_foam (LrgWaterSurface *self,
                                  guint            patch,
                                  guint           *n_values)
{
    Patch *p;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), NULL);

    if (patch >= self->patches->len)
    {
        if (n_values != NULL)
            *n_values = 0;
        return NULL;
    }
    p = g_ptr_array_index (self->patches, patch);
    if (n_values != NULL)
        *n_values = (p->columns + 1) * (p->rows + 1);
    return p->foam;
}

/* --- GPU --- */

/* program_load: compiles @p on first use and looks its uniforms up;
 * FALSE when it does not compile (reported once) */
static gboolean
program_load (Program     *p,
              const gchar *vs,
              const gchar *fs)
{
    if (p->tried)
        return p->ok;
    if (!IsWindowReady ())
        return FALSE;
    p->tried = TRUE;

    p->shader = lrg_glsl_load_shader (vs, fs);
    if (p->shader.id == 0 || p->shader.id == rlGetShaderIdDefault ())
    {
        g_warning ("water surface: the shader did not compile (GLSL 330 needed)");
        return FALSE;
    }
    p->loc_wave_count = GetShaderLocation (p->shader, "waveCount");
    p->loc_wave_a = GetShaderLocation (p->shader, "waveA");
    p->loc_wave_b = GetShaderLocation (p->shader, "waveB");
    p->loc_time = GetShaderLocation (p->shader, "time");
    p->loc_lit = GetShaderLocation (p->shader, "lit");
    p->loc_moving = GetShaderLocation (p->shader, "moving");
    p->loc_bodied = GetShaderLocation (p->shader, "bodied");
    p->loc_hole_count = GetShaderLocation (p->shader, "holeCount");
    p->loc_hole_a = GetShaderLocation (p->shader, "holeA");
    p->loc_hole_b = GetShaderLocation (p->shader, "holeB");
    p->loc_under = GetShaderLocation (p->shader, "under");
    p->loc_body_at = GetShaderLocation (p->shader, "bodyAt");
    p->loc_view = GetShaderLocation (p->shader, "viewPos");
    p->loc_shallow = GetShaderLocation (p->shader, "shallowColor");
    p->loc_deep = GetShaderLocation (p->shader, "deepColor");
    p->loc_foam = GetShaderLocation (p->shader, "foamColor");
    p->loc_horizon = GetShaderLocation (p->shader, "skyHorizon");
    p->loc_zenith = GetShaderLocation (p->shader, "skyZenith");
    p->loc_sun_dir = GetShaderLocation (p->shader, "sunDir");
    p->loc_sun_color = GetShaderLocation (p->shader, "sunColor");
    p->loc_optics = GetShaderLocation (p->shader, "optics");
    p->loc_has_scene = GetShaderLocation (p->shader, "hasScene");
    p->loc_screen = GetShaderLocation (p->shader, "screenSize");
    p->loc_view_proj = GetShaderLocation (p->shader, "viewProj");
    p->loc_inv_view_proj = GetShaderLocation (p->shader, "invViewProj");
    p->loc_has_depth = GetShaderLocation (p->shader, "hasDepth");
    p->loc_depth_lin = GetShaderLocation (p->shader, "depthLin");
    p->loc_marched = GetShaderLocation (p->shader, "marched");
    p->loc_absorption = GetShaderLocation (p->shader, "absorption");
    p->loc_surface_ex = GetShaderLocation (p->shader, "surfaceEx");
    p->loc_ripple = GetShaderLocation (p->shader, "ripple");
    p->loc_ripple_shift = GetShaderLocation (p->shader, "rippleShift");
    p->loc_output_linear = GetShaderLocation (p->shader, "outputLinear");
    p->shader.locs[SHADER_LOC_MAP_DIFFUSE + SCENE_MAP] = GetShaderLocation (p->shader, "sceneTex");
    p->shader.locs[SHADER_LOC_MAP_DIFFUSE + RIPPLE_MAP] = GetShaderLocation (p->shader, "rippleTex");
    p->shader.locs[SHADER_LOC_MAP_DIFFUSE + DEPTH_MAP] = GetShaderLocation (p->shader, "depthTex");
    lrg_light_set_sample_locations (p->shader, &p->light_locs);
    lrg_light_set_fog_locations (p->shader, &p->fog_locs);
    p->material = LoadMaterialDefault ();
    p->material.shader = p->shader;
    p->ok = TRUE;
    return TRUE;
}

/* needs_depth: whether an option in use reads the frame's depth */
static gboolean
needs_depth (LrgWaterSurface *self)
{
    return self->sea != NULL || self->reflection == LRG_WATER_REFLECTION_MARCHED || self->absorption[0] > 0.0f ||
           self->absorption[1] > 0.0f || self->absorption[2] > 0.0f;
}

/* is_extended: whether any option of the realistic group is on */
static gboolean
is_extended (LrgWaterSurface *self)
{
    return self->n_extra > 0 || self->env_reflection > 0.0f || self->roughness > 0.0f ||
           self->ripples[0] > 0.0f || needs_depth (self);
}

/* ensure_shader: the program the surface draws with as it is set now, or
 * NULL without GL (the plain one stands in for an extended one that does
 * not compile) */
static Program *
ensure_shader (LrgWaterSurface *self)
{
    if (is_extended (self) && program_load (&self->extended, water_ex_vs, water_ex_fs))
        return &self->extended;
    return program_load (&self->plain, water_vs, water_fs) ? &self->plain : NULL;
}

/* ensure_ripples: the ripple texture, mipmapped and repeating */
static void
ensure_ripples (LrgWaterSurface *self)
{
    g_autoptr(GrlImage) image = NULL;
    Image *handle;

    if (self->ripple_tex.id != 0)
        return;
    image = lrg_water_surface_new_ripple_image (RIPPLE_SIZE, 1);
    handle = grl_image_get_handle (image);
    self->ripple_tex = LoadTextureFromImage (*handle);
    if (self->ripple_tex.id == 0)
        return;
    GenTextureMipmaps (&self->ripple_tex);
    SetTextureFilter (self->ripple_tex, TEXTURE_FILTER_ANISOTROPIC_8X);
    SetTextureWrap (self->ripple_tex, TEXTURE_WRAP_REPEAT);
}

/* builds and uploads one patch's raylib mesh */
static void
upload_patch (Patch *patch)
{
    guint n;
    guint r;
    guint c;
    guint t;
    guint i;

    n = (patch->columns + 1) * (patch->rows + 1);
    memset (&patch->mesh, 0, sizeof (patch->mesh));
    patch->mesh.vertexCount = (gint)n;
    patch->mesh.triangleCount = (gint)patch_triangles (patch);
    patch->mesh.vertices = MemAlloc (sizeof (gfloat) * 3 * n);
    patch->mesh.texcoords = MemAlloc (sizeof (gfloat) * 2 * n);
    patch->mesh.colors = MemAlloc (4 * n);
    patch->mesh.indices = MemAlloc (sizeof (gushort) * 3 * (gsize)patch->mesh.triangleCount);
    memcpy (patch->mesh.vertices, patch->positions, sizeof (gfloat) * 3 * n);
    for (i = 0; i < n; i++)
    {
        patch->mesh.texcoords[i * 2 + 0] = patch->positions[i * 3 + 0];
        patch->mesh.texcoords[i * 2 + 1] = patch->positions[i * 3 + 2];
        patch->mesh.colors[i * 4 + 0] = (guchar)(patch->foam[i] * 255.0f + 0.5f);
        patch->mesh.colors[i * 4 + 1] = 0;
        patch->mesh.colors[i * 4 + 2] = 0;
        patch->mesh.colors[i * 4 + 3] = 255;
    }
    t = 0;
    for (r = 0; r < patch->rows; r++)
    {
        for (c = 0; c < patch->columns; c++)
        {
            gushort a = (gushort)(r * (patch->columns + 1) + c);
            gushort b = (gushort)(a + 1);
            gushort d = (gushort)(a + patch->columns + 1);
            gushort e = (gushort)(d + 1);

            /* a heightfield draws its wet cells only */
            if (patch->cells != NULL && patch->cells[r * patch->columns + c] == 0)
                continue;
            patch->mesh.indices[t++] = a;
            patch->mesh.indices[t++] = d;
            patch->mesh.indices[t++] = e;
            patch->mesh.indices[t++] = a;
            patch->mesh.indices[t++] = e;
            patch->mesh.indices[t++] = b;
        }
    }
    UploadMesh (&patch->mesh, FALSE);
    patch->uploaded = TRUE;
}

/* raylib's MatrixMultiply (@a applied first, then @b) without
 * raymath.h (not C89): by element number m0 .. m15 */
static void
mat_elems (const Matrix *m,
           gfloat       *v)
{
    v[0] = m->m0;   v[1] = m->m1;   v[2] = m->m2;   v[3] = m->m3;
    v[4] = m->m4;   v[5] = m->m5;   v[6] = m->m6;   v[7] = m->m7;
    v[8] = m->m8;   v[9] = m->m9;   v[10] = m->m10; v[11] = m->m11;
    v[12] = m->m12; v[13] = m->m13; v[14] = m->m14; v[15] = m->m15;
}

static Matrix
mat_mul (Matrix a,
         Matrix b)
{
    gfloat x[16];
    gfloat y[16];
    gfloat o[16];
    Matrix m;
    guint i;
    guint j;

    mat_elems (&a, x);
    mat_elems (&b, y);
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            o[i * 4 + j] = x[i * 4 + 0] * y[j] + x[i * 4 + 1] * y[4 + j] +
                           x[i * 4 + 2] * y[8 + j] + x[i * 4 + 3] * y[12 + j];
    m.m0 = o[0];   m.m1 = o[1];   m.m2 = o[2];   m.m3 = o[3];
    m.m4 = o[4];   m.m5 = o[5];   m.m6 = o[6];   m.m7 = o[7];
    m.m8 = o[8];   m.m9 = o[9];   m.m10 = o[10]; m.m11 = o[11];
    m.m12 = o[12]; m.m13 = o[13]; m.m14 = o[14]; m.m15 = o[15];
    return m;
}

static Matrix
mat_identity (void)
{
    Matrix m;

    memset (&m, 0, sizeof (m));
    m.m0 = 1.0f;
    m.m5 = 1.0f;
    m.m10 = 1.0f;
    m.m15 = 1.0f;
    return m;
}

typedef void (*CopyTexSubImage2DFn) (guint target,
                                     gint  level,
                                     gint  xoffset,
                                     gint  yoffset,
                                     gint  x,
                                     gint  y,
                                     gint  width,
                                     gint  height);
typedef guint (*GetErrorFn) (void);

/* drop_scene_depth: frees the copy of the depth and its framebuffer */
static void
drop_scene_depth (LrgWaterSurface *self)
{
    /* takes the attached texture with it */
    if (self->scene_depth_fbo != 0)
        rlUnloadFramebuffer (self->scene_depth_fbo);
    else if (self->scene_depth.id != 0)
        rlUnloadTexture (self->scene_depth.id);
    self->scene_depth_fbo = 0;
    memset (&self->scene_depth, 0, sizeof (self->scene_depth));
}

/* make_scene_depth: a depth texture of @format and a framebuffer of it
 * alone, which has no colour to draw or read */
static gboolean
make_scene_depth (LrgWaterSurface *self,
                  guint            format,
                  gint             w,
                  gint             h)
{
    typedef void (*DrawBuffersFn) (gint n, const guint *buffers);
    typedef void (*ReadBufferFn) (guint buffer);
    DrawBuffersFn draw_buffers = (DrawBuffersFn)rlGetProcAddress ("glDrawBuffers");
    ReadBufferFn read_buffer = (ReadBufferFn)rlGetProcAddress ("glReadBuffer");
    const guint none = 0;

    self->scene_depth.id = _lrg_depth_texture_new (format, w, h);
    if (self->scene_depth.id == 0)
        return FALSE;
    self->scene_depth.width = w;
    self->scene_depth.height = h;
    self->scene_depth.mipmaps = 1;
    self->scene_depth.format = PIXELFORMAT_UNCOMPRESSED_R32;
    self->scene_depth_format = format;
    if (draw_buffers == NULL || read_buffer == NULL)
        return TRUE;
    self->scene_depth_fbo = rlLoadFramebuffer ();
    if (self->scene_depth_fbo == 0)
        return TRUE;
    rlFramebufferAttach (self->scene_depth_fbo, self->scene_depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    rlBindFramebuffer (GL_FRAMEBUFFER_BIND, self->scene_depth_fbo);
    draw_buffers (1, &none);
    read_buffer (none);
    return TRUE;
}

/* capture_depth: copies @source's depth buffer into the depth texture.
 * OpenGL ES can only blit it, into the same format, so the texture is made
 * in the format of the source.  What cannot be blitted or named a desktop
 * driver may still convert (glCopyTexSubImage2D).  FALSE when both fail, as
 * for a multisampled buffer: the water then goes without. */
static gboolean
capture_depth (LrgWaterSurface *self,
               guint            source,
               gint             w,
               gint             h)
{
    CopyTexSubImage2DFn copy = (CopyTexSubImage2DFn)rlGetProcAddress ("glCopyTexSubImage2D");
    GetErrorFn get_error = (GetErrorFn)rlGetProcAddress ("glGetError");
    guint format = _lrg_depth_format_of (source);
    gboolean done = FALSE;
    guint i;

    if (self->scene_depth.id != 0 && (self->scene_depth.width != w || self->scene_depth.height != h ||
                                      self->scene_depth_format != format))
        drop_scene_depth (self);
    if (self->scene_depth.id == 0 && !make_scene_depth (self, format, w, h))
        return FALSE;
    if (format != 0 && self->scene_depth_fbo != 0)
        done = _lrg_depth_blit (source, self->scene_depth_fbo, w, h);
    if (!done && copy != NULL && get_error != NULL)
    {
        /* errors of earlier calls are not this one's */
        for (i = 0; i < 16 && get_error () != 0; i++)
            ;
        rlBindFramebuffer (RL_READ_FRAMEBUFFER, source);
        rlActiveTextureSlot (0);
        rlEnableTexture (self->scene_depth.id);
        copy (GL_TEXTURE_2D_ENUM, 0, 0, 0, 0, 0, w, h);
        rlDisableTexture ();
        done = get_error () == 0;
    }
    if (!done && !self->depth_told)
    {
        self->depth_told = TRUE;
        g_message ("LrgWaterSurface: this driver does not copy the depth of the picture (format 0x%x): "
                   "the water goes without absorption and marched reflections", format);
    }
    return done;
}

gboolean
lrg_water_surface_capture_scene (LrgWaterSurface *self)
{
    gboolean half;
    guint source;
    gint w;
    gint h;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);

    self->scene_depth_valid = FALSE;
    if (!IsWindowReady ())
        return FALSE;
    rlDrawRenderBatchActive ();
    w = rlGetFramebufferWidth ();
    h = rlGetFramebufferHeight ();
    if (w <= 0 || h <= 0)
        return FALSE;
    /* read before a new copy is created below: that binds framebuffers */
    source = rlGetActiveFramebuffer ();
    /* the extended program keeps highlights above 1 of an HDR frame */
    half = is_extended (self);
    if (self->scene.id != 0 && (self->scene.texture.width != w || self->scene.texture.height != h ||
                                self->scene_half != half))
    {
        UnloadRenderTexture (self->scene);
        memset (&self->scene, 0, sizeof (self->scene));
    }
    if (self->scene.id == 0)
    {
        if (half)
        {
            self->scene = LoadRenderTextureEx (w, h, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
            if (self->scene.id != 0 && !rlFramebufferComplete (self->scene.id))
            {
                UnloadRenderTexture (self->scene);
                memset (&self->scene, 0, sizeof (self->scene));
            }
        }
        if (self->scene.id == 0)
            self->scene = LoadRenderTexture (w, h);
        if (self->scene.id == 0)
        {
            rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
            return FALSE;
        }
        self->scene_half = half;
        self->scene_mips = 1;
        SetTextureFilter (self->scene.texture, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap (self->scene.texture, TEXTURE_WRAP_CLAMP);
    }
    rlBindFramebuffer (RL_READ_FRAMEBUFFER, source);
    rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->scene.id);
    rlBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BIT);
    if (half && (needs_depth (self) || self->body->len > 0))
        self->scene_depth_valid = capture_depth (self, source, w, h);
    rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
    if (half && self->roughness > 0.0f)
    {
        /* blurred copies for rough reflections */
        self->scene.texture.mipmaps = 1;
        GenTextureMipmaps (&self->scene.texture);
        self->scene_mips = self->scene.texture.mipmaps;
        if (self->scene_mips > 1)
            SetTextureFilter (self->scene.texture, TEXTURE_FILTER_TRILINEAR);
    }
    else
        /* smaller levels of an earlier, rough frame are not this one's */
        self->scene_mips = 1;
    self->scene_valid = TRUE;
    return TRUE;
}

void
lrg_water_surface_drop_scene (LrgWaterSurface *self)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->scene_valid = FALSE;
    self->scene_depth_valid = FALSE;
}

/* set_waves: uploads the waves @program can take to it (it is active),
 * and tells how far they move a vertex up or down and sideways */
static void
set_waves (LrgWaterSurface *self,
           const Program   *program,
           guint            capacity,
           gfloat           time,
           gfloat          *pad_y,
           gfloat          *pad_xz)
{
    gfloat wa[TOTAL_WAVES * 4];
    gfloat wb[TOTAL_WAVES * 4];
    gint count;
    guint i;

    memset (wa, 0, sizeof (wa));
    memset (wb, 0, sizeof (wb));
    *pad_y = 0.0f;
    *pad_xz = 0.0f;
    count = (gint)MIN (total_waves (self), capacity);
    for (i = 0; i < (guint)count; i++)
    {
        wave_params (self, i, wa + i * 4, wb + i * 4);
        *pad_y += fabsf (wa[i * 4 + 2]);
        *pad_xz += fabsf (wb[i * 4 + 1] * wa[i * 4 + 2]);
    }
    SetShaderValue (program->shader, program->loc_wave_count, &count, SHADER_UNIFORM_INT);
    SetShaderValueV (program->shader, program->loc_wave_a, wa, SHADER_UNIFORM_VEC4, (gint)capacity);
    SetShaderValueV (program->shader, program->loc_wave_b, wb, SHADER_UNIFORM_VEC4, (gint)capacity);
    SetShaderValue (program->shader, program->loc_time, &time, SHADER_UNIFORM_FLOAT);
}

/* draw_patches: the patches in the frustum.  The waves move a vertex at
 * most the sum of the amplitudes up or down (@pad_y) and the sum of
 * Q x amplitude sideways (@pad_xz), so the boxes grow by that much. */
/* moving_send: a part's buffers as large and as new as its numbers */
static void
moving_send (Moving *m)
{
    guint n = m->positions->len / 3;

    if (m->room[0] < n || m->room[1] < m->indices->len)
    {
        guint verts = MIN (n + n / 2 + 64, 65535u);
        guint numbers = (m->indices->len + m->indices->len / 2 + 192) / 3 * 3;

        moving_release (m);
        m->mesh.vertexCount = (gint)verts;
        m->mesh.triangleCount = (gint)(numbers / 3);
        m->mesh.vertices = MemAlloc (sizeof (gfloat) * 3 * verts);
        m->mesh.texcoords = MemAlloc (sizeof (gfloat) * 2 * verts);
        m->mesh.colors = MemAlloc (4 * verts);
        m->mesh.indices = MemAlloc (sizeof (gushort) * numbers);
        UploadMesh (&m->mesh, TRUE);
        m->room[0] = verts;
        m->room[1] = numbers;
    }
    if (m->dirty)
    {
        UpdateMeshBuffer (m->mesh, 0, m->positions->data, (gint)(n * 3 * sizeof (gfloat)), 0);
        UpdateMeshBuffer (m->mesh, 1, m->slopes->data, (gint)(n * 2 * sizeof (gfloat)), 0);
        UpdateMeshBuffer (m->mesh, 3, m->colors->data, (gint)(n * 4), 0);
        rlUpdateVertexBufferElements (m->mesh.vboId[6], m->indices->data,
                                      (gint)(m->indices->len * sizeof (gushort)), 0);
        m->dirty = FALSE;
    }
}

/* draw_moving: the mesh that changes, sent when it did */
static void
draw_moving (LrgWaterSurface *self,
             Program         *program,
             gfloat           pad_y,
             gfloat           pad_xz)
{
    LrgDrawFrustum frustum;
    gboolean cull;
    gfloat on = 1.0f;
    gfloat off = 0.0f;
    guint i;

    if (self->moving->len == 0)
        return;
    cull = lrg_draw_cull_frustum_current (&frustum) && isfinite (pad_y) && isfinite (pad_xz);
    rlEnableShader (program->shader.id);
    if (program->loc_moving >= 0)
        SetShaderValue (program->shader, program->loc_moving, &on, SHADER_UNIFORM_FLOAT);
    for (i = 0; i < self->moving->len; i++)
    {
        Moving *m = g_ptr_array_index (self->moving, i);
        guint n = m->positions->len / 3;

        if (n == 0)
            continue;
        if (cull)
        {
            gfloat lo[3] = { m->min[0] - pad_xz, m->min[1] - pad_y, m->min[2] - pad_xz };
            gfloat hi[3] = { m->max[0] + pad_xz, m->max[1] + pad_y, m->max[2] + pad_xz };

            if (!lrg_draw_cull_frustum_box_visible (&frustum, lo, hi))
                continue;
        }
        moving_send (m);
        m->mesh.triangleCount = (gint)(m->indices->len / 3);
        DrawMesh (m->mesh, program->material, mat_identity ());
        m->mesh.triangleCount = (gint)(m->room[1] / 3);
    }
    rlEnableShader (program->shader.id);
    if (program->loc_moving >= 0)
        SetShaderValue (program->shader, program->loc_moving, &off, SHADER_UNIFORM_FLOAT);
}

static void
draw_patches (LrgWaterSurface *self,
              Material         material,
              gfloat           pad_y,
              gfloat           pad_xz)
{
    LrgDrawFrustum frustum;
    gboolean cull;
    guint i;

    cull = lrg_draw_cull_frustum_current (&frustum);
    if (!isfinite (pad_y) || !isfinite (pad_xz))
        cull = FALSE;
    for (i = 0; i < self->patches->len; i++)
    {
        Patch *p = g_ptr_array_index (self->patches, i);

        if (cull)
        {
            gfloat lo[3];
            gfloat hi[3];

            lo[0] = p->min[0] - pad_xz;
            lo[1] = p->min[1] - pad_y;
            lo[2] = p->min[2] - pad_xz;
            hi[0] = p->max[0] + pad_xz;
            hi[1] = p->max[1] + pad_y;
            hi[2] = p->max[2] + pad_xz;
            if (!lrg_draw_cull_frustum_box_visible (&frustum, lo, hi))
                continue;
        }
        DrawMesh (p->mesh, material, mat_identity ());
    }
}

/* upload_patches: the meshes of patches added since the last draw */
static void
upload_patches (LrgWaterSurface *self)
{
    guint i;

    for (i = 0; i < self->patches->len; i++)
    {
        Patch *p = g_ptr_array_index (self->patches, i);

        if (!p->uploaded)
            upload_patch (p);
    }
}

/* set_extended: the uniforms only the extended program has, its textures
 * and the environment (@lights' one unless the surface has its own) */
static void
set_extended (LrgWaterSurface *self,
              Program         *program,
              LrgLightSet     *lights,
              const Matrix    *view_proj)
{
    LrgEnvironment *lit_env = lights != NULL ? lrg_light_set_get_environment (lights) : NULL;
    LrgEnvironment *env = self->environment != NULL ? self->environment : lit_env;
    Matrix projection = rlGetMatrixProjection ();
    gfloat vp[16];
    gfloat inv[16];
    Matrix inverse;
    gfloat lin[3];
    gfloat surface[2];
    gfloat ripple[4];
    gfloat shift[4];
    gdouble q[2];
    gint has_depth;
    gint marched;
    gint linear;
    gint unit;

    mat_elems (view_proj, vp);
    if (!lrg_math3d_invert (vp, inv))
        memcpy (inv, vp, sizeof (inv));
    inverse.m0 = inv[0];   inverse.m1 = inv[1];   inverse.m2 = inv[2];   inverse.m3 = inv[3];
    inverse.m4 = inv[4];   inverse.m5 = inv[5];   inverse.m6 = inv[6];   inverse.m7 = inv[7];
    inverse.m8 = inv[8];   inverse.m9 = inv[9];   inverse.m10 = inv[10]; inverse.m11 = inv[11];
    inverse.m12 = inv[12]; inverse.m13 = inv[13]; inverse.m14 = inv[14]; inverse.m15 = inv[15];
    rlSetUniformMatrix (program->loc_inv_view_proj, inverse);

    has_depth = self->scene_valid && self->scene_depth_valid ? 1 : 0;
    marched = self->reflection == LRG_WATER_REFLECTION_MARCHED ? 1 : 0;
    lin[0] = projection.m10;
    lin[1] = projection.m14;
    lin[2] = projection.m15 > 0.5f ? 1.0f : 0.0f;
    surface[0] = self->env_reflection;
    surface[1] = self->roughness;
    if (self->ripples[0] > 0.0f)
        ensure_ripples (self);
    ripple[0] = self->ripple_tex.id != 0 ? self->ripples[0] : 0.0f;
    ripple[1] = 1.0f / self->ripples[1];
    ripple[2] = self->ripples[2] / self->ripples[1];
    ripple[3] = self->scene_mips > 1 ? 7.0f : 0.0f;
    /* where the draw space's origin lies in each layer, in double like
     * the waves' phase (the second layer is turned, see the shader) */
    q[0] = self->origin[0] / self->ripples[1];
    q[1] = self->origin[1] / self->ripples[1];
    shift[0] = (gfloat)fmod (q[0], 1.0);
    shift[1] = (gfloat)fmod (q[1], 1.0);
    shift[2] = (gfloat)fmod ((0.8 * q[0] - 0.6 * q[1]) * 2.17, 1.0);
    shift[3] = (gfloat)fmod ((0.6 * q[0] + 0.8 * q[1]) * 2.17, 1.0);
    SetShaderValue (program->shader, program->loc_has_depth, &has_depth, SHADER_UNIFORM_INT);
    SetShaderValue (program->shader, program->loc_depth_lin, lin, SHADER_UNIFORM_VEC3);
    linear = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1 : 0;
    SetShaderValue (program->shader, program->loc_output_linear, &linear, SHADER_UNIFORM_INT);
    SetShaderValue (program->shader, program->loc_marched, &marched, SHADER_UNIFORM_INT);
    SetShaderValue (program->shader, program->loc_absorption, self->absorption, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_surface_ex, surface, SHADER_UNIFORM_VEC2);
    SetShaderValue (program->shader, program->loc_ripple, ripple, SHADER_UNIFORM_VEC4);
    SetShaderValue (program->shader, program->loc_ripple_shift, shift, SHADER_UNIFORM_VEC4);
    program->material.maps[RIPPLE_MAP].texture = self->ripple_tex;
    program->material.maps[DEPTH_MAP].texture = has_depth ? self->scene_depth : (Texture2D){ 0 };

    /* the environment hook, always bound (its cube samplers must not share
     * a unit with the 2D ones).  The scene's own environment sits on the
     * units the lit shader left it on; another one goes above them, so what
     * is drawn after the water still finds its own */
    unit = lrg_light_set_hook_unit_first ();
    if (env != lit_env && lrg_light_set_hook_unit_usable (unit + 12))
        unit += 12;
    lrg_environment_bind_private (self->env_reflection > 0.0f ? env : NULL, program->shader.id, &unit);
    rlActiveTextureSlot (0);
}

/* set_holes: what the surface and the liquid leave out */
static void
set_holes (LrgWaterSurface *self,
           const Program   *program)
{
    gfloat a[LRG_WATER_SURFACE_MAX_HOLES * 4];
    gfloat b[LRG_WATER_SURFACE_MAX_HOLES * 4];
    gint count = (gint)self->n_holes;
    guint i;

    memset (a, 0, sizeof (a));
    memset (b, 0, sizeof (b));
    for (i = 0; i < self->n_holes; i++)
    {
        memcpy (&a[i * 4], self->holes[i], 3 * sizeof (gfloat));
        memcpy (&b[i * 4], self->holes[i] + 3, 2 * sizeof (gfloat));
    }
    SetShaderValue (program->shader, program->loc_hole_count, &count, SHADER_UNIFORM_INT);
    SetShaderValueV (program->shader, program->loc_hole_a, a, SHADER_UNIFORM_VEC4, LRG_WATER_SURFACE_MAX_HOLES);
    SetShaderValueV (program->shader, program->loc_hole_b, b, SHADER_UNIFORM_VEC4, LRG_WATER_SURFACE_MAX_HOLES);
}

/* fill_body: draws the liquid itself into the picture that was captured, and
 * captures it again with that.  FALSE when it cannot, and nothing is drawn. */
static gboolean
fill_body (LrgWaterSurface *self,
           const gfloat    *eye,
           LrgLightSet     *lights,
           const Matrix    *view_proj)
{
    const guint source = rlGetActiveFramebuffer ();
    const gint w = rlGetFramebufferWidth ();
    const gint h = rlGetFramebufferHeight ();
    gfloat vp[16];
    gfloat inv[16];
    gfloat screen[2] = { (gfloat)w, (gfloat)h };
    Matrix inverse;
    const gint under = self->under ? 1 : 0;
    gint linear;
    gint lit;
    gint n = (gint)(self->body->len / 3);
    guint i;

    if (self->body->len == 0 || !self->scene_valid || !self->scene_depth_valid)
        return FALSE;
    if (!program_load (&self->thick, water_thick_vs, water_thick_fs) || !program_load (&self->fill, water_fill_vs, water_fill_fs))
        return FALSE;
    mat_elems (view_proj, vp);
    if (!lrg_math3d_invert (vp, inv))
        return FALSE;
    inverse.m0 = inv[0];   inverse.m1 = inv[1];   inverse.m2 = inv[2];   inverse.m3 = inv[3];
    inverse.m4 = inv[4];   inverse.m5 = inv[5];   inverse.m6 = inv[6];   inverse.m7 = inv[7];
    inverse.m8 = inv[8];   inverse.m9 = inv[9];   inverse.m10 = inv[10]; inverse.m11 = inv[11];
    inverse.m12 = inv[12]; inverse.m13 = inv[13]; inverse.m14 = inv[14]; inverse.m15 = inv[15];
    if (self->lengths.id != 0 && (self->lengths.texture.width != w || self->lengths.texture.height != h))
    {
        UnloadRenderTexture (self->lengths);
        memset (&self->lengths, 0, sizeof (self->lengths));
    }
    if (self->lengths.id == 0)
    {
        /* ES adds into half floats only */
        self->lengths = LoadRenderTextureEx (w, h, rlGetVersion () >= RL_OPENGL_ES_20 ? PIXELFORMAT_UNCOMPRESSED_R16G16B16A16
                                                                                      : PIXELFORMAT_UNCOMPRESSED_R32G32B32A32);
        rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
        if (self->lengths.id == 0)
            return FALSE;
        SetTextureFilter (self->lengths.texture, TEXTURE_FILTER_POINT);
    }
    if (self->body_dirty || self->body_mesh.vboId == NULL)
    {
        if (n > self->body_room)
        {
            if (self->body_mesh.vboId != NULL)
                UnloadMesh (self->body_mesh);
            memset (&self->body_mesh, 0, sizeof (self->body_mesh));
            self->body_room = (n + n / 2 + 191) / 3 * 3;
            self->body_mesh.vertexCount = self->body_room;
            self->body_mesh.triangleCount = self->body_room / 3;
            self->body_mesh.vertices = MemAlloc (sizeof (gfloat) * 3 * (guint)self->body_room);
            UploadMesh (&self->body_mesh, TRUE);
        }
        UpdateMeshBuffer (self->body_mesh, 0, self->body->data, (gint)(self->body->len * sizeof (gfloat)), 0);
        self->body_dirty = FALSE;
    }
    if (self->page.vboId == NULL)
    {
        static const gfloat corners[9] = { -1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f, -1.0f, 3.0f, 0.0f };

        self->page.vertexCount = 3;
        self->page.triangleCount = 1;
        self->page.vertices = MemAlloc (sizeof (corners));
        memcpy (self->page.vertices, corners, sizeof (corners));
        UploadMesh (&self->page, FALSE);
    }

    /* the lengths */
    rlEnableFramebuffer (self->lengths.id);
    rlClearColor (0, 0, 0, 0);
    rlClearScreenBuffers ();
    rlDisableDepthTest ();
    rlDisableDepthMask ();
    rlDisableBackfaceCulling ();
    rlEnableColorBlend ();
    rlSetBlendFactors (GL_ONE_FACTOR, GL_ONE_FACTOR, GL_ADD_EQUATION);
    rlSetBlendMode (BLEND_CUSTOM);
    rlEnableShader (self->thick.shader.id);
    SetShaderValue (self->thick.shader, self->thick.loc_view, eye, SHADER_UNIFORM_VEC3);
    SetShaderValue (self->thick.shader, self->thick.loc_screen, screen, SHADER_UNIFORM_VEC2);
    rlSetUniformMatrix (self->thick.loc_inv_view_proj, inverse);
    self->thick.material.maps[DEPTH_MAP].texture = self->scene_depth;
    self->body_mesh.vertexCount = n;
    self->body_mesh.triangleCount = n / 3;
    DrawMesh (self->body_mesh, self->thick.material, mat_identity ());
    self->body_mesh.vertexCount = self->body_room;
    for (i = 0; i < self->moving->len; i++)
    {
        Moving *m = g_ptr_array_index (self->moving, i);

        if (m->tops == 0)
            continue;
        moving_send (m);
        m->mesh.triangleCount = (gint)(m->tops / 3);
        DrawMesh (m->mesh, self->thick.material, mat_identity ());
        m->mesh.triangleCount = (gint)(m->room[1] / 3);
    }
    self->thick.material.maps[DEPTH_MAP].texture = (Texture2D){ 0 };

    /* the liquid */
    rlEnableFramebuffer (source);
    rlSetBlendMode (BLEND_ALPHA);
    rlDisableColorBlend ();
    rlEnableShader (self->fill.shader.id);
    linear = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1 : 0;
    SetShaderValue (self->fill.shader, self->fill.loc_view, eye, SHADER_UNIFORM_VEC3);
    SetShaderValue (self->fill.shader, self->fill.loc_screen, screen, SHADER_UNIFORM_VEC2);
    SetShaderValue (self->fill.shader, self->fill.loc_deep, self->deep, SHADER_UNIFORM_VEC3);
    SetShaderValue (self->fill.shader, self->fill.loc_absorption, self->absorption, SHADER_UNIFORM_VEC3);
    SetShaderValue (self->fill.shader, self->fill.loc_body_at, self->body_at, SHADER_UNIFORM_VEC3);
    SetShaderValue (self->fill.shader, self->fill.loc_output_linear, &linear, SHADER_UNIFORM_INT);
    SetShaderValue (self->fill.shader, self->fill.loc_under, &under, SHADER_UNIFORM_INT);
    rlSetUniformMatrix (self->fill.loc_inv_view_proj, inverse);
    set_holes (self, &self->fill);
    lit = lrg_light_set_upload_sample (lights, self->fill.shader, &self->fill.light_locs) ? 1 : 0;
    SetShaderValue (self->fill.shader, self->fill.loc_lit, &lit, SHADER_UNIFORM_INT);
    lrg_light_set_upload_fog (lights, self->fill.shader, &self->fill.fog_locs);
    self->fill.material.maps[SCENE_MAP].texture = self->scene.texture;
    self->fill.material.maps[DEPTH_MAP].texture = self->scene_depth;
    self->fill.material.maps[RIPPLE_MAP].texture = self->lengths.texture;
    DrawMesh (self->page, self->fill.material, mat_identity ());
    self->fill.material.maps[SCENE_MAP].texture = (Texture2D){ 0 };
    self->fill.material.maps[DEPTH_MAP].texture = (Texture2D){ 0 };
    self->fill.material.maps[RIPPLE_MAP].texture = (Texture2D){ 0 };
    rlEnableColorBlend ();
    rlEnableDepthTest ();
    rlEnableDepthMask ();
    rlEnableBackfaceCulling ();

    rlBindFramebuffer (RL_READ_FRAMEBUFFER, source);
    rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->scene.id);
    rlBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BIT);
    rlEnableFramebuffer (source);
    return TRUE;
}

/* sea_look: what the surface gives to the drawing of open water */
static void
sea_look (LrgWaterSurface *self,
          WaterSeaLook    *look)
{
    LrgLightSet *lights = lrg_light_set_get_bound ();

    ensure_ripples (self);
    memset (look, 0, sizeof *look);
    look->foam_color = self->foam;
    look->horizon = self->horizon;
    look->zenith = self->zenith;
    look->sun_dir = self->sun_dir;
    look->sun_color = self->sun_color;
    look->optics = self->optics;
    look->env_reflection = self->env_reflection;
    look->roughness = self->roughness;
    look->marched = self->reflection == LRG_WATER_REFLECTION_MARCHED;
    if (self->scene_valid && self->scene.id != 0)
        look->scene = self->scene.texture;
    look->scene_mips = self->scene_mips;
    if (self->scene_valid && self->scene_depth_valid)
        look->depth = self->scene_depth;
    look->environment = self->environment != NULL ? self->environment : lights != NULL ? lrg_light_set_get_environment (lights) : NULL;
    look->lights = lights;
    look->ripples = self->ripple_tex;
}

/* _lrg_water_surface_set_sea: draws open water from now on, or the patches
 * again for %NULL */
void
_lrg_water_surface_set_sea (LrgWaterSurface     *self,
                            const WaterSeaInput *input)
{
    if (input == NULL)
    {
        g_clear_pointer (&self->sea, _lrg_water_sea_free);
        return;
    }
    if (self->sea == NULL)
        self->sea = _lrg_water_sea_new ();
    _lrg_water_sea_set (self->sea, input);
}

/* _lrg_water_surface_draw_below: what is seen in the water when the camera is in
 * it, after lrg_water_surface_capture_scene() and before the surface */
gboolean
_lrg_water_surface_draw_below (LrgWaterSurface *self,
                               const gfloat    *eye)
{
    WaterSeaLook look;

    if (self->sea == NULL || !IsWindowReady ())
        return FALSE;
    sea_look (self, &look);
    return _lrg_water_sea_draw_below (self->sea, &look, eye);
}

gboolean
_lrg_water_surface_draw_lens (LrgWaterSurface *self)
{
    WaterSeaLook look;

    if (self->sea == NULL || !lrg_water_surface_capture_scene (self))
        return FALSE;
    sea_look (self, &look);
    self->scene_valid = FALSE;
    return _lrg_water_sea_draw_lens (self->sea, &look);
}

gboolean
lrg_water_surface_draw (LrgWaterSurface *self,
                        const gfloat    *eye,
                        gfloat           time)
{
    LrgLightSet *lights;
    Program *program;
    Matrix view_proj;
    gfloat pad_y;
    gfloat pad_xz;
    gfloat screen[2];
    gint lit;
    gint has_scene;
    gint bodied;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    g_return_val_if_fail (eye != NULL, FALSE);

    if (self->sea != NULL)
    {
        WaterSeaLook look;
        gboolean drawn;

        if (!IsWindowReady ())
            return FALSE;
        sea_look (self, &look);
        memcpy (self->sea_eye, eye, sizeof self->sea_eye);
        drawn = _lrg_water_sea_draw (self->sea, &look, eye);
        self->scene_valid = FALSE;
        return drawn;
    }
    if (self->patches->len == 0 && self->moving->len == 0 && self->body->len == 0)
        return TRUE;
    program = ensure_shader (self);
    if (program == NULL)
        return FALSE;

    rlDrawRenderBatchActive ();
    upload_patches (self);

    screen[0] = (gfloat)rlGetFramebufferWidth ();
    screen[1] = (gfloat)rlGetFramebufferHeight ();
    view_proj = mat_mul (rlGetMatrixModelview (), rlGetMatrixProjection ());
    lights = lrg_light_set_get_bound ();
    bodied = program == &self->extended && fill_body (self, eye, lights, &view_proj) ? 1 : 0;
    has_scene = self->scene_valid && self->scene.id != 0 ? 1 : 0;
    program->material.maps[SCENE_MAP].texture = has_scene ? self->scene.texture : (Texture2D){ 0 };

    rlEnableShader (program->shader.id);
    set_waves (self, program, program == &self->extended ? TOTAL_WAVES : LRG_WATER_SURFACE_MAX_WAVES, time,
               &pad_y, &pad_xz);
    SetShaderValue (program->shader, program->loc_view, eye, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_shallow, self->shallow, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_deep, self->deep, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_foam, self->foam, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_horizon, self->horizon, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_zenith, self->zenith, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_sun_dir, self->sun_dir, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_sun_color, self->sun_color, SHADER_UNIFORM_VEC3);
    SetShaderValue (program->shader, program->loc_optics, self->optics, SHADER_UNIFORM_VEC4);
    SetShaderValue (program->shader, program->loc_has_scene, &has_scene, SHADER_UNIFORM_INT);
    SetShaderValue (program->shader, program->loc_screen, screen, SHADER_UNIFORM_VEC2);
    rlSetUniformMatrix (program->loc_view_proj, view_proj);
    if (program == &self->extended)
    {
        set_extended (self, program, lights, &view_proj);
        SetShaderValue (program->shader, program->loc_bodied, &bodied, SHADER_UNIFORM_INT);
        set_holes (self, program);
    }
    lit = lrg_light_set_upload_sample (lights, program->shader, &program->light_locs) ? 1 : 0;
    SetShaderValue (program->shader, program->loc_lit, &lit, SHADER_UNIFORM_INT);
    lrg_light_set_upload_fog (lights, program->shader, &program->fog_locs);

    /* translucent without a scene copy; seen from both sides; never
     * hides what is drawn after it */
    rlSetBlendMode (BLEND_ALPHA);
    rlEnableColorBlend ();
    rlDisableBackfaceCulling ();
    rlDisableDepthMask ();
    draw_patches (self, program->material, pad_y, pad_xz);
    draw_moving (self, program, pad_y, pad_xz);
    rlEnableDepthMask ();
    rlEnableBackfaceCulling ();
    program->material.maps[SCENE_MAP].texture = (Texture2D){ 0 };
    program->material.maps[DEPTH_MAP].texture = (Texture2D){ 0 };
    /* the copy belongs to the frame it was taken in */
    self->scene_valid = FALSE;
    return TRUE;
}

gboolean
lrg_water_surface_draw_depth (LrgWaterSurface *self,
                              gfloat           time)
{
    Program *program = &self->depth_only;
    gfloat pad_y;
    gfloat pad_xz;

    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);

    if (self->sea != NULL)
        return IsWindowReady () && _lrg_water_sea_draw_depth (self->sea, self->sea_eye);
    if (self->patches->len == 0 && self->moving->len == 0)
        return TRUE;
    if (!program_load (program, water_ex_vs, water_depth_fs))
        return FALSE;
    rlDrawRenderBatchActive ();
    upload_patches (self);
    rlEnableShader (program->shader.id);
    set_waves (self, program, TOTAL_WAVES, time, &pad_y, &pad_xz);

    rlDisableBackfaceCulling ();
    rlEnableDepthMask ();
    rlColorMask (FALSE, FALSE, FALSE, FALSE);
    draw_patches (self, program->material, pad_y, pad_xz);
    draw_moving (self, program, pad_y, pad_xz);
    rlColorMask (TRUE, TRUE, TRUE, TRUE);
    rlEnableBackfaceCulling ();
    return TRUE;
}

void
lrg_water_surface_release_gpu (LrgWaterSurface *self)
{
    guint i;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));

    for (i = 0; i < self->patches->len; i++)
    {
        Patch *p = g_ptr_array_index (self->patches, i);

        if (p->uploaded)
        {
            UnloadMesh (p->mesh);
            memset (&p->mesh, 0, sizeof (p->mesh));
            p->uploaded = FALSE;
        }
    }
    for (i = 0; i < self->moving->len; i++)
        moving_release (g_ptr_array_index (self->moving, i));
    if (self->sea != NULL)
        _lrg_water_sea_release_gpu (self->sea);
    program_release (&self->plain);
    program_release (&self->extended);
    program_release (&self->depth_only);
    program_release (&self->thick);
    program_release (&self->fill);
    if (self->body_mesh.vboId != NULL)
        UnloadMesh (self->body_mesh);
    memset (&self->body_mesh, 0, sizeof (self->body_mesh));
    self->body_room = 0;
    if (self->page.vboId != NULL)
        UnloadMesh (self->page);
    memset (&self->page, 0, sizeof (self->page));
    if (self->lengths.id != 0)
        UnloadRenderTexture (self->lengths);
    memset (&self->lengths, 0, sizeof (self->lengths));
    if (self->ripple_tex.id != 0)
        UnloadTexture (self->ripple_tex);
    memset (&self->ripple_tex, 0, sizeof (self->ripple_tex));
    if (self->scene.id != 0)
        UnloadRenderTexture (self->scene);
    memset (&self->scene, 0, sizeof (self->scene));
    drop_scene_depth (self);
    self->scene_valid = FALSE;
    self->scene_depth_valid = FALSE;
    self->scene_mips = 0;
}

/* --- the realistic group --- */

void
lrg_water_surface_set_extra_waves (LrgWaterSurface    *self,
                                   const LrgWaterWave *waves,
                                   guint               n_waves)
{
    guint i;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (waves != NULL || n_waves == 0);

    self->n_extra = MIN (n_waves, (guint)LRG_WATER_SURFACE_MAX_EXTRA_WAVES);
    for (i = 0; i < self->n_extra; i++)
        wave_clean (&self->extra[i], &waves[i]);
}

guint
lrg_water_surface_get_n_extra_waves (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0);
    return self->n_extra;
}

gboolean
lrg_water_surface_get_extra_wave (LrgWaterSurface *self,
                                  guint            index,
                                  LrgWaterWave    *out_wave)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    g_return_val_if_fail (out_wave != NULL, FALSE);

    if (index >= self->n_extra)
        return FALSE;
    *out_wave = self->extra[index];
    return TRUE;
}

void
lrg_water_surface_generate_waves (LrgWaterSurface *self,
                                  guint32          seed,
                                  guint            n_waves,
                                  gfloat           wind_x,
                                  gfloat           wind_z,
                                  gfloat           spread,
                                  gfloat           min_wavelength,
                                  gfloat           max_wavelength,
                                  gfloat           height,
                                  gfloat           steepness)
{
    LrgWaterWave waves[TOTAL_WAVES];
    guint32 state = lrg_hash_mix (seed ^ 0x57a7e25fU);
    gfloat sum = 0.0f;
    gfloat wind;
    guint first;
    guint i;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (n_waves > 0);
    g_return_if_fail (min_wavelength > 0.0f && max_wavelength >= min_wavelength);
    g_return_if_fail (isfinite (max_wavelength) && isfinite (height));

    n_waves = MIN (n_waves, (guint)TOTAL_WAVES);
    wind = atan2f (wind_z, wind_x);
    if (!isfinite (wind))
        wind = 0.0f;
    spread = CLAMP (spread, 0.0f, 1.0f);
    for (i = 0; i < n_waves; i++)
    {
        /* one wave in each equal part of the octaves, the longest first */
        gfloat part = ((gfloat)i + (gfloat)lrg_hash_next_unit (&state)) / (gfloat)n_waves;
        gfloat u = (gfloat)lrg_hash_next_unit (&state) * 2.0f - 1.0f;
        gfloat angle;

        waves[i].wavelength = max_wavelength * powf (min_wavelength / max_wavelength, part);
        /* most of them near the wind; short waves scatter more */
        angle = wind + u * fabsf (u) * spread * (gfloat)G_PI_2 * (0.5f + 0.5f * part);
        waves[i].direction[0] = cosf (angle);
        waves[i].direction[1] = sinf (angle);
        waves[i].speed = sqrtf (9.81f * waves[i].wavelength / (gfloat)(2.0 * G_PI));
        waves[i].amplitude = waves[i].wavelength;
        waves[i].steepness = steepness;
        sum += waves[i].amplitude;
    }
    for (i = 0; i < n_waves; i++)
        waves[i].amplitude *= MAX (height, 0.0f) / sum;

    first = MIN (n_waves, (guint)LRG_WATER_SURFACE_MAX_WAVES);
    lrg_water_surface_set_wave_count (self, 0);
    for (i = 0; i < first; i++)
        lrg_water_surface_set_wave (self, i, &waves[i]);
    lrg_water_surface_set_extra_waves (self, waves + first, n_waves - first);
}

void
lrg_water_surface_set_environment (LrgWaterSurface *self,
                                   LrgEnvironment  *environment)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (environment == NULL || LRG_IS_ENVIRONMENT (environment));
    g_set_object (&self->environment, environment);
}

LrgEnvironment *
lrg_water_surface_get_environment (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), NULL);
    return self->environment;
}

/* unit_clean: @v in 0 .. @max, 0 for a non-finite one */
static gfloat
unit_clean (gfloat v,
            gfloat max)
{
    return isfinite (v) ? CLAMP (v, 0.0f, max) : 0.0f;
}

void
lrg_water_surface_set_environment_reflection (LrgWaterSurface *self,
                                              gfloat           amount)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->env_reflection = unit_clean (amount, 1.0f);
}

gfloat
lrg_water_surface_get_environment_reflection (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0.0f);
    return self->env_reflection;
}

void
lrg_water_surface_set_roughness (LrgWaterSurface *self,
                                 gfloat           roughness)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->roughness = unit_clean (roughness, 1.0f);
}

gfloat
lrg_water_surface_get_roughness (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), 0.0f);
    return self->roughness;
}

void
lrg_water_surface_set_ripples (LrgWaterSurface *self,
                               gfloat           strength,
                               gfloat           size,
                               gfloat           speed)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->ripples[0] = unit_clean (strength, 2.0f);
    if (size > 0.0f && isfinite (size))
        self->ripples[1] = MAX (size, 0.001f);
    self->ripples[2] = isfinite (speed) ? speed : 0.0f;
}

void
lrg_water_surface_get_ripples (LrgWaterSurface *self,
                               gfloat          *strength,
                               gfloat          *size,
                               gfloat          *speed)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    if (strength != NULL)
        *strength = self->ripples[0];
    if (size != NULL)
        *size = self->ripples[1];
    if (speed != NULL)
        *speed = self->ripples[2];
}

GrlImage *
lrg_water_surface_new_ripple_image (guint   size,
                                    guint32 seed)
{
    g_autofree gfloat *slopes = NULL;
    g_autofree gfloat *sine = NULL;
    GrlColor black = { 128, 128, 0, 255 };
    guint32 state = lrg_hash_mix (seed ^ 0x3c6ef372U);
    GrlImage *image;
    guint8 *pixels;
    gsize n_bytes = 0;
    gsize n;
    gsize i;
    gdouble sum = 0.0;
    gfloat scale;
    guint w;
    guint x;
    guint y;

    g_return_val_if_fail (size >= 16 && size <= 1024, NULL);

    n = (gsize)size * size;
    slopes = g_new0 (gfloat, n * 2);
    sine = g_new (gfloat, size);
    for (x = 0; x < size; x++)
        sine[x] = (gfloat)sin (2.0 * G_PI * (gdouble)x / (gdouble)size);

    /* whole numbers of waves along both sides, so the square repeats; the
     * table holds one period, so the sum is exact in the phase too */
    for (w = 0; w < RIPPLE_WAVES; w++)
    {
        gfloat k = 2.0f * powf ((gfloat)RIPPLE_MAX_K / 2.0f, (gfloat)lrg_hash_next_unit (&state));
        gfloat a = (gfloat)(lrg_hash_next_unit (&state) * 2.0 * G_PI);
        gint kx = (gint)lrintf (k * cosf (a));
        gint kz = (gint)lrintf (k * sinf (a));
        guint phase = (guint)(lrg_hash_next_unit (&state) * (gdouble)size) % size;
        gfloat len = sqrtf ((gfloat)(kx * kx + kz * kz));
        gfloat weight;

        if (kx == 0 && kz == 0)
            continue;
        weight = 1.0f / (len * sqrtf (len));   /* unit slope direction, k^-0.5 */
        for (y = 0; y < size; y++)
        {
            for (x = 0; x < size; x++)
            {
                gint64 at = (gint64)kx * x + (gint64)kz * y + phase;
                gfloat s = sine[((at % (gint64)size) + size) % size] * weight;

                slopes[((gsize)y * size + x) * 2 + 0] += s * (gfloat)kx;
                slopes[((gsize)y * size + x) * 2 + 1] += s * (gfloat)kz;
            }
        }
    }
    for (i = 0; i < n * 2; i++)
        sum += (gdouble)slopes[i] * slopes[i];
    /* a strength of 1 is a mean squared slope of 0.1 per axis: few pixels
     * then clip */
    scale = sum > 0.0 ? sqrtf (0.1f / (gfloat)(sum / (gdouble)(n * 2))) : 0.0f;

    image = grl_image_new_color ((gint)size, (gint)size, &black);
    pixels = grl_image_get_pixels (image, &n_bytes);
    if (pixels == NULL || n_bytes < n * 4)
        return image;
    for (i = 0; i < n; i++)
    {
        gfloat sx = CLAMP (slopes[i * 2 + 0] * scale, -1.0f, 1.0f);
        gfloat sz = CLAMP (slopes[i * 2 + 1] * scale, -1.0f, 1.0f);

        pixels[i * 4 + 0] = (guint8)lrintf ((sx * 0.5f + 0.5f) * 255.0f);
        pixels[i * 4 + 1] = (guint8)lrintf ((sz * 0.5f + 0.5f) * 255.0f);
        pixels[i * 4 + 2] = (guint8)lrintf ((sx * sx + sz * sz) * 0.5f * 255.0f);
        pixels[i * 4 + 3] = 255;
    }
    return image;
}

void
lrg_water_surface_set_absorption (LrgWaterSurface *self,
                                  gfloat           red,
                                  gfloat           green,
                                  gfloat           blue)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->absorption[0] = unit_clean (red, 1000.0f);
    self->absorption[1] = unit_clean (green, 1000.0f);
    self->absorption[2] = unit_clean (blue, 1000.0f);
}

void
lrg_water_surface_get_absorption (LrgWaterSurface *self,
                                  gfloat          *red,
                                  gfloat          *green,
                                  gfloat          *blue)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    if (red != NULL)
        *red = self->absorption[0];
    if (green != NULL)
        *green = self->absorption[1];
    if (blue != NULL)
        *blue = self->absorption[2];
}

void
lrg_water_surface_set_reflection (LrgWaterSurface    *self,
                                  LrgWaterReflection  reflection)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    self->reflection = reflection == LRG_WATER_REFLECTION_MARCHED ? LRG_WATER_REFLECTION_MARCHED
                                                                  : LRG_WATER_REFLECTION_SIMPLE;
}

LrgWaterReflection
lrg_water_surface_get_reflection (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), LRG_WATER_REFLECTION_SIMPLE);
    return self->reflection;
}

gboolean
lrg_water_surface_has_scene_depth (LrgWaterSurface *self)
{
    g_return_val_if_fail (LRG_IS_WATER_SURFACE (self), FALSE);
    return self->scene_depth_valid;
}

/* --- prewarm --- */

/* lrg_water_surface_prewarm: what the first draw builds (the shader and
 * every patch's mesh), built now */
static gboolean
lrg_water_surface_prewarm (LrgPrewarmable *prewarmable)
{
    LrgWaterSurface *self = LRG_WATER_SURFACE (prewarmable);

    /* the shader even without patches: they may come later */
    if (ensure_shader (self) == NULL)
        return TRUE;
    if (self->ripples[0] > 0.0f)
        ensure_ripples (self);
    upload_patches (self);
    return TRUE;
}

static void
lrg_water_surface_prewarmable_init (LrgPrewarmableInterface *iface)
{
    iface->prewarm = lrg_water_surface_prewarm;
}

void
lrg_water_surface_set_body (LrgWaterSurface *self,
                            const gfloat    *triangles,
                            gsize            n_floats)
{
    gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
    gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
    gsize i;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    n_floats = triangles != NULL ? MIN (n_floats, (gsize)G_MAXINT / 8) / 9 * 9 : 0;
    g_array_set_size (self->body, 0);
    if (n_floats > 0)
        g_array_append_vals (self->body, triangles, (guint)n_floats);
    self->body_dirty = TRUE;
    for (i = 0; i < n_floats; i++)
    {
        lo[i % 3] = MIN (lo[i % 3], triangles[i]);
        hi[i % 3] = MAX (hi[i % 3], triangles[i]);
    }
    for (i = 0; i < 3 && n_floats > 0; i++)
        self->body_at[i] = 0.5f * (lo[i] + hi[i]);
}

void
lrg_water_surface_set_holes (LrgWaterSurface *self,
                             const gfloat    *holes,
                             guint            n_holes)
{
    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    g_return_if_fail (holes != NULL || n_holes == 0);
    self->n_holes = MIN (n_holes, LRG_WATER_SURFACE_MAX_HOLES);
    if (self->n_holes > 0)
        memcpy (self->holes, holes, self->n_holes * 5 * sizeof (gfloat));
}

static Moving *
moving_new (void)
{
    Moving *m = g_new0 (Moving, 1);

    m->positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
    m->slopes = g_array_new (FALSE, FALSE, sizeof (gfloat));
    m->colors = g_array_new (FALSE, FALSE, 1);
    m->indices = g_array_new (FALSE, FALSE, sizeof (gushort));
    return m;
}

/* What a part of the moving mesh holds in the end. */
static void
moving_trim (Moving  *m,
             guint32  vertices,
             gsize    indices)
{
    g_array_set_size (m->positions, vertices * 3);
    g_array_set_size (m->slopes, vertices * 2);
    g_array_set_size (m->colors, vertices * 4);
    g_array_set_size (m->indices, (guint)indices);
}

void
lrg_water_surface_set_moving_mesh (LrgWaterSurface *self,
                                   const gfloat    *positions,
                                   gsize            n_floats,
                                   const gfloat    *slopes,
                                   const gfloat    *foam,
                                   const guint32   *indices,
                                   gsize            n_indices)
{
    g_autofree guint32 *where = NULL;
    Moving *m = NULL;
    guint part = 0;
    guint32 base = 0;     /* 1 + what a vertex's entry is above in this part */
    guint32 used = 0;     /* vertices and indices of this part so far */
    gsize drawn = 0;
    gfloat *to_position = NULL;
    gfloat *to_slope = NULL;
    guint8 *to_color = NULL;
    gushort *to_index = NULL;
    gsize n;
    gsize t;
    guint k;

    g_return_if_fail (LRG_IS_WATER_SURFACE (self));
    n = positions != NULL ? n_floats / 3 : 0;
    if (n == 0 || indices == NULL || n_indices < 3)
    {
        g_ptr_array_set_size (self->moving, 0);
        return;
    }
    where = g_new0 (guint32, n);
    for (t = 0; t + 2 < n_indices; t += 3)
    {
        if (indices[t] >= n || indices[t + 1] >= n || indices[t + 2] >= n)
            continue;
        if (m == NULL || used + 3 > 65535)
        {
            const guint most = (guint)MIN (n, 65535);

            if (m != NULL)
            {
                base += used;
                moving_trim (m, used, drawn);
            }
            if (part == self->moving->len)
                g_ptr_array_add (self->moving, moving_new ());
            m = g_ptr_array_index (self->moving, part++);
            /* room for all there can be, given back at the end: this runs for a
             * quarter of a million vertices a frame */
            g_array_set_size (m->positions, most * 3);
            g_array_set_size (m->slopes, most * 2);
            g_array_set_size (m->colors, most * 4);
            g_array_set_size (m->indices, (guint)MIN (n_indices - t, G_MAXUINT / 4));
            to_position = (gfloat *)(gpointer)m->positions->data;
            to_slope = (gfloat *)(gpointer)m->slopes->data;
            to_color = (guint8 *)m->colors->data;
            to_index = (gushort *)(gpointer)m->indices->data;
            used = 0;
            drawn = 0;
            for (k = 0; k < 3; k++)
            {
                m->min[k] = G_MAXFLOAT;
                m->max[k] = -G_MAXFLOAT;
            }
            m->dirty = TRUE;
            m->tops = 0;
        }
        for (k = 0; k < 3; k++)
        {
            guint32 v = indices[t + k];

            if (where[v] <= base)
            {
                const gfloat *p = &positions[(gsize)v * 3];
                guint8 *color = &to_color[used * 4];
                guint a;

                to_slope[used * 2] = slopes != NULL ? slopes[(gsize)v * 2] : 0.0f;
                to_slope[used * 2 + 1] = slopes != NULL ? slopes[(gsize)v * 2 + 1] : 0.0f;
                color[0] = foam != NULL ? (guint8)(CLAMP (foam[v], 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
                color[1] = 0;
                color[2] = 0;
                color[3] = 255;
                for (a = 0; a < 3; a++)
                {
                    to_position[used * 3 + a] = p[a];
                    m->min[a] = MIN (m->min[a], p[a]);
                    m->max[a] = MAX (m->max[a], p[a]);
                }
                where[v] = base + ++used;
            }
            to_index[drawn++] = (gushort)(where[v] - base - 1);
        }
        if (t < self->loose)
            m->tops = drawn;
    }
    if (m != NULL)
        moving_trim (m, used, drawn);
    g_ptr_array_set_size (self->moving, (gint)part);
    self->loose = G_MAXSIZE;
}

void
_lrg_water_surface_set_loose (LrgWaterSurface *self,
                              gsize            first)
{
    self->loose = first;
}

void
_lrg_water_surface_set_under (LrgWaterSurface *self,
                              gboolean         under)
{
    self->under = under;
}
