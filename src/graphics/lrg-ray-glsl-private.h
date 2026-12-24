/* lrg-ray-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LRG_RAY_GLSL: rays through an #LrgRayScene, for any fragment shader in the
 * subset GLSL 3.30 and GLSL ES 3.00 share.  Include it once, let
 * _lrg_ray_scene_bind() set its uniforms, and
 *
 * - bool lrg_ray_ready (): whether there is a scene;
 * - bool lrg_ray_trace (o, d, longest, once, out LrgRayHit h): the nearest hit
 *   along unit direction @d; @once: stop at the first one (shadows);
 * - LrgRaySurface lrg_ray_surface (o, d, h, cone): what was hit; @cone is how
 *   wide the ray is per unit of distance, for the texture's level.
 *
 * With the lit shader library (lrg_light_set_get_glsl_library()) before it,
 * LRG_RAY_LIGHT_GLSL adds
 *
 * - vec3 lrg_ray_sky (d, rough): what a ray that hits nothing sees;
 * - vec3 lrg_ray_light (s, v, sun, shine): linear light from a surface toward
 *   @v; @sun: how much of the sun reaches it, @shine: whether to add the
 *   surroundings it mirrors;
 * - vec3 lrg_ray_look (o, d, longest, cone): all of it in one call, with a
 *   shadow ray: the colour seen along a ray.  Glass asks for its reflection
 *   and for what is behind it like this.
 *
 * The numbers are laid out by lrg-ray-scene.c.
 *
 * Internal; not installed, not scanned.
 */

#pragma once

G_BEGIN_DECLS

#define LRG_RAY_GEOMETRY_WIDTH (2048)
#define LRG_RAY_FRAME_WIDTH    (1024)
#define LRG_RAY_THING_TEXELS   (12)
#define LRG_RAY_STACK          (32)

#define LRG_RAY_GLSL \
	"uniform highp sampler2D lrgRayGeometry;\n" \
	"uniform highp sampler2D lrgRayFrame;\n" \
	"uniform highp sampler2DArray lrgRayTextures;\n" \
	"uniform vec4 lrgRayScene;\n"      /* first texel of the things, their number, -, texels of a layer */ \
	"struct LrgRayHit { float t; int thing; int triangle; vec2 at; };\n" \
	"struct LrgRaySurface { vec3 p; vec3 n; vec3 ng; vec3 albedo; float rough; float metal; float coat; float coatRough;\n" \
	"                       vec3 emission; vec3 before; float slack; };\n" \
	"vec4 lrg_ray_g(int i) { return texelFetch(lrgRayGeometry, ivec2(i & 2047, i >> 11), 0); }\n" \
	"vec4 lrg_ray_f(int i) { return texelFetch(lrgRayFrame, ivec2(i & 1023, i >> 10), 0); }\n" \
	"bool lrg_ray_ready() { return lrgRayScene.y > 0.0; }\n" \
	"vec3 lrg_ray_normal(float code) {\n" \
	"    float x = floor(code / 4096.0);\n" \
	"    vec2 e = vec2(x, code - x * 4096.0) / 4095.0 * 2.0 - 1.0;\n" \
	"    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));\n" \
	"    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);\n" \
	"    return normalize(n);\n" \
	"}\n" \
	"vec3 lrg_ray_color(float code) {\n" \
	"    float r = floor(code / 65536.0);\n" \
	"    float g = floor((code - r * 65536.0) / 256.0);\n" \
	"    return vec3(r, g, code - r * 65536.0 - g * 256.0) / 255.0;\n" \
	"}\n" \
	"bool lrg_ray_hole(int thing, int tri, vec2 at) {\n" \
	"    int base = int(lrgRayScene.x) + thing * 12;\n" \
	"    int a = int(lrg_ray_f(base + 9).w) + tri * 3;\n" \
	"    float layer = lrg_ray_f(base + 10).x;\n" \
	"    if (layer < 0.0) return false;\n" \
	"    vec2 uv = lrg_ray_g(a).zw * (1.0 - at.x - at.y) + lrg_ray_g(a + 1).zw * at.x + lrg_ray_g(a + 2).zw * at.y;\n" \
	"    return textureLod(lrgRayTextures, vec3(uv, layer), 1.0).a < lrg_ray_f(base + 7).w;\n" \
	"}\n" \
	/* One loop over both trees.  The stack holds nodes (0 and up), leaves
	 * (below 0: first * 4 + count - 1) and the mark where a mesh ends.  The
	 * upper tree leaves room for that mark: without it the ray would go on
	 * with nodes of the wrong tree. */ \
	"bool lrg_ray_trace(vec3 o, vec3 d, float longest, bool once, out LrgRayHit h) {\n" \
	"    h.t = longest;\n" \
	"    h.thing = -1;\n" \
	"    h.triangle = 0;\n" \
	"    h.at = vec2(0.0);\n" \
	"    if (lrgRayScene.y < 0.5) return false;\n" \
	"    const int UP = 0x7fffffff;\n" \
	"    int stack[32];\n" \
	"    int sp = 0;\n" \
	"    int cur = 0;\n" \
	"    bool low = false;\n" \
	"    int thing = -1;\n" \
	"    int nodes = 0;\n" \
	"    int tris = 0;\n" \
	"    float slack = 0.0;\n" \
	"    bool holes = false;\n" \
	"    bool side = false;\n" \
	"    vec3 far = 1.0 / mix(d, vec3(1e-9), lessThan(abs(d), vec3(1e-9)));\n" \
	"    vec3 ro = o;\n" \
	"    vec3 rd = d;\n" \
	"    vec3 inv = far;\n" \
	"    for (int guard = 0; guard < 384; guard++) {\n" \
	"        bool pop = true;\n" \
	"        if (cur >= 0) {\n" \
	"            vec4 a;\n" \
	"            vec4 b;\n" \
	"            vec4 c;\n" \
	"            vec4 e;\n" \
	"            if (low) {\n" \
	"                int k = nodes + cur * 4;\n" \
	"                a = lrg_ray_g(k);\n" \
	"                b = lrg_ray_g(k + 1);\n" \
	"                c = lrg_ray_g(k + 2);\n" \
	"                e = lrg_ray_g(k + 3);\n" \
	"            } else {\n" \
	"                int k = cur * 4;\n" \
	"                a = lrg_ray_f(k);\n" \
	"                b = lrg_ray_f(k + 1);\n" \
	"                c = lrg_ray_f(k + 2);\n" \
	"                e = lrg_ray_f(k + 3);\n" \
	"            }\n" \
	"            vec3 l0 = (a.xyz - ro) * inv;\n" \
	"            vec3 h0 = (b.xyz - ro) * inv;\n" \
	"            vec3 l1 = (c.xyz - ro) * inv;\n" \
	"            vec3 h1 = (e.xyz - ro) * inv;\n" \
	"            vec3 n0 = min(l0, h0);\n" \
	"            vec3 f0 = max(l0, h0);\n" \
	"            vec3 n1 = min(l1, h1);\n" \
	"            vec3 f1 = max(l1, h1);\n" \
	"            float s0 = max(max(n0.x, n0.y), max(n0.z, 0.0));\n" \
	"            float s1 = max(max(n1.x, n1.y), max(n1.z, 0.0));\n" \
	"            bool in0 = s0 <= min(min(f0.x, f0.y), min(f0.z, h.t));\n" \
	"            bool in1 = s1 <= min(min(f1.x, f1.y), min(f1.z, h.t));\n" \
	"            int r0 = int(a.w);\n" \
	"            int r1 = int(c.w);\n" \
	"            if (in0 && in1) {\n" \
	"                bool swap = s1 < s0;\n" \
	"                cur = swap ? r1 : r0;\n" \
	"                if (sp < (low ? 32 : 24)) stack[sp++] = swap ? r0 : r1;\n" \
	"                pop = false;\n" \
	"            } else if (in0 || in1) {\n" \
	"                cur = in0 ? r0 : r1;\n" \
	"                pop = false;\n" \
	"            }\n" \
	"        } else {\n" \
	"            int leaf = -cur - 1;\n" \
	"            int first = leaf >> 2;\n" \
	"            int more = leaf & 3;\n" \
	"            if (low) {\n" \
	"                for (int i = 0; i <= more; i++) {\n" \
	"                    int k = tris + (first + i) * 3;\n" \
	"                    vec3 v0 = lrg_ray_g(k).xyz;\n" \
	"                    vec3 e1 = lrg_ray_g(k + 1).xyz;\n" \
	"                    vec3 e2 = lrg_ray_g(k + 2).xyz;\n" \
	"                    vec3 q = cross(rd, e2);\n" \
	"                    float det = dot(e1, q);\n" \
	"                    if (det == 0.0 || (side && det < 0.0)) continue;\n" \
	"                    float id = 1.0 / det;\n" \
	"                    vec3 s = ro - v0;\n" \
	"                    float u = dot(s, q) * id;\n" \
	"                    if (u < 0.0 || u > 1.0) continue;\n" \
	"                    vec3 w = cross(s, e1);\n" \
	"                    float v = dot(rd, w) * id;\n" \
	"                    if (v < 0.0 || u + v > 1.0) continue;\n" \
	"                    float t = dot(e2, w) * id;\n" \
	"                    if (t <= slack || t >= h.t) continue;\n" \
	"                    if (holes && lrg_ray_hole(thing, first + i, vec2(u, v))) continue;\n" \
	"                    h.t = t;\n" \
	"                    h.thing = thing;\n" \
	"                    h.triangle = first + i;\n" \
	"                    h.at = vec2(u, v);\n" \
	"                    if (once) return true;\n" \
	"                }\n" \
	"            } else {\n" \
	"                for (int i = more; i > 0; i--)\n" \
	"                    if (sp < 24) stack[sp++] = -((first + i) * 4) - 1;\n" \
	"                thing = first;\n" \
	"                int base = int(lrgRayScene.x) + thing * 12;\n" \
	"                vec4 m0 = lrg_ray_f(base);\n" \
	"                vec4 m1 = lrg_ray_f(base + 1);\n" \
	"                vec4 m2 = lrg_ray_f(base + 2);\n" \
	"                vec4 info = lrg_ray_f(base + 3);\n" \
	"                ro = vec3(dot(m0, vec4(o, 1.0)), dot(m1, vec4(o, 1.0)), dot(m2, vec4(o, 1.0)));\n" \
	"                rd = vec3(dot(m0.xyz, d), dot(m1.xyz, d), dot(m2.xyz, d));\n" \
	"                inv = 1.0 / mix(rd, vec3(1e-9), lessThan(abs(rd), vec3(1e-9)));\n" \
	"                nodes = int(info.x);\n" \
	"                tris = int(info.y);\n" \
	"                slack = info.z;\n" \
	"                holes = info.w == 1.0;\n" \
	"                side = info.w > 1.5;\n" \
	"                low = true;\n" \
	"                cur = 0;\n" \
	"                stack[sp++] = UP;\n" \
	"                pop = false;\n" \
	"            }\n" \
	"        }\n" \
	"        if (pop) {\n" \
	"            if (sp == 0) break;\n" \
	"            cur = stack[--sp];\n" \
	"            if (cur == UP) {\n" \
	"                low = false;\n" \
	"                ro = o;\n" \
	"                rd = d;\n" \
	"                inv = far;\n" \
	"                if (sp == 0) break;\n" \
	"                cur = stack[--sp];\n" \
	"            }\n" \
	"        }\n" \
	"    }\n" \
	"    return h.thing >= 0;\n" \
	"}\n" \
	"LrgRaySurface lrg_ray_surface(vec3 o, vec3 d, LrgRayHit h, float cone) {\n" \
	"    LrgRaySurface s;\n" \
	"    int base = int(lrgRayScene.x) + h.thing * 12;\n" \
	"    vec4 m0 = lrg_ray_f(base);\n" \
	"    vec4 m1 = lrg_ray_f(base + 1);\n" \
	"    vec4 m2 = lrg_ray_f(base + 2);\n" \
	"    vec4 info = lrg_ray_f(base + 3);\n" \
	"    vec4 look = lrg_ray_f(base + 7);\n" \
	"    vec4 pbr = lrg_ray_f(base + 8);\n" \
	"    vec4 glow = lrg_ray_f(base + 9);\n" \
	"    vec4 maps = lrg_ray_f(base + 10);\n" \
	"    s.p = o + d * h.t;\n" \
	"    s.before = vec3(dot(lrg_ray_f(base + 4), vec4(s.p, 1.0)), dot(lrg_ray_f(base + 5), vec4(s.p, 1.0)),\n" \
	"                    dot(lrg_ray_f(base + 6), vec4(s.p, 1.0)));\n" \
	"    int k = int(info.y) + h.triangle * 3;\n" \
	"    int a = int(glow.w) + h.triangle * 3;\n" \
	"    vec4 a0 = lrg_ray_g(a);\n" \
	"    vec4 a1 = lrg_ray_g(a + 1);\n" \
	"    vec4 a2 = lrg_ray_g(a + 2);\n" \
	"    vec3 w = vec3(1.0 - h.at.x - h.at.y, h.at);\n" \
	"    vec3 e1 = lrg_ray_g(k + 1).xyz;\n" \
	"    vec3 e2 = lrg_ray_g(k + 2).xyz;\n" \
	"    vec3 g = cross(e1, e2);\n" \
	"    vec3 n = lrg_ray_normal(a0.x) * w.x + lrg_ray_normal(a1.x) * w.y + lrg_ray_normal(a2.x) * w.z;\n" \
	"    s.ng = normalize(m0.xyz * g.x + m1.xyz * g.y + m2.xyz * g.z);\n" \
	"    s.n = normalize(m0.xyz * n.x + m1.xyz * n.y + m2.xyz * n.z);\n" \
	"    if (dot(s.ng, d) > 0.0) s.ng = -s.ng;\n" \
	"    if (dot(s.n, s.ng) < 0.0) s.n = -s.n;\n" \
	"    vec3 color = look.rgb * (lrg_ray_color(a0.y) * w.x + lrg_ray_color(a1.y) * w.y + lrg_ray_color(a2.y) * w.z);\n" \
	"    s.rough = pbr.x;\n" \
	"    s.metal = pbr.y;\n" \
	"    s.coat = pbr.z;\n" \
	"    s.coatRough = pbr.w;\n" \
	"    s.emission = glow.rgb;\n" \
	"    s.slack = info.z;\n" \
	"    if (maps.x >= 0.0 || maps.y >= 0.0) {\n" \
	"        vec2 uv = a0.zw * w.x + a1.zw * w.y + a2.zw * w.z;\n" \
	"        vec2 u1 = a1.zw - a0.zw;\n" \
	"        vec2 u2 = a2.zw - a0.zw;\n" \
	"        vec3 stretch = vec3(length(m0.xyz), length(m1.xyz), length(m2.xyz));\n" \
	"        float dense = sqrt(abs(u1.x * u2.y - u1.y * u2.x) / max(length(g), 1e-12)) * max(stretch.x, max(stretch.y, stretch.z));\n" \
	"        float lod = max(log2(max(dense * lrgRayScene.w * cone * h.t / max(-dot(s.ng, d), 0.2), 1e-6)), 0.0);\n" \
	"        if (maps.x >= 0.0) {\n" \
	"            vec4 t = textureLod(lrgRayTextures, vec3(uv, maps.x), lod);\n" \
	"            color *= t.rgb;\n" \
	"            if (maps.z > 0.5) {\n" \
	"                bool metal = t.a >= 0.502;\n" \
	"                s.rough *= clamp(metal ? t.a * 2.0 - 1.0 : t.a * 2.0, 0.0, 1.0);\n" \
	"                s.metal *= metal ? 1.0 : 0.0;\n" \
	"            }\n" \
	"        }\n" \
	"        if (maps.y >= 0.0) s.emission *= textureLod(lrgRayTextures, vec3(uv, maps.y), lod).rgb;\n" \
	"    }\n" \
	"    s.albedo = pow(max(color, vec3(0.0)), vec3(2.2));\n" \
	"    s.emission = pow(max(s.emission, vec3(0.0)), vec3(2.2));\n" \
	"    return s;\n" \
	"}\n"

/*
 * vec4 lrg_ray_mirror (p, ng, uv, s): what of a surface reflects, for the
 * surface pass of lrg-realtime.c: the normal on an octahedron, the roughness
 * and the distance.  The surface gets wet as the lit shader has it, without
 * the drops, which are too crooked for rays.  After the lit library.
 */
#define LRG_RAY_MIRROR_GLSL \
	"vec4 lrg_ray_mirror(vec3 p, vec3 ng, vec2 uv, LrgSurface s) {\n" \
	"    vec3 v = normalize(mapCamera - p);\n" \
	"    lrg_decals_apply(p, ng, s.albedo, s.normal, s.roughness, s.metallic);\n" \
	"    gLrgWetPlain = true;\n" \
	"    if (lrgWetOn != 0 && lrgWetTake.w > 0.0) lrg_wet_surface(p, gLrgHeight, s, ng);\n" \
	"    if (lrgShading != 0) {\n" \
	/* the frames average what a bent mirror shows within a pixel: only
	 * a little of the softening that highlights need */ \
	"        s.roughness = min(lrg_layers_roughness(s.normal, s.roughness), s.roughness + 0.08);\n" \
	"        lrg_layers_tangent(p, uv, s.normal);\n" \
	"    }\n" \
	"    int layers = lrg_layers();\n" \
	"    vec3 n = s.normal;\n" \
	"    float rough = s.roughness;\n" \
	"    if ((layers & 1) != 0) { n = ng; rough = lrgCoat.y; }\n" \
	"    else if (layers != 0) n = lrg_layers_bent(n, v, rough);\n" \
	"    if ((mapFlags & 32) != 0) rough = 1.0;\n" \
	/* the back of a pane reflects like its front */ \
	"    if (dot(ng, v) < 0.0) n = -n;\n" \
	"    n /= abs(n.x) + abs(n.y) + abs(n.z);\n" \
	"    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);\n" \
	"    return vec4(n.xy, rough, 1.0 / gl_FragCoord.w);\n" \
	"}\n"

/* needs the lit library's uniforms and functions */
#define LRG_RAY_LIGHT_GLSL \
	"vec3 lrg_ray_sky(vec3 d, float rough) {\n" \
	"    if (!lrg_env_active()) return lrg_to_linear(ambientColor);\n" \
	"    return textureLod(lrgEnvSpecularMap, lrg_env_rot(d), rough * lrgEnvParams.z).rgb * lrgEnvParams.y;\n" \
	"}\n" \
	"vec3 lrg_ray_fog(vec3 c, vec3 d, float t) {\n" \
	"    if (fogType < 0) return c;\n" \
	"    return lrg_to_linear(mix(lrg_to_display(c), fogColor.rgb, lrg_fog_amount(fogCamera + d * t)));\n" \
	"}\n" \
	"vec3 lrg_ray_light(LrgRaySurface s, vec3 v, float sun, bool shine) {\n" \
	"    float under = 1.0;\n" \
	"    vec3 res = vec3(0.0);\n" \
	"    if (s.coat > 0.0) {\n" \
	"        float f = s.coat * (0.04 + 0.96 * pow(1.0 - clamp(dot(s.n, v), 0.0, 1.0), 5.0));\n" \
	"        under = 1.0 - f;\n" \
	"        if (shine) res += f * lrg_ray_sky(reflect(-v, s.n), s.coatRough);\n" \
	"    }\n" \
	"    vec3 rad = vec3(0.0);\n" \
	"    if (sun > 0.0) rad += lrg_brdf_direct(s.n, v, -sunDirection, s.albedo, s.metal, s.rough) * lrg_to_linear(sunColor) * sun;\n" \
	"    if (useGrid == 1) {\n" \
	"        ivec2 cell;\n" \
	"        if (lrg_cluster_base(s.p, cell)) {\n" \
	"            vec4 ids = texelFetch(lightGrid, cell, 0);\n" \
	"            for (int j = 0; j < 4; j++) {\n" \
	"                if (ids[j] < 0.0) break;\n" \
	"                int id = int(ids[j] + 0.5);\n" \
	"                vec4 pr = texelFetch(lightData, ivec2(0, id), 0);\n" \
	"                vec4 col = texelFetch(lightData, ivec2(1, id), 0);\n" \
	"                rad += lrg_light_one(s.p, s.ng, s.n, v, s.albedo, s.metal, s.rough, pr.xyz, pr.w, col.rgb,\n" \
	"                                     int(floor(col.w + 0.5)), texelFetch(lightData, ivec2(2, id), 0),\n" \
	"                                     texelFetch(lightData, ivec2(3, id), 0));\n" \
	"            }\n" \
	"        }\n" \
	"    } else {\n" \
	"        for (int i = 0; i < 16; i++) {\n" \
	"            if (i >= lightCount) break;\n" \
	"            rad += lrg_light_one(s.p, s.ng, s.n, v, s.albedo, s.metal, s.rough, lightPosition[i], lightRadius[i],\n" \
	"                                 lightColor[i], int(floor(lightShadow[i] + 0.5)), lightSpot[i], lightSpotExtra[i]);\n" \
	"        }\n" \
	"    }\n" \
	"    vec3 irr = lrg_env_active() ? lrg_env_diffuse(s.n) : lrg_to_linear(ambientColor);\n" \
	"    rad += (1.0 - s.metal) * 0.96 * s.albedo * irr;\n" \
	"    if (shine || s.rough > 0.35) {\n" \
	"        vec2 b = lrg_layers_brdf(max(dot(s.n, v), 1e-4), s.rough);\n" \
	"        rad += lrg_ray_sky(reflect(-v, s.n), s.rough) * (mix(vec3(0.04), s.albedo, s.metal) * b.x + b.y);\n" \
	"    }\n" \
	"    return res + rad * under + s.emission;\n" \
	"}\n" \
	"float lrg_ray_sun(LrgRaySurface s, float longest) {\n" \
	"    if (dot(sunColor, sunColor) <= 0.0 || dot(s.n, sunDirection) >= 0.0 || dot(s.ng, sunDirection) >= 0.0) return 0.0;\n" \
	"    LrgRayHit h;\n" \
	"    return lrg_ray_trace(s.p + s.ng * (0.002 + s.slack), -sunDirection, longest, true, h) ? 0.0 : 1.0;\n" \
	"}\n" \
	"vec3 lrg_ray_look(vec3 o, vec3 d, float longest, float cone) {\n" \
	"    LrgRayHit h;\n" \
	"    if (!lrg_ray_trace(o, d, longest, false, h)) return lrg_ray_sky(d, cone);\n" \
	"    LrgRaySurface s = lrg_ray_surface(o, d, h, cone);\n" \
	"    return lrg_ray_fog(lrg_ray_light(s, -d, lrg_ray_sun(s, longest), true), d, h.t);\n" \
	"}\n"

G_END_DECLS
