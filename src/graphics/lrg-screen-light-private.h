/* lrg-screen-light-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two additions to the lit shader, both off (and then without effect on a
 * single pixel) unless asked for:
 *
 * LRG_LAYERS_GLSL: the material layers #LrgPathTracer knows (clear coat,
 * sheen, another index of refraction) plus anisotropic highlights and
 * scattering inside thick bodies, and the specular antialiasing.  The
 * light set switches them (`lrgShading`), the material says which it has
 * (`lrgLayers`, LRG_MATERIAL_LAYER_*).
 *
 * LRG_SCREEN_GLSL: light found on the screen: indirect light and ambient
 * visibility, contact shadows (both textures made before the colour
 * passes) and reflections (rays marched here, where the shading normal and
 * the roughness are known).  #LrgWorld3DRenderer fills an #LrgScreenLight
 * and gives it to its light set.
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include <glib-object.h>
#include "lrg-light-set.h"

G_BEGIN_DECLS

/* bits of `lrgLayers` */
#define LRG_MATERIAL_LAYER_COAT       (1)
#define LRG_MATERIAL_LAYER_SHEEN      (2)
#define LRG_MATERIAL_LAYER_ANISOTROPY (4)
#define LRG_MATERIAL_LAYER_SUBSURFACE (8)
#define LRG_MATERIAL_LAYER_IOR        (16)
#define LRG_MATERIAL_LAYER_HAIR       (32)

/* bits of `lrgScreenOn` */
#define LRG_SCREEN_LIGHT_INDIRECT     (1)
#define LRG_SCREEN_LIGHT_REFLECTIONS  (2)
#define LRG_SCREEN_LIGHT_CONTACT      (4)
#define LRG_SCREEN_LIGHT_RAYS         (8)   /* color_texture holds finished reflections */

/*
 * LRG_LAYERS_GLSL:
 *
 * lrgCoat = (strength, roughness, sheen roughness, F0 of the base);
 * lrgSheen = (display colour, strength); lrgAniso = (amount, cos and sin of
 * its rotation, subsurface radius); lrgSubsurface = (colour, strength).
 *
 * - int lrg_layers (): the material's layers, 0 while layered shading is off;
 * - void lrg_layers_tangent (p, uv, n): sets the direction the highlight is
 *   stretched along;
 * - vec3 lrg_layers_direct (...): one light; @sh is its shadow, @thick how
 *   far it travels through the body in world units (negative: unknown);
 * - float lrg_layers_roughness (n, rough): Tokuyoshi and Kaplanyan's
 *   roughness for normals that change within a pixel.
 *
 * The coat takes the mesh normal, like the path tracer's.
 */
#define LRG_LAYERS_GLSL \
	"uniform int lrgShading;\n" \
	"uniform int lrgLayers;\n" \
	"uniform vec4 lrgCoat;\n" \
	"uniform vec4 lrgSheen;\n" \
	"uniform vec4 lrgAniso;\n" \
	"uniform vec4 lrgSubsurface;\n" \
	"vec3 gLrgTangent = vec3(1.0, 0.0, 0.0);\n" \
	"int lrg_layers() { return (lrgShading & 1) != 0 ? lrgLayers : 0; }\n" \
	"vec2 lrg_layers_brdf(float nv, float rough) {\n" \
	"    vec4 r = rough * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);\n" \
	"    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;\n" \
	"    return vec2(a004 * -1.04 + r.z, a004 * 1.04 + r.w);\n" \
	"}\n" \
	"vec3 lrg_layers_f0(vec3 albedo, float metal) {\n" \
	"    return mix(vec3((lrgLayers & 16) != 0 ? lrgCoat.w : 0.04), albedo, metal);\n" \
	"}\n" \
	"float lrg_layers_coat(vec3 ng, vec3 v) {\n" \
	"    if ((lrgLayers & 1) == 0) return 0.0;\n" \
	"    vec2 b = lrg_layers_brdf(max(dot(ng, v), 1e-4), lrgCoat.y);\n" \
	"    return clamp(lrgCoat.x * (0.04 * b.x + b.y), 0.0, 1.0);\n" \
	"}\n" \
	"float lrg_layers_sheen(float nv) {\n" \
	"    if ((lrgLayers & 2) == 0) return 0.0;\n" \
	"    float r = lrgCoat.z;\n" \
	"    float a = r < 0.25 ? -339.2 * r * r + 161.4 * r - 25.9 : -8.48 * r * r + 14.3 * r - 9.95;\n" \
	"    float b = r < 0.25 ? 44.0 * r * r - 23.7 * r + 3.26 : 1.97 * r * r - 3.27 * r + 0.72;\n" \
	"    return clamp(exp(a * nv + b) + (r < 0.25 ? 0.0 : 0.1 * (r - 0.25)), 0.0, 1.0);\n" \
	"}\n" \
	"vec3 lrg_layers_sheen_color() { return lrg_to_linear(lrgSheen.rgb) * lrgSheen.w; }\n" \
	"float lrg_layers_under(vec3 ng, vec3 n, vec3 v) {\n" \
	"    vec3 s = lrg_layers_sheen_color();\n" \
	"    float top = max(s.r, max(s.g, s.b)) * lrg_layers_sheen(max(dot(n, v), 1e-4));\n" \
	"    return (1.0 - lrg_layers_coat(ng, v)) * (1.0 - min(top, 1.0));\n" \
	"}\n" \
	"void lrg_layers_tangent(vec3 p, vec2 uv, vec3 n) {\n" \
	"    if ((lrg_layers() & 36) == 0) return;\n" \
	"    vec3 dp1 = dFdx(p);\n" \
	"    vec3 dp2 = dFdy(p);\n" \
	"    vec2 du1 = dFdx(uv);\n" \
	"    vec2 du2 = dFdy(uv);\n" \
	"    vec3 t = cross(dp2, n) * du1.x + cross(n, dp1) * du2.x;\n" \
	"    t -= n * dot(n, t);\n" \
	"    if (dot(t, t) < 1e-16) t = abs(n.y) < 0.9 ? cross(vec3(0.0, 1.0, 0.0), n) : cross(vec3(1.0, 0.0, 0.0), n);\n" \
	"    t = normalize(t);\n" \
	"    gLrgTangent = t * lrgAniso.y + cross(n, t) * lrgAniso.z;\n" \
	"}\n" \
	"vec3 lrg_layers_bent(vec3 n, vec3 v, float rough) {\n" \
	"    if ((lrgLayers & 4) == 0) return n;\n" \
	"    vec3 d = lrgAniso.x >= 0.0 ? normalize(cross(n, gLrgTangent)) : gLrgTangent;\n" \
	"    vec3 m = cross(cross(d, v), d);\n" \
	"    if (dot(m, m) < 1e-8) return n;\n" \
	"    return normalize(mix(n, normalize(m), abs(lrgAniso.x) * clamp(5.0 * rough, 0.0, 1.0)));\n" \
	"}\n" \
	"float lrg_layers_ggx(vec3 n, vec3 v, vec3 l, vec3 h, float rough, float aniso) {\n" \
	"    float r = clamp(rough, 0.045, 1.0);\n" \
	"    float a = r * r;\n" \
	"    float nl = max(dot(n, l), 1e-4);\n" \
	"    float nv = max(dot(n, v), 1e-4);\n" \
	"    float nh = max(dot(n, h), 0.0);\n" \
	"    if (aniso == 0.0) {\n" \
	"        float a2 = a * a;\n" \
	"        float dd = nh * nh * (a2 - 1.0) + 1.0;\n" \
	"        float V = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2));\n" \
	"        return a2 / (dd * dd) * V;\n" \
	"    }\n" \
	"    float at = max(a * (1.0 + aniso), 0.002);\n" \
	"    float ab = max(a * (1.0 - aniso), 0.002);\n" \
	"    vec3 t = gLrgTangent;\n" \
	"    vec3 b = cross(n, t);\n" \
	"    vec3 q = vec3(dot(h, t) / at, dot(h, b) / ab, nh);\n" \
	"    float d2 = dot(q, q);\n" \
	"    float V = 0.5 / (nl * length(vec3(at * dot(v, t), ab * dot(v, b), nv))\n" \
	"                     + nv * length(vec3(at * dot(l, t), ab * dot(l, b), nl)));\n" \
	"    return V / (at * ab * d2 * d2);\n" \
	"}\n" \
	"float lrg_hair_lobe(float width, float off) {\n" \
	"    return exp(-0.5 * off * off / (width * width)) / (2.5066 * width);\n" \
	"}\n" \
	"vec3 lrg_hair(vec3 v, vec3 l, vec3 color, float rough, float sh) {\n" \
	"    vec3 t = gLrgTangent;\n" \
	"    float sl = clamp(dot(t, l), -1.0, 1.0);\n" \
	"    float sv = clamp(dot(t, v), -1.0, 1.0);\n" \
	"    float vl = dot(v, l);\n" \
	"    float cd = max(cos(0.5 * abs(asin(sv) - asin(sl))), 0.05);\n" \
	"    vec3 lp = l - sl * t;\n" \
	"    vec3 vp = v - sv * t;\n" \
	"    float cp = clamp(dot(lp, vp) * inversesqrt(dot(lp, lp) * dot(vp, vp) + 1e-4), -1.0, 1.0);\n" \
	"    float ch = sqrt(clamp(0.5 + 0.5 * cp, 0.0, 1.0));\n" \
	"    float b = clamp(rough * rough, 0.02, 1.0);\n" \
	"    const float tilt = 0.035;\n" \
	"    vec3 c = clamp(color, vec3(0.001), vec3(0.999));\n" \
	"    float back = clamp(-vl, 0.0, 1.0);\n" \
	"    float sa = sin(-2.0 * tilt);\n" \
	"    float shift = 2.0 * sa * (cos(2.0 * tilt) * ch * sqrt(1.0 - sv * sv) + sa * sv);\n" \
	"    float f = 0.0465 + 0.9535 * pow(1.0 - sqrt(clamp(0.5 + 0.5 * vl, 0.0, 1.0)), 5.0);\n" \
	"    vec3 s = vec3(lrg_hair_lobe(max(b * 1.4142 * ch, 0.01), sl + sv - shift) * 0.25 * ch * f);\n" \
	"    float a = 1.0 / (1.19 / cd + 0.36 * cd);\n" \
	"    float h = clamp(ch * (1.0 + a * (0.6 - 0.8 * cp)), -1.0, 1.0);\n" \
	"    f = 0.0465 + 0.9535 * pow(1.0 - cd * sqrt(1.0 - h * h), 5.0);\n" \
	"    s += lrg_hair_lobe(0.5 * b, sl + sv + tilt) * exp(-3.65 * cp - 3.98) * (1.0 - f) * (1.0 - f) * back\n" \
	"         * pow(c, vec3(0.5 * sqrt(max(1.0 - h * h * a * a, 0.0)) / cd));\n" \
	"    f = 0.0465 + 0.9535 * pow(1.0 - 0.5 * cd, 5.0);\n" \
	"    s += lrg_hair_lobe(2.0 * b, sl + sv - 4.0 * tilt) * exp(17.0 * cp - 16.78) * (1.0 - f) * (1.0 - f) * f\n" \
	"         * pow(c, vec3(0.8 / cd));\n" \
	"    vec3 n = normalize(v - t * sv + vec3(1e-5));\n" \
	"    float soft = mix(clamp((dot(n, l) + 1.0) * 0.25, 0.0, 1.0), 1.0 - abs(sl), 0.33);\n" \
	"    float luma = max(dot(c, vec3(0.3, 0.59, 0.11)), 1e-3);\n" \
	"    s += sqrt(c) * pow(c / luma, vec3(1.0 - sh)) * (soft * 0.3183 * 0.55);\n" \
	"    return s * 3.14159;\n" \
	"}\n" \
	"vec3 lrg_layers_direct(vec3 ng, vec3 n, vec3 v, vec3 l, vec3 albedo, float metal, float rough,\n" \
	"                       vec3 rad, float sh, float thick) {\n" \
	"    if ((lrgLayers & 32) != 0) {\n" \
	"        float in_front = smoothstep(-0.55, 0.25, dot(n, l));\n" \
	"        return mix(albedo * max(dot(n, l), 0.0), lrg_hair(v, l, albedo, rough, sh) * in_front, lrgSubsurface.w) * rad * sh;\n" \
	"    }\n" \
	"    vec3 h = normalize(l + v);\n" \
	"    float vh = max(dot(v, h), 0.0);\n" \
	"    float fc = pow(max(1.0 - vh, 0.0), 5.0);\n" \
	"    float ndl = dot(n, l);\n" \
	"    float nl = max(ndl, 0.0);\n" \
	"    float nv = max(dot(n, v), 1e-4);\n" \
	"    vec3 F0 = lrg_layers_f0(albedo, metal);\n" \
	"    vec3 F = F0 + (1.0 - F0) * fc;\n" \
	"    vec3 matt = (1.0 - F) * (1.0 - metal) * albedo;\n" \
	"    vec3 col = vec3(nl * sh);\n" \
	"    if ((lrgLayers & 8) != 0) {\n" \
	"        vec3 reach = lrg_to_linear(lrgSubsurface.rgb);\n" \
	"        vec3 w = 0.5 * reach;\n" \
	"        vec3 soft = clamp((ndl + w) / ((1.0 + w) * (1.0 + w)), 0.0, 1.0);\n" \
	"        vec3 thru = thick < 0.0 ? vec3(0.0) : exp(-thick / max(lrgAniso.w * reach, vec3(1e-5)));\n" \
	"        vec3 inside = soft * max(vec3(sh * smoothstep(0.0, 0.35, ndl)), thru) + thru * (0.5 * max(-ndl, 0.0));\n" \
	"        col = mix(col, inside, lrgSubsurface.w);\n" \
	"    }\n" \
	"    vec3 res = matt * col;\n" \
	"    if (nl > 0.0) {\n" \
	"        res += F * (lrg_layers_ggx(n, v, l, h, rough, (lrgLayers & 4) != 0 ? lrgAniso.x : 0.0) * nl * sh);\n" \
	"    }\n" \
	"    res *= lrg_layers_under(ng, n, v);\n" \
	"    if ((lrgLayers & 2) != 0 && nl > 0.0) {\n" \
	"        float a = max(lrgCoat.z * lrgCoat.z, 0.005);\n" \
	"        float nh = max(dot(n, h), 0.0);\n" \
	"        float D = (2.0 + 1.0 / a) * pow(max(1.0 - nh * nh, 1e-6), 0.5 / a) * 0.5;\n" \
	"        float V = 1.0 / (4.0 * max(nl + nv - nl * nv, 1e-4));\n" \
	"        res += lrg_layers_sheen_color() * ((1.0 - lrg_layers_coat(ng, v)) * D * V * nl * sh);\n" \
	"    }\n" \
	"    float cl = dot(ng, l);\n" \
	"    if ((lrgLayers & 1) != 0 && cl > 0.0) {\n" \
	"        res += vec3(lrgCoat.x * (0.04 + 0.96 * fc) * lrg_layers_ggx(ng, v, l, h, lrgCoat.y, 0.0) * cl * sh);\n" \
	"    }\n" \
	"    return res * rad;\n" \
	"}\n" \
	"float lrg_layers_roughness(vec3 n, float rough) {\n" \
	"    if ((lrgShading & 2) == 0) return rough;\n" \
	"    vec3 du = dFdx(n);\n" \
	"    vec3 dv = dFdy(n);\n" \
	"    float k = min(0.5 * (dot(du, du) + dot(dv, dv)), 0.18);\n" \
	"    float a = rough * rough;\n" \
	"    return sqrt(sqrt(clamp(a * a + k, 0.0, 1.0)));\n" \
	"}\n"

/*
 * LRG_SCREEN_GLSL:
 *
 * lrgScreenAux = (contact visibility, linear depth) of the picture being
 * drawn, lrgScreenIndirect = (light from the surroundings on the screen,
 * ambient visibility), lrgScreenColor = the picture before (display
 * encoded, unbounded, with mipmaps).  lrgScreenView = (width, height of the
 * lit pass in pixels, height of the picture over 2 tan (fovy / 2) in
 * pixels, frame number for the noise); lrgScreenTrace = (longest ray,
 * thickness of what is hit, steps, brightest radiance); lrgScreenRough =
 * (where reflections start to fade, where they end, coarsest mip level,
 * strength).
 *
 * - vec4 lrg_screen_indirect (): rgb, visibility; (0, 0, 0, 1) when off;
 * - float lrg_screen_contact (): 1 lit .. 0 hidden;
 * - vec4 lrg_screen_reflect (p, n, v, rough): radiance and how much of it
 *   to believe, 0 where the ray leaves the screen, passes behind
 *   something or the surface is too rough: the caller mixes in its probes
 *   and environment there.  gLrgCrooked: the surface is too small and
 *   crooked for a ray to matter (a drop of water).
 *
 * With LRG_SCREEN_LIGHT_RAYS lrgScreenColor is no picture but what this very
 * surface reflects (linear, alpha its distance), found with rays before.
 *
 * Every one checks that the fragment is the surface the textures were made
 * for (a blended surface in front of it is not).
 */
#define LRG_SCREEN_GLSL \
	"uniform int lrgScreenOn;\n" \
	"bool gLrgCrooked = false;\n" \
	"uniform sampler2D lrgScreenAux;\n" \
	"uniform sampler2D lrgScreenIndirect;\n" \
	"uniform sampler2D lrgScreenColor;\n" \
	"uniform mat4 lrgScreenViewProj;\n" \
	"uniform mat4 lrgScreenPrevViewProj;\n" \
	"uniform vec4 lrgScreenView;\n" \
	"uniform vec4 lrgScreenTrace;\n" \
	"uniform vec4 lrgScreenRough;\n" \
	"bool lrg_screen_same() {\n" \
	"    vec2 uv = gl_FragCoord.xy / lrgScreenView.xy;\n" \
	"    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return false;\n" \
	"    float there = textureLod(lrgScreenAux, uv, 0.0).g;\n" \
	"    float here = 1.0 / gl_FragCoord.w;\n" \
	"    return abs(there - here) < 0.02 * here;\n" \
	"}\n" \
	"vec4 lrg_screen_indirect() {\n" \
	"    if ((lrgScreenOn & 1) == 0 || !lrg_screen_same()) return vec4(0.0, 0.0, 0.0, 1.0);\n" \
	"    return textureLod(lrgScreenIndirect, gl_FragCoord.xy / lrgScreenView.xy, 0.0);\n" \
	"}\n" \
	"float lrg_screen_contact() {\n" \
	"    if ((lrgScreenOn & 4) == 0 || !lrg_screen_same()) return 1.0;\n" \
	"    return textureLod(lrgScreenAux, gl_FragCoord.xy / lrgScreenView.xy, 0.0).r;\n" \
	"}\n" \
	"float lrg_screen_noise(float k) {\n" \
	"    vec2 q = gl_FragCoord.xy + 5.588238 * (lrgScreenView.w + k);\n" \
	"    return fract(52.9829189 * fract(dot(q, vec2(0.06711056, 0.00583715))));\n" \
	"}\n" \
	"vec4 lrg_screen_reflect(vec3 p, vec3 n, vec3 v, float rough) {\n" \
	"    if ((lrgScreenOn & 2) == 0 || gLrgCrooked || rough >= lrgScreenRough.y) return vec4(0.0);\n" \
	"    float here = 1.0 / gl_FragCoord.w;\n" \
	"    if ((lrgScreenOn & 8) != 0) {\n" \
	"        vec4 q = textureLod(lrgScreenColor, gl_FragCoord.xy / lrgScreenView.xy, 0.0);\n" \
	"        if (abs(q.a - here) > 0.02 * here) return vec4(0.0);\n" \
	"        return vec4(q.rgb, (1.0 - smoothstep(lrgScreenRough.x, lrgScreenRough.y, rough)) * lrgScreenRough.w);\n" \
	"    }\n" \
	"    if (here > textureLod(lrgScreenAux, gl_FragCoord.xy / lrgScreenView.xy, 0.0).g * 1.02) return vec4(0.0);\n" \
	"    vec3 r = reflect(-v, n);\n" \
	"    float len = lrgScreenTrace.x;\n" \
	"    vec4 a = lrgScreenViewProj * vec4(p + n * (0.004 * here), 1.0);\n" \
	"    vec4 b = lrgScreenViewProj * vec4(p + r * len, 1.0);\n" \
	"    float low = 0.05 * a.w;\n" \
	"    if (b.w < low) {\n" \
	"        float cut = (a.w - low) / (a.w - b.w);\n" \
	"        b = mix(a, b, cut);\n" \
	"        len *= cut;\n" \
	"    }\n" \
	"    vec3 A = vec3(a.xy / a.w * 0.5 + 0.5, 1.0 / a.w);\n" \
	"    vec3 B = vec3(b.xy / b.w * 0.5 + 0.5, 1.0 / b.w);\n" \
	"    vec3 d = B - A;\n" \
	"    float px = max(abs(d.x) * lrgScreenView.x, abs(d.y) * lrgScreenView.y);\n" \
	"    if (px < 1.0) return vec4(0.0);\n" \
	"    float end = 1.0;\n" \
	"    if (d.x > 0.0) end = min(end, (1.0 - A.x) / d.x); else if (d.x < 0.0) end = min(end, -A.x / d.x);\n" \
	"    if (d.y > 0.0) end = min(end, (1.0 - A.y) / d.y); else if (d.y < 0.0) end = min(end, -A.y / d.y);\n" \
	"    float steps = min(lrgScreenTrace.z, ceil(px * end));\n" \
	"    float grain = lrg_screen_noise(0.0);\n" \
	"    float before = 0.0;\n" \
	"    float zb = a.w;\n" \
	"    float hit = -1.0;\n" \
	"    for (int i = 0; i < 128; i++) {\n" \
	"        if (float(i) >= steps) break;\n" \
	"        float f = (float(i) + 0.25 + 0.75 * grain) / steps;\n" \
	"        float t = end * f * mix(1.0, f, 0.5);\n" \
	"        vec3 s = A + d * t;\n" \
	"        float z = 1.0 / s.z;\n" \
	"        float gap = z - textureLod(lrgScreenAux, s.xy, 0.0).g;\n" \
	"        if (gap > 0.002 * z && gap < lrgScreenTrace.y * max(z * 0.1, 1.0) + abs(z - zb)) { hit = t; break; }\n" \
	"        before = t;\n" \
	"        zb = z;\n" \
	"    }\n" \
	"    if (hit < 0.0) return vec4(0.0);\n" \
	"    for (int i = 0; i < 6; i++) {\n" \
	"        float m = 0.5 * (before + hit);\n" \
	"        vec3 s = A + d * m;\n" \
	"        if (1.0 / s.z > textureLod(lrgScreenAux, s.xy, 0.0).g) hit = m; else before = m;\n" \
	"    }\n" \
	"    vec3 s = A + d * hit;\n" \
	"    float z = 1.0 / s.z;\n" \
	"    float there = textureLod(lrgScreenAux, s.xy, 0.0).g;\n" \
	"    if (abs(z - there) > lrgScreenTrace.y * max(z * 0.1, 1.0)) return vec4(0.0);\n" \
	"    float along = clamp(hit * z / b.w, 0.0, 1.0);\n" \
	"    vec3 at = p + r * (len * along);\n" \
	"    vec4 q = lrgScreenPrevViewProj * vec4(at, 1.0);\n" \
	"    if (q.w <= 0.0) return vec4(0.0);\n" \
	"    vec2 uv = q.xy / q.w * 0.5 + 0.5;\n" \
	"    vec2 rim = min(uv, 1.0 - uv);\n" \
	"    float trust = clamp(min(rim.x, rim.y) * 12.0, 0.0, 1.0);\n" \
	"    trust *= 1.0 - smoothstep(0.7, 1.0, along);\n" \
	"    trust *= 1.0 - smoothstep(lrgScreenRough.x, lrgScreenRough.y, rough);\n" \
	"    if (trust <= 0.0) return vec4(0.0);\n" \
	"    float spread = rough * rough * len * along / z * lrgScreenView.z;\n" \
	"    float lod = clamp(log2(max(spread, 1.0)), 0.0, lrgScreenRough.z);\n" \
	"    vec3 c = lrg_to_linear(textureLod(lrgScreenColor, uv, lod).rgb);\n" \
	"    float top = max(c.r, max(c.g, c.b));\n" \
	"    if (top > lrgScreenTrace.w) c *= lrgScreenTrace.w / top;\n" \
	"    return vec4(c, trust * lrgScreenRough.w);\n" \
	"}\n" \
	"vec3 lrg_screen_specular(vec3 other, vec3 p, vec3 n, vec3 v, float rough) {\n" \
	"    vec4 s = lrg_screen_reflect(p, n, v, rough);\n" \
	"    return mix(other, s.rgb, s.a);\n" \
	"}\n"

/* What the lit shader reads from the screen this frame.  A texture of 0
 * switches its part off. */
typedef struct
{
	guint  aux_texture;
	guint  indirect_texture;
	guint  color_texture;        /* the picture before, for the reflections; or with _RAYS those */
	guint  parts;                /* LRG_SCREEN_LIGHT_* */
	gfloat view_proj[16];        /* column-major, as rendered (jitter included) */
	gfloat prev_view_proj[16];
	gfloat view[4];
	gfloat trace[4];
	gfloat rough[4];
} LrgScreenLight;

/*
 * lrg_light_set_set_screen_private:
 * Hands @screen (borrowed until replaced; %NULL for none) to the light
 * set's programs from the next lrg_light_set_apply() on.
 */
G_GNUC_INTERNAL
void lrg_light_set_set_screen_private (LrgLightSet          *self,
                                       const LrgScreenLight *screen);

/* The hook binder, see lrg_ssao_bind_private(). */
G_GNUC_INTERNAL
void lrg_screen_light_bind_private (const LrgScreenLight *screen,
                                    guint                 shader_id,
                                    gint                 *texture_unit);

G_END_DECLS
