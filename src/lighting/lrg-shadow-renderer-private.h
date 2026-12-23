/* lrg-shadow-renderer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal glue between LrgShadowRenderer and LrgLightSet's shader. Not
 * installed, not scanned for introspection. LRG_SHADOW_GLSL is the
 * lookup side of the passes LrgShadowRenderer renders: the cascades of
 * the directional light (gl_FragCoord.z of the light's orthographic
 * view) in one atlas, the six faces of each shadowed point light
 * (distance / radius) in another.
 */

#pragma once

#include <glib-object.h>
#include <raylib.h>
#include "lighting/lrg-shadow-renderer.h"

G_BEGIN_DECLS

/*
 * LRG_SHADOW_GLSL:
 *
 * GLSL 330 shadow uniforms plus
 * - float lrg_sun_shadow (vec3 p, vec3 n): 1 lit .. 0 hidden from the
 *   directional light, at draw-space @p with unit normal @n (normal
 *   offset against acne), 1 outside every cascade;
 * - float lrg_point_shadow (int slot, vec3 p, vec3 n): the same for the
 *   point light in shadow slot @slot (-1: always 1);
 * - float lrg_spot_shadow (int slot, vec3 p, vec3 n): the same for the
 *   spot light in spot shadow slot @slot (-1: always 1), a perspective
 *   map in the spot atlas (distance / radius, as the cube faces);
 * - lrg_sun_shadow_f / lrg_point_shadow_f / lrg_spot_shadow_f: the same
 *   with an explicit filter radius (the volumetric air marches with 0,
 *   one tap).
 * All are already mixed toward 1 by shadowStrength.  shadowParams.z is
 * the renderer's depth bias in world units; a cascade multiplies it by
 * shadowCascadeInfo[i].y, its depth per world unit.  pointShadowBias[k]
 * and spotShadowInfo[k].x are per-light depth biases in world units
 * (<= 0: the renderer's shadowParams.z).
 */
#define LRG_SHADOW_GLSL \
    "uniform int shadowCascades;\n" \
    "uniform mat4 shadowMatrix[4];\n" \
    "uniform vec4 shadowTile[4];\n" \
    "uniform vec4 shadowCascadeInfo[4];\n" \
    "uniform vec4 shadowParams;\n" \
    "uniform int shadowFilter;\n" \
    "uniform float shadowStrength;\n" \
    "uniform sampler2D sunShadowMap;\n" \
    "uniform int pointShadowCount;\n" \
    "uniform vec4 pointShadowLight[8];\n" \
    "uniform vec4 pointShadowParams;\n" \
    "uniform sampler2D pointShadowMap;\n" \
    "uniform float pointShadowBias[8];\n" \
    "uniform int spotShadowCount;\n" \
    "uniform mat4 spotShadowMatrix[4];\n" \
    "uniform vec4 spotShadowLight[4];\n" \
    "uniform vec4 spotShadowInfo[4];\n" \
    "uniform vec4 spotShadowParams;\n" \
    "uniform sampler2D spotShadowMap;\n" \
    "float lrg_sun_shadow_f(vec3 p, vec3 n, int filt) {\n" \
    "    if (shadowCascades <= 0) return 1.0;\n" \
    "    for (int i = 0; i < 4; i++) {\n" \
    "        if (i >= shadowCascades) break;\n" \
    "        vec3 q = p + n * (shadowCascadeInfo[i].x * shadowParams.w);\n" \
    "        vec4 c = shadowMatrix[i] * vec4(q, 1.0);\n" \
    "        vec3 s = c.xyz / c.w * 0.5 + 0.5;\n" \
    "        float m = (float(filt) + 1.0) * shadowCascadeInfo[i].z;\n" \
    "        if (s.x < m || s.y < m || s.x > 1.0 - m || s.y > 1.0 - m || s.z > 1.0) continue;\n" \
    "        vec2 uv = shadowTile[i].xy + s.xy * shadowTile[i].zw;\n" \
    "        float z = s.z - shadowParams.z * shadowCascadeInfo[i].y;\n" \
    "        float lit = 0.0;\n" \
    "        float taps = 0.0;\n" \
    "        int r = clamp(filt, 0, 2);\n" \
    "        for (int y = -r; y <= r; y++) {\n" \
    "            for (int x = -r; x <= r; x++) {\n" \
    "                float d = texture(sunShadowMap, uv + vec2(float(x), float(y)) * shadowParams.xy).r;\n" \
    "                lit += z <= d ? 1.0 : 0.0;\n" \
    "                taps += 1.0;\n" \
    "            }\n" \
    "        }\n" \
    "        return mix(1.0, lit / taps, shadowStrength);\n" \
    "    }\n" \
    "    return 1.0;\n" \
    "}\n" \
    "float lrg_point_shadow_f(int slot, vec3 p, vec3 n, int filt) {\n" \
    "    if (slot < 0 || slot >= pointShadowCount) return 1.0;\n" \
    "    vec4 l = pointShadowLight[slot];\n" \
    "    vec3 d0 = p - l.xyz;\n" \
    "    float dist0 = length(d0);\n" \
    "    if (dist0 >= l.w) return 1.0;\n" \
    "    float texel = 2.0 * dist0 / pointShadowParams.x;\n" \
    "    vec3 d = d0 + n * (texel * pointShadowParams.w);\n" \
    "    vec3 a = abs(d);\n" \
    "    int face;\n" \
    "    vec3 F;\n" \
    "    vec3 U = vec3(0.0, 1.0, 0.0);\n" \
    "    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0.0 ? 0 : 1; F = vec3(sign(d.x), 0.0, 0.0); }\n" \
    "    else if (a.y >= a.z) { face = d.y > 0.0 ? 2 : 3; F = vec3(0.0, sign(d.y), 0.0); U = vec3(0.0, 0.0, 1.0); }\n" \
    "    else { face = d.z > 0.0 ? 4 : 5; F = vec3(0.0, 0.0, sign(d.z)); }\n" \
    "    vec3 vz = -F;\n" \
    "    vec3 vx = normalize(cross(U, vz));\n" \
    "    vec3 vy = cross(vz, vx);\n" \
    "    float fd = dot(d, F);\n" \
    "    vec2 ndc = vec2(dot(d, vx), dot(d, vy)) / fd;\n" \
    "    vec2 st = ndc * 0.5 + 0.5;\n" \
    "    float res = pointShadowParams.x;\n" \
    "    vec2 tile = vec2(float(face - (face / 3) * 3), float(slot * 2 + face / 3)) * res;\n" \
    "    float bias = pointShadowBias[slot] > 0.0 ? pointShadowBias[slot] : shadowParams.z;\n" \
    "    float z = (length(d) - bias) / l.w;\n" \
    "    float lit = 0.0;\n" \
    "    float taps = 0.0;\n" \
    "    int r = clamp(filt, 0, 2);\n" \
    "    for (int y = -r; y <= r; y++) {\n" \
    "        for (int x = -r; x <= r; x++) {\n" \
    "            vec2 px = clamp(st * res + vec2(float(x), float(y)), vec2(0.5), vec2(res - 0.5));\n" \
    "            vec2 uv = (tile + px) / pointShadowParams.yz;\n" \
    "            float stored = texture(pointShadowMap, uv).r;\n" \
    "            lit += z <= stored ? 1.0 : 0.0;\n" \
    "            taps += 1.0;\n" \
    "        }\n" \
    "    }\n" \
    "    return mix(1.0, lit / taps, shadowStrength);\n" \
    "}\n" \
    "float lrg_spot_shadow_f(int slot, vec3 p, vec3 n, int filt) {\n" \
    "    if (slot < 0 || slot >= spotShadowCount) return 1.0;\n" \
    "    vec4 l = spotShadowLight[slot];\n" \
    "    float dist0 = length(p - l.xyz);\n" \
    "    if (dist0 >= l.w) return 1.0;\n" \
    "    float res = spotShadowParams.x;\n" \
    "    float texel = 2.0 * dist0 * spotShadowInfo[slot].y / res;\n" \
    "    vec3 q = p + n * (texel * spotShadowParams.w);\n" \
    "    vec4 c = spotShadowMatrix[slot] * vec4(q, 1.0);\n" \
    "    if (c.w <= 1e-5) return 1.0;\n" \
    "    vec2 st = c.xy / c.w * 0.5 + 0.5;\n" \
    "    if (st.x < 0.0 || st.y < 0.0 || st.x > 1.0 || st.y > 1.0) return 1.0;\n" \
    "    float bias = spotShadowInfo[slot].x > 0.0 ? spotShadowInfo[slot].x : shadowParams.z;\n" \
    "    float z = (length(q - l.xyz) - bias) / l.w;\n" \
    "    vec2 tile = vec2(float(slot) * res, 0.0);\n" \
    "    float lit = 0.0;\n" \
    "    float taps = 0.0;\n" \
    "    int r = clamp(filt, 0, 2);\n" \
    "    for (int y = -r; y <= r; y++) {\n" \
    "        for (int x = -r; x <= r; x++) {\n" \
    "            vec2 px = clamp(st * res + vec2(float(x), float(y)), vec2(0.5), vec2(res - 0.5));\n" \
    "            vec2 uv = (tile + px) / spotShadowParams.yz;\n" \
    "            lit += z <= texture(spotShadowMap, uv).r ? 1.0 : 0.0;\n" \
    "            taps += 1.0;\n" \
    "        }\n" \
    "    }\n" \
    "    return mix(1.0, lit / taps, shadowStrength);\n" \
    "}\n" \
    "float lrg_sun_shadow(vec3 p, vec3 n) { return lrg_sun_shadow_f(p, n, shadowFilter); }\n" \
    "float lrg_spot_shadow(int slot, vec3 p, vec3 n) { return lrg_spot_shadow_f(slot, p, n, shadowFilter); }\n" \
    "float lrg_point_shadow(int slot, vec3 p, vec3 n) { return lrg_point_shadow_f(slot, p, n, shadowFilter); }\n"

/*
 * LRG_SHADOW_SOFT_GLSL:
 *
 * For fragment shaders, after LRG_SHADOW_GLSL.  shadowSoft = (tangent of
 * half the angle the sun is seen under, 0 for plain filtering; widest
 * penumbra in world units; taps; frame number for the noise).
 *
 * - float lrg_sun_shade (p, n): lrg_sun_shadow(), or with shadowSoft.x > 0
 *   a shadow that is sharp where the caster touches the ground and widens
 *   with its distance: the mean distance of what hides the point is
 *   measured over the disc it can lie in, then a disc as wide as the sun's penumbra there
 *   is filtered.  Every tap is compared with the plane through @p with
 *   normal @n, so wide discs do not shade the surface itself;
 * - float lrg_sun_thickness (p, around): how far sunlight travelled through
 *   the caster to reach @p, in world units, the mean over a disc of radius
 *   @around; -1 without a shadow map there.
 */
#define LRG_SHADOW_SOFT_GLSL \
    "uniform vec4 shadowSoft;\n" \
    "bool lrg_sun_cascade(vec3 p, vec3 n, float rim, out int which, out vec3 s) {\n" \
    "    which = 0;\n" \
    "    s = vec3(0.0);\n" \
    "    for (int i = 0; i < 4; i++) {\n" \
    "        if (i >= shadowCascades) break;\n" \
    "        vec4 c = shadowMatrix[i] * vec4(p + n * (shadowCascadeInfo[i].x * shadowParams.w), 1.0);\n" \
    "        s = c.xyz / c.w * 0.5 + 0.5;\n" \
    "        float m = rim / (shadowCascadeInfo[i].x / shadowCascadeInfo[i].z) + shadowCascadeInfo[i].z;\n" \
    "        if (s.x < m || s.y < m || s.x > 1.0 - m || s.y > 1.0 - m || s.z > 1.0) continue;\n" \
    "        which = i;\n" \
    "        return true;\n" \
    "    }\n" \
    "    return false;\n" \
    "}\n" \
    "vec2 lrg_sun_disc(int i, float n, float turn) {\n" \
    "    float a = 2.39996323 * float(i) + 6.28318531 * turn;\n" \
    "    return vec2(cos(a), sin(a)) * sqrt((float(i) + 0.5) / n);\n" \
    "}\n" \
    "float lrg_sun_shadow_soft(vec3 p, vec3 n) {\n" \
    "    int i;\n" \
    "    vec3 s;\n" \
    "    if (!lrg_sun_cascade(p, n, shadowSoft.y, i, s) && !lrg_sun_cascade(p, n, 0.0, i, s)) return 1.0;\n" \
    "    mat4 M = shadowMatrix[i];\n" \
    "    vec3 ax = normalize(vec3(M[0][0], M[1][0], M[2][0]));\n" \
    "    vec3 ay = normalize(vec3(M[0][1], M[1][1], M[2][1]));\n" \
    "    vec3 az = normalize(vec3(M[0][2], M[1][2], M[2][2]));\n" \
    "    float nz = min(dot(n, az), -0.15);\n" \
    "    vec2 slope = -vec2(dot(n, ax), dot(n, ay)) / nz * shadowCascadeInfo[i].y;\n" \
    "    float across = shadowCascadeInfo[i].z / shadowCascadeInfo[i].x;\n" \
    "    float z = s.z - shadowParams.z * shadowCascadeInfo[i].y;\n" \
    "    vec2 q = gl_FragCoord.xy + 5.588238 * shadowSoft.w;\n" \
    "    float turn = fract(52.9829189 * fract(dot(q, vec2(0.06711056, 0.00583715))));\n" \
    "    vec4 tile = shadowTile[i];\n" \
    "    vec2 rim = vec2(shadowCascadeInfo[i].z);\n" \
    "    float wide = max(min(shadowSoft.y, shadowSoft.x * 60.0), shadowCascadeInfo[i].x * 2.0);\n" \
    "    float blockers = 0.0;\n" \
    "    float gap = 0.0;\n" \
    "    int taps = int(shadowSoft.z + 0.5);\n" \
    "    for (int k = 0; k < 64; k++) {\n" \
    "        if (k >= taps) break;\n" \
    "        vec2 o = lrg_sun_disc(k, float(taps), turn);\n" \
    "        o *= dot(o, o) * wide;\n" \
    "        float d = textureLod(sunShadowMap, tile.xy + clamp(s.xy + o * across, rim, 1.0 - rim) * tile.zw, 0.0).r;\n" \
    "        float over = z + dot(o, slope) - d;\n" \
    "        if (over > 0.0 && length(o) <= over / shadowCascadeInfo[i].y * shadowSoft.x + 1.5 * shadowCascadeInfo[i].x) {\n" \
    "            blockers += 1.0;\n" \
    "            gap += over;\n" \
    "        }\n" \
    "    }\n" \
    "    if (blockers < 0.5) return 1.0;\n" \
    "    float r = gap / blockers / shadowCascadeInfo[i].y * shadowSoft.x;\n" \
    "    r = clamp(r, shadowCascadeInfo[i].x * 1.5, wide);\n" \
    "    float lit = 0.0;\n" \
    "    for (int k = 0; k < 64; k++) {\n" \
    "        if (k >= taps) break;\n" \
    "        vec2 o = lrg_sun_disc(k, float(taps), turn) * r;\n" \
    "        float d = textureLod(sunShadowMap, tile.xy + clamp(s.xy + o * across, rim, 1.0 - rim) * tile.zw, 0.0).r;\n" \
    "        lit += z + dot(o, slope) <= d ? 1.0 : 0.0;\n" \
    "    }\n" \
    "    return mix(1.0, lit / float(taps), shadowStrength);\n" \
    "}\n" \
    "float lrg_sun_shade(vec3 p, vec3 n) {\n" \
    "    if (shadowSoft.x > 0.0 && shadowCascades > 0) return lrg_sun_shadow_soft(p, n);\n" \
    "    return lrg_sun_shadow(p, n);\n" \
    "}\n" \
    "float lrg_sun_thickness(vec3 p, float around) {\n" \
    "    int i;\n" \
    "    vec3 s;\n" \
    "    if (shadowCascades <= 0 || !lrg_sun_cascade(p, vec3(0.0), around, i, s)) return -1.0;\n" \
    "    float r = max(around, 1.5 * shadowCascadeInfo[i].x) * shadowCascadeInfo[i].z / shadowCascadeInfo[i].x;\n" \
    "    vec2 q = gl_FragCoord.xy + 5.588238 * shadowSoft.w;\n" \
    "    float turn = fract(52.9829189 * fract(dot(q, vec2(0.06711056, 0.00583715))));\n" \
    "    float z = s.z - shadowParams.z * shadowCascadeInfo[i].y;\n" \
    "    float sum = 0.0;\n" \
    "    for (int k = 0; k < 12; k++) {\n" \
    "        vec2 o = lrg_sun_disc(k, 12.0, turn) * r;\n" \
    "        float d = textureLod(sunShadowMap, shadowTile[i].xy + (s.xy + o) * shadowTile[i].zw, 0.0).r;\n" \
    "        sum += max(z - d, 0.0);\n" \
    "    }\n" \
    "    return sum / 12.0 / shadowCascadeInfo[i].y;\n" \
    "}\n"

/*
 * LrgShadowLocations:
 * Uniform locations of LRG_SHADOW_GLSL in one shader (-1 when the
 * compiler dropped an unused uniform).
 */
typedef struct
{
    gint cascades;
    gint matrices;
    gint tiles;
    gint cascade_info;
    gint params;
    gint filter;
    gint strength;
    gint sun_map;
    gint point_count;
    gint point_lights;
    gint point_params;
    gint point_map;
    gint point_bias;
    gint spot_count;
    gint spot_matrices;
    gint spot_lights;
    gint spot_info;
    gint spot_params;
    gint spot_map;
    gint soft;
} LrgShadowLocations;

/*
 * lrg_shadow_locations:
 * Looks up the LRG_SHADOW_GLSL uniforms of @shader and points its
 * samplers at LRG_SHADOW_SUN_UNIT, LRG_SHADOW_POINT_UNIT and
 * LRG_SHADOW_SPOT_UNIT.
 */
G_GNUC_INTERNAL
void
lrg_shadow_locations (Shader              shader,
                      LrgShadowLocations *out_locs);

/*
 * lrg_shadow_renderer_upload:
 * Uploads @self's shadows to @shader and binds its atlases; with @self
 * NULL or not ready, uploads "no shadows" (zero cascades, points and
 * spots).
 * @shader must be the active rlgl shader or SetShaderValue()'s target.
 */
G_GNUC_INTERNAL
void
lrg_shadow_renderer_upload (LrgShadowRenderer        *self,
                            Shader                    shader,
                            const LrgShadowLocations *locs);

/*
 * lrg_shadow_renderer_set_noise_frame_private:
 * Turns the taps of the soft shadows differently every frame, for a
 * renderer that averages frames (temporal antialiasing); 0 keeps them.
 */
G_GNUC_INTERNAL
void
lrg_shadow_renderer_set_noise_frame_private (LrgShadowRenderer *self,
                                             guint              frame);

/*
 * lrg_shadow_renderer_set_far_interval_private:
 * Draws the third and further cascades of the sun only every @frames
 * frames, in turns: they cover a little more, and are drawn at once when
 * the view leaves what they cover.  0 and 1: every frame.
 */
G_GNUC_INTERNAL
void
lrg_shadow_renderer_set_far_interval_private (LrgShadowRenderer *self,
                                              guint              frames);

/* Whether @pass of the last update keeps the tile of an earlier frame. */
G_GNUC_INTERNAL
gboolean
lrg_shadow_renderer_is_held_private (LrgShadowRenderer *self,
                                     guint              pass);

G_END_DECLS
