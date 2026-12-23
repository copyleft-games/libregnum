/* lrg-realtime-rays-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shaders of the ray traced reflections of lrg-realtime.c, included
 * there only.  Four passes:
 *
 *   surface   what reflects, per pixel: normal (on an octahedron),
 *             roughness and distance of the smooth things, windows included;
 *             the mirroring layer, as the lit shader has it
 *   trace     a ray per pixel (or per few): what it sees, and where that
 *             image was on the screen a frame ago
 *   resolve   those together with their neighbours on the same surface and
 *             with the frames before
 *   show      where the colours came from (LRG_WORLD3D_RENDER_MODE_RAYS)
 *
 * surface and trace are put together with the lit shader library at run
 * time.
 */

#pragma once

#include "../graphics/lrg-glsl-private.h"

/* after LRG_GLSL_HEADER, the varyings and the lit library; the vertex shader
 * is the light set's */
static const gchar rays_surface_head[] =
	LRG_GLSL_HEADER
	"in vec3 fragPosition;\n"
	"in vec2 fragTexCoord;\n"
	"in vec4 fragColor;\n"
	"in vec3 fragNormal;\n"
	"out vec4 finalColor;\n";

static const gchar rays_surface_main[] =
	"void main() {\n"
	"    float nlen = length(fragNormal);\n"
	"    vec3 ng = nlen > 0.0 ? fragNormal / nlen : vec3(0.0, 1.0, 0.0);\n"
	"    LrgSurface s = lrg_surface(fragPosition, ng, fragTexCoord, fragColor);\n"
	"    if (s.albedo.a < alphaCutoff) discard;\n"
	"    vec3 v = normalize(mapCamera - fragPosition);\n"
	"    lrg_decals_apply(fragPosition, ng, s.albedo, s.normal, s.roughness, s.metallic);\n"
	"    if (lrgShading != 0) {\n"
	/* the frames average what a bent mirror shows within a pixel: only
	 * a little of the softening that highlights need */
	"        s.roughness = min(lrg_layers_roughness(s.normal, s.roughness), s.roughness + 0.08);\n"
	"        lrg_layers_tangent(fragPosition, fragTexCoord, s.normal);\n"
	"    }\n"
	"    int layers = lrg_layers();\n"
	"    vec3 n = s.normal;\n"
	"    float rough = s.roughness;\n"
	"    if ((layers & 1) != 0) { n = ng; rough = lrgCoat.y; }\n"
	"    else if (layers != 0) n = lrg_layers_bent(n, v, rough);\n"
	"    if ((mapFlags & 32) != 0) rough = 1.0;\n"
	"    n /= abs(n.x) + abs(n.y) + abs(n.z);\n"
	"    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);\n"
	"    finalColor = vec4(n.xy, rough, 1.0 / gl_FragCoord.w);\n"
	"}\n";

static const gchar rays_trace_head[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"layout(location = 0) out vec4 outColor;\n"
	"layout(location = 1) out vec4 outWay;\n";

/* shared by trace and resolve */
#define RAYS_SURFACE \
	"uniform highp sampler2D surfaceMap;\n" \
	"uniform ivec4 grid;\n"        /* pixels per ray each way, which of them, - */ \
	"uniform vec4 size;\n"         /* of the surface and 1 over it */ \
	"uniform vec3 wayX;\n"         /* from the eye through a pixel, one unit deep */ \
	"uniform vec3 wayY;\n" \
	"uniform vec3 wayZ;\n" \
	"vec3 rays_normal(vec2 e) {\n" \
	"    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));\n" \
	"    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);\n" \
	"    return normalize(n);\n" \
	"}\n" \
	"vec3 rays_way(vec2 at) { return wayX * (at.x * 2.0 - 1.0) + wayY * (at.y * 2.0 - 1.0) + wayZ; }\n"

static const gchar rays_trace_main[] =
	RAYS_SURFACE
	"uniform sampler2D velocityMap;\n"
	"uniform sampler2D oldVelocityMap;\n"
	"uniform sampler2D pictureMap;\n"
	"uniform mat4 viewProj;\n"
	"uniform mat4 trueViewProj;\n"
	"uniform mat4 prevViewProj;\n"
	"uniform vec3 oldEye;\n"
	"uniform vec3 oldWayX;\n"
	"uniform vec3 oldWayY;\n"
	"uniform vec3 oldWayZ;\n"
	"uniform vec4 jitter;\n"       /* now and a frame ago, in uv */
	"uniform vec4 march;\n"        /* longest way on the screen, thickness, steps, whether for what no ray hit */
	"uniform vec4 limits;\n"       /* roughness rays end at, roughness it all ends at, longest ray, bounces */
	"uniform vec4 look;\n"         /* brightest, coarsest level of the picture, pixels per unit at 1, noise frame */
	"uniform float hasPicture;\n"
	"float rays_noise(float k) {\n"
	"    return fract(52.9829189 * fract(dot(gl_FragCoord.xy + 5.588238 * (look.w + k), vec2(0.06711056, 0.00583715))));\n"
	"}\n"
	"vec3 rays_calm(vec3 c) {\n"
	"    float top = max(c.r, max(c.g, c.b));\n"
	"    if (!(top >= 0.0)) return vec3(0.0);\n"
	"    return top > look.x ? c * (look.x / top) : c;\n"
	"}\n"
	/* the last picture where @before was, if it was seen there */
	"bool rays_seen(vec3 before, float slack, float spread, out vec3 c) {\n"
	"    c = vec3(0.0);\n"
	"    if (hasPicture < 0.5) return false;\n"
	"    vec4 q = prevViewProj * vec4(before, 1.0);\n"
	"    if (q.w <= 0.05) return false;\n"
	"    vec2 at = q.xy / q.w * 0.5 + 0.5;\n"
	"    vec2 rim = min(at, 1.0 - at);\n"
	"    if (min(rim.x, rim.y) < 0.002) return false;\n"
	"    float z = textureLod(oldVelocityMap, at + jitter.zw, 0.0).z;\n"
	"    if (abs(z - q.w) > 0.01 * q.w + 0.01 + 2.0 * slack) return false;\n"
	"    c = lrg_to_linear(textureLod(pictureMap, at, clamp(log2(max(spread / q.w * look.z, 1.0)), 0.0, look.y)).rgb);\n"
	"    return true;\n"
	"}\n"
	/* along the depth buffer; where on the screen, how far away from the eye and along the ray */
	"bool rays_march(vec3 p, vec3 r, float thick, out vec2 at, out float depth, out float way) {\n"
	"    at = vec2(0.0);\n"
	"    depth = 0.0;\n"
	"    way = 0.0;\n"
	"    float len = march.x;\n"
	"    vec4 a = viewProj * vec4(p, 1.0);\n"
	"    vec4 b = viewProj * vec4(p + r * len, 1.0);\n"
	"    float low = 0.05 * a.w;\n"
	"    if (b.w < low) {\n"
	"        float cut = (a.w - low) / (a.w - b.w);\n"
	"        b = mix(a, b, cut);\n"
	"        len *= cut;\n"
	"    }\n"
	"    vec3 A = vec3(a.xy / a.w * 0.5 + 0.5, 1.0 / a.w);\n"
	"    vec3 B = vec3(b.xy / b.w * 0.5 + 0.5, 1.0 / b.w);\n"
	"    vec3 d = B - A;\n"
	"    float px = max(abs(d.x) * size.x, abs(d.y) * size.y);\n"
	"    if (px < 1.0) return false;\n"
	"    float end = 1.0;\n"
	"    if (d.x > 0.0) end = min(end, (1.0 - A.x) / d.x); else if (d.x < 0.0) end = min(end, -A.x / d.x);\n"
	"    if (d.y > 0.0) end = min(end, (1.0 - A.y) / d.y); else if (d.y < 0.0) end = min(end, -A.y / d.y);\n"
	"    float steps = min(march.z, ceil(px * end));\n"
	"    float grain = rays_noise(29.0);\n"
	"    float before = 0.0;\n"
	"    float zb = a.w;\n"
	"    float hit = -1.0;\n"
	"    for (int i = 0; i < 128; i++) {\n"
	"        if (float(i) >= steps) break;\n"
	"        float f = (float(i) + 0.25 + 0.75 * grain) / steps;\n"
	"        float t = end * f * mix(1.0, f, 0.5);\n"
	"        vec3 s = A + d * t;\n"
	"        float z = 1.0 / s.z;\n"
	"        float gap = z - textureLod(velocityMap, s.xy, 0.0).z;\n"
	"        if (gap > 0.002 * z && gap < thick * max(z * 0.1, 1.0) + abs(z - zb)) { hit = t; break; }\n"
	"        before = t;\n"
	"        zb = z;\n"
	"    }\n"
	"    if (hit < 0.0) return false;\n"
	"    for (int i = 0; i < 6; i++) {\n"
	"        float m = 0.5 * (before + hit);\n"
	"        vec3 s = A + d * m;\n"
	"        if (1.0 / s.z > textureLod(velocityMap, s.xy, 0.0).z) hit = m; else before = m;\n"
	"    }\n"
	"    vec3 s = A + d * hit;\n"
	"    depth = 1.0 / s.z;\n"
	"    at = s.xy;\n"
	"    if (abs(depth - textureLod(velocityMap, at, 0.0).z) > 0.5 * thick * max(depth * 0.1, 1.0)) return false;\n"
	"    way = len * clamp(hit * depth / b.w, 0.0, 1.0);\n"
	"    return true;\n"
	"}\n"
	/* The last picture where a ray meets the depth buffer; how far away that
	 * is, where it was a frame ago, how much of it to believe.  What rays
	 * know of and passed by was not met: the depth buffer has no backs. */
	"bool rays_on_screen(vec3 o, vec3 r, float thick, float cone, inout float dist, inout vec3 before, out float trust, out vec3 c) {\n"
	"    vec2 at;\n"
	"    float depth;\n"
	"    float gone;\n"
	"    trust = 0.0;\n"
	"    c = vec3(0.0);\n"
	"    if (hasPicture < 0.5 || !rays_march(o, r, thick, at, depth, gone)) return false;\n"
	"    vec4 vel = textureLod(velocityMap, at, 0.0);\n"
	"    vec2 was = at - jitter.xy - vel.xy;\n"
	"    vec2 rim = min(was, 1.0 - was);\n"
	"    if (min(rim.x, rim.y) <= 0.0) return false;\n"
	"    if (thick < march.y) {\n"
	"        vec3 way = rays_way(at) * vel.z;\n"
	"        float far = length(way);\n"
	"        LrgRayHit h;\n"
	"        if (lrg_ray_trace(mapCamera, way / far, far * 1.02 + 0.02, false, h) && h.t > far * 0.97 - 0.02) return false;\n"
	"    }\n"
	"    c = lrg_to_linear(textureLod(pictureMap, was, clamp(log2(max(gone * cone / depth * look.z, 1.0)), 0.0, look.y)).rgb);\n"
	"    dist = gone;\n"
	"    before = oldEye + (oldWayX * (was.x * 2.0 - 1.0) + oldWayY * (was.y * 2.0 - 1.0) + oldWayZ) * vel.w;\n"
	"    trust = clamp(min(rim.x, rim.y) * 12.0, 0.0, 1.0) * (1.0 - smoothstep(0.7, 1.0, gone / march.x));\n"
	"    return true;\n"
	"}\n"
	/* a normal of the facets seen from @v (Dupuy and Benyoub, "Sampling
	 * Visible GGX Normals with Spherical Caps"), less of the far tail */
	"vec3 rays_facet(vec3 v, vec3 n, float rough, vec2 u) {\n"
	"    float a = rough * rough;\n"
	"    vec3 t = normalize(abs(n.y) < 0.99 ? cross(vec3(0.0, 1.0, 0.0), n) : cross(vec3(1.0, 0.0, 0.0), n));\n"
	"    vec3 b = cross(n, t);\n"
	"    vec3 i = normalize(vec3(dot(v, t) * a, dot(v, b) * a, max(dot(v, n), 1e-3)));\n"
	"    float phi = 6.2831853 * u.x;\n"
	"    float z = 1.0 - u.y * 0.8 * (1.0 + i.z);\n"
	"    float r = sqrt(clamp(1.0 - z * z, 0.0, 1.0));\n"
	"    vec3 h = vec3(r * cos(phi), r * sin(phi), z) + i;\n"
	"    h = normalize(vec3(h.xy * a, max(h.z, 1e-4)));\n"
	"    return normalize(t * h.x + b * h.y + n * h.z);\n"
	"}\n"
	"void main() {\n"
	"    ivec2 px = ivec2(gl_FragCoord.xy) * grid.x + grid.yz;\n"
	"    outColor = vec4(0.0);\n"
	"    outWay = vec4(0.0);\n"
	"    if (px.x >= int(size.x) || px.y >= int(size.y)) return;\n"
	"    vec4 s = texelFetch(surfaceMap, px, 0);\n"
	"    if (s.w <= 0.0 || s.z >= limits.y) return;\n"
	"    float rough = s.z;\n"
	"    float z = s.w;\n"
	"    vec2 here = (vec2(px) + 0.5) * size.zw;\n"
	"    vec3 n = rays_normal(s.xy);\n"
	"    vec3 way = rays_way(here);\n"
	"    vec3 p = mapCamera + way * z;\n"
	"    vec3 v = -normalize(way);\n"
	"    if (dot(n, v) < 0.02) n = normalize(n + v * (0.02 - dot(n, v)));\n"
	"    vec3 m = rough < 0.06 ? n : rays_facet(v, n, rough, vec2(rays_noise(0.0), rays_noise(17.0)));\n"
	"    vec3 r = reflect(-v, m);\n"
	"    if (dot(r, n) < 0.0) r = normalize(r - 2.0 * dot(r, n) * n);\n"
	"    float cone = 1.0 / look.z + 0.25 * rough * rough;\n"
	"    vec3 o = p + n * (0.002 * z);\n"
	"    vec3 light = vec3(0.0);\n"
	"    float dist = 1e4;\n"
	"    vec3 before = vec3(0.0);\n"
	"    float kind = 0.0;\n"
	"    bool rays = rough < limits.x && lrg_ray_ready();\n"
	"    if (!rays) {\n"
	"        lrg_env_set_point(p);\n"
	"        light = lrg_env_active() ? lrg_env_specular(n, v, rough) : lrg_to_linear(ambientColor);\n"
	"        before = p + r * dist;\n"
	"        kind = 5.0;\n"
	"        vec3 c;\n"
	"        float trust;\n"
	"        if (rays_on_screen(o, r, march.y, cone, dist, before, trust, c)) {\n"
	"            light = mix(light, c, trust);\n"
	"            kind = 1.0;\n"
	"        }\n"
	"    } else {\n"
	"        vec3 through = vec3(1.0);\n"
	"        vec3 from = o;\n"
	"        vec3 d = r;\n"
	"        float path = 0.0;\n"
	"        for (int b = 0; b < 4; b++) {\n"
	"            LrgRayHit h;\n"
	"            if (!lrg_ray_trace(from, d, limits.z, false, h)) {\n"
	"                if (b == 0) {\n"
	"                    vec3 c;\n"
	"                    float trust;\n"
	"                    before = p + r * dist;\n"
	"                    kind = 3.0;\n"
	/* grass, leaves, fur: no ray finds them, the screen may */
	"                    if (march.w > 0.5 && rays_on_screen(o, r, 0.3 * march.y, cone, dist, before, trust, c)) {\n"
	"                        light = c;\n"
	"                        kind = 1.0;\n"
	"                        break;\n"
	"                    }\n"
	"                }\n"
	"                light += through * lrg_ray_sky(d, rough * 0.7);\n"
	"                break;\n"
	"            }\n"
	"            path += h.t;\n"
	"            LrgRaySurface f = lrg_ray_surface(from, d, h, cone * path / max(h.t, 1e-4));\n"
	"            if (b == 0) { dist = h.t; before = f.before; kind = 2.0; }\n"
	"            vec3 c;\n"
	"            if (rays_seen(f.before, f.slack, cone * path, c)) {\n"
	"                light += through * c;\n"
	"                if (b == 0) kind = 4.0;\n"
	"                break;\n"
	"            }\n"
	"            bool shiny = f.coat > 0.0 ? f.coatRough < 0.2 : f.rough < 0.2;\n"
	"            bool more = shiny && float(b + 1) < limits.w && rough < 0.2;\n"
	"            light += through * lrg_ray_fog(lrg_ray_light(f, -d, lrg_ray_sun(f, limits.z), !more), d, h.t);\n"
	"            if (!more) break;\n"
	"            float g = pow(1.0 - max(dot(f.n, -d), 0.0), 5.0);\n"
	"            vec3 f0 = f.coat > 0.0 ? vec3(0.04) : mix(vec3(0.04), f.albedo, f.metal);\n"
	"            through *= (f0 + (1.0 - f0) * g) * (f.coat > 0.0 ? f.coat : 1.0);\n"
	"            from = f.p + f.ng * (0.002 + f.slack);\n"
	"            d = reflect(d, f.n);\n"
	"        }\n"
	"    }\n"
	"    outColor = vec4(rays_calm(light), dist);\n"
	/*
	 * Where was this image a frame ago?  In a flat mirror a thing appears
	 * behind it as far as it is in front; a bulging one brings that
	 * nearer.  The thing may have moved, and the mirror too.
	 */
	"    vec4 sx = texelFetch(surfaceMap, clamp(px + ivec2(2, 0), ivec2(0), ivec2(size.xy) - 1), 0);\n"
	"    vec4 sy = texelFetch(surfaceMap, clamp(px + ivec2(0, 2), ivec2(0), ivec2(size.xy) - 1), 0);\n"
	"    float bend = 0.0;\n"
	"    if (abs(sx.w - z) < 0.02 * z) {\n"
	"        vec3 q = mapCamera + rays_way(here + vec2(2.0, 0.0) * size.zw) * sx.w - p;\n"
	"        bend = dot(rays_normal(sx.xy) - n, q) / max(dot(q, q), 1e-9);\n"
	"    }\n"
	"    if (abs(sy.w - z) < 0.02 * z) {\n"
	"        vec3 q = mapCamera + rays_way(here + vec2(0.0, 2.0) * size.zw) * sy.w - p;\n"
	"        float e = dot(rays_normal(sy.xy) - n, q) / max(dot(q, q), 1e-9);\n"
	"        bend = abs(e) > abs(bend) ? e : bend;\n"
	"    }\n"
	"    vec4 vel = textureLod(velocityMap, here, 0.0);\n"
	"    vec2 was = here - jitter.xy - vel.xy;\n"
	"    vec3 then = p;\n"
	"    if (abs(vel.z - z) < 0.01 * z + 0.01)\n"
	"        then = oldEye + (oldWayX * (was.x * 2.0 - 1.0) + oldWayY * (was.y * 2.0 - 1.0) + oldWayZ) * vel.w;\n"
	"    float near = 1.0 / max(1.0 + 2.0 * max(bend, 0.0) * dist / max(dot(n, v), 0.1), 0.2);\n"
	"    vec3 now = p + r * dist - p;\n"
	"    now = (now - 2.0 * dot(now, n) * n) * near;\n"
	"    vec3 old = before - then;\n"
	"    old = (old - 2.0 * dot(old, n) * n) * near;\n"
	"    vec4 a = trueViewProj * vec4(p + now, 1.0);\n"
	"    vec4 e = prevViewProj * vec4(then + old, 1.0);\n"
	"    vec2 to = a.w > 0.0 && e.w > 0.0 ? here - (a.xy / a.w - e.xy / e.w) * 0.5 : here - vel.xy;\n"
	"    outWay = vec4(to, kind, 1.0);\n"
	"}\n";

/* The rays of a pixel's neighbours that lie on its surface, and the frames
 * before.  Alpha is the distance of the surface: the lit shader and the
 * next frame ask it whether this is theirs. */
static const gchar rays_resolve_fs[] =
	RT_FS
	RAYS_SURFACE
	"uniform sampler2D colorMap;\n"
	"uniform sampler2D wayMap;\n"
	"uniform sampler2D beforeMap;\n"
	"uniform sampler2D velocityMap;\n"
	"uniform vec4 blend;\n"        /* roughness it ends at, 1 without history, -, - */
	"vec3 squeeze(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }\n"
	"vec3 stretch(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-3); }\n"
	"void main() {\n"
	"    ivec2 px = ivec2(gl_FragCoord.xy);\n"
	"    vec4 s = texelFetch(surfaceMap, px, 0);\n"
	"    finalColor = vec4(0.0);\n"
	"    if (s.w <= 0.0 || s.z >= blend.x) return;\n"
	/* every pixel of a mirror has its own ray */
	"    if (grid.x == 1 && s.z < 0.06) {\n"
	"        finalColor = vec4(max(texelFetch(colorMap, px, 0).rgb, vec3(0.0)), s.w);\n"
	"        return;\n"
	"    }\n"
	"    vec3 n = rays_normal(s.xy);\n"
	"    vec3 p = rays_way(uv) * s.w;\n"
	"    vec2 pos = (vec2(px) - vec2(grid.yz)) / float(grid.x);\n"
	"    ivec2 mid = ivec2(floor(pos + 0.5));\n"
	"    ivec2 most = textureSize(colorMap, 0) - 1;\n"
	"    int apart = s.z < 0.12 ? 1 : 2;\n"
	"    float narrow = 0.5 / pow((grid.x > 1 ? 0.35 : 0.15) + 5.0 * s.z, 2.0);\n"
	"    float strict = mix(400.0, 24.0, smoothstep(0.0, 0.3, s.z));\n"
	"    vec3 sum = vec3(0.0);\n"
	"    vec3 m1 = vec3(0.0);\n"
	"    vec3 m2 = vec3(0.0);\n"
	"    float total = 0.0;\n"
	"    float count = 0.0;\n"
	"    float best = 0.0;\n"
	"    vec2 to = vec2(-10.0);\n"
	"    for (int y = -1; y <= 1; y++) {\n"
	"        for (int x = -1; x <= 1; x++) {\n"
	"            ivec2 t = mid + ivec2(x, y) * apart;\n"
	"            if (t.x < 0 || t.y < 0 || t.x > most.x || t.y > most.y) continue;\n"
	"            vec4 way = texelFetch(wayMap, t, 0);\n"
	"            if (way.w < 0.5) continue;\n"
	"            vec4 q = texelFetch(surfaceMap, t * grid.x + grid.yz, 0);\n"
	"            vec3 off = rays_way((vec2(t * grid.x + grid.yz) + 0.5) * size.zw) * q.w - p;\n"
	"            float same = exp(-abs(dot(off, n)) / (0.004 * s.w + 1e-4));\n"
	"            same *= pow(max(dot(n, rays_normal(q.xy)), 0.0), strict);\n"
	"            same *= clamp(1.0 - abs(q.z - s.z) * 8.0, 0.0, 1.0);\n"
	"            if (same < 0.01) continue;\n"
	"            vec3 c = squeeze(max(texelFetch(colorMap, t, 0).rgb, vec3(0.0)));\n"
	"            vec2 d = vec2(t) - pos;\n"
	"            float w = same * exp(-dot(d, d) * narrow) + 1e-5 * same;\n"
	"            sum += c * w;\n"
	"            total += w;\n"
	"            m1 += c * same;\n"
	"            m2 += c * c * same;\n"
	"            count += same;\n"
	"            if (w > best) { best = w; to = way.xy; }\n"
	"        }\n"
	"    }\n"
	"    if (total <= 0.0) return;\n"
	"    vec3 now = sum / total;\n"
	/* on the grid of the pixels, wherever in them the frames looked: a
	 * still picture is never moved by a part of one, which would blur it */
	"    vec2 then = to;\n"
	"    float k = 1.0;\n"
	"    if (blend.y < 0.5 && then.x > 0.0 && then.y > 0.0 && then.x < 1.0 && then.y < 1.0) {\n"
	"        vec4 h = textureLod(beforeMap, then, 0.0);\n"
	"        float was = s.w;\n"
	"        vec4 vel = textureLod(velocityMap, uv, 0.0);\n"
	"        if (abs(vel.z - s.w) < 0.02 * s.w) was = vel.w;\n"
	"        if (h.a > 0.0 && abs(h.a - was) < 0.08 * was + 0.02) {\n"
	"            m1 /= count;\n"
	"            vec3 dev = sqrt(max(m2 / count - m1 * m1, vec3(0.0))) * 1.5 + 0.01;\n"
	"            vec3 old = clamp(squeeze(max(h.rgb, vec3(0.0))), m1 - dev, m1 + dev);\n"
	"            k = mix(grid.x > 1 ? 0.35 : 1.0, 0.06, smoothstep(0.03, 0.25, s.z));\n"
	/* no ray of this frame near the pixel: it says little */
	"            if (grid.x > 1) k *= mix(clamp(best * best * 1.2, 0.05, 1.0), clamp(best * 1.5, 0.15, 1.0),\n"
	"                                     smoothstep(0.03, 0.25, s.z));\n"
	"            now = mix(old, now, k);\n"
	"        }\n"
	"    }\n"
	"    finalColor = vec4(stretch(now), s.w);\n"
	"}\n";

static const gchar rays_show_fs[] =
	RT_FS
	"uniform sampler2D colorMap;\n"
	"uniform sampler2D wayMap;\n"
	"void main() {\n"
	"    vec4 w = textureLod(wayMap, uv, 0.0);\n"
	"    vec3 c = textureLod(colorMap, uv, 0.0).rgb;\n"
	"    float l = 0.35 + 0.65 * clamp(pow(max(dot(c, vec3(0.21, 0.72, 0.07)), 0.0), 0.45), 0.0, 1.0);\n"
	"    int kind = int(w.z + 0.5);\n"
	"    vec3 tint = kind == 1 ? vec3(0.1, 0.9, 0.2) : kind == 2 ? vec3(1.0, 0.25, 0.1) : kind == 3 ? vec3(0.2, 0.45, 1.0)\n"
	"              : kind == 4 ? vec3(1.0, 0.85, 0.1) : kind == 5 ? vec3(0.45, 0.35, 0.5) : vec3(0.0);\n"
	"    finalColor = vec4(tint * l, 1.0);\n"
	"}\n";
