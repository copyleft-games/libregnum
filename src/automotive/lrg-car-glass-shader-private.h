/* lrg-car-glass-shader-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How what is on a pane looks.  The grid of an LrgGlassPane says how much of each there is;
 * its cells are 3 cm wide, so it is read smoothly and only decides how far crystals have
 * grown and how many drops there are.  Their shapes are made here, in metres on the pane.
 */

#pragma once

#include "../graphics/lrg-glsl-private.h"

static const gchar glass_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec3 position;\n"
	"layout(location = 1) in vec3 normal;\n"
	"layout(location = 2) in vec3 place;\n"      /* m right, m up, 1 outer face, -1 inner */
	"uniform mat4 model;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"out vec3 at;\n"
	"out vec3 up;\n"
	"out vec3 spot;\n"
	"void main() {\n"
	"    vec4 w = model * vec4(position, 1.0);\n"
	"    at = w.xyz;\n"
	"    up = mat3(model) * normal;\n"
	"    spot = place;\n"
	"    vec4 e = view * w;\n"
	/* the glass lies in the same place */
	"    if (projection[3][3] < 0.5) e.xyz *= 0.9995;\n"
	"    gl_Position = projection * e;\n"
	"}\n";

/* The library of the light set comes before it. */
static const gchar glass_fs[] =
	"in vec3 at;\n"
	"in vec3 up;\n"
	"in vec3 spot;\n"
	"out vec4 finalColor;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform sampler2D paneTex;\n"               /* two pictures of the grid, one above the other */
	"uniform sampler2D sceneTex;\n"
	"uniform vec3 eye;\n"
	"uniform vec3 toEye;\n"
	"uniform vec3 lightOrigin;\n"
	"uniform vec3 axisX;\n"
	"uniform vec3 axisY;\n"
	"uniform vec3 axisN;\n"                      /* outward */
	"uniform vec4 grid;\n"                       /* columns, rows, m wide, m high */
	"uniform vec4 pane;\n"                       /* upper edge by the lower one, 1: there is a sceneTex, m to what is seen inside, seed */
	"uniform vec4 flow;\n"                       /* the way of the water, m that it has gone, 1: one sheet */

	"vec3 scene(vec2 p) { vec3 c = texture(sceneTex, p).rgb; return outputLinear != 0 ? c : lrg_to_linear(c); }\n"
	"vec2 on_screen(vec3 w) { vec4 c = projection * (view * vec4(w, 1.0)); return c.xy / max(c.w, 1e-4) * 0.5 + 0.5; }\n"

	/* no sin(): it differs from card to card */
	"vec3 hash3(vec2 p) {\n"
	"    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));\n"
	"    q += dot(q, q.yxz + 33.33);\n"
	"    return fract((q.xxy + q.yzz) * q.zyx);\n"
	"}\n"
	"float noise(vec2 p) {\n"
	"    vec2 i = floor(p), f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(hash3(i).x, hash3(i + vec2(1, 0)).x, f.x), mix(hash3(i + vec2(0, 1)).x, hash3(i + vec2(1, 1)).x, f.x), f.y);\n"
	"}\n"

	/* a cubic B-spline by four looks: no cell shows */
	"vec4 read_grid(vec2 uv, float layer) {\n"
	"    vec2 size = grid.xy;\n"
	"    vec2 t = uv * size - 0.5;\n"
	"    vec2 i = floor(t), f = t - i;\n"
	"    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;\n"
	"    vec2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;\n"
	"    vec2 w3 = f * f * f / 6.0;\n"
	"    vec2 w2 = 1.0 - w0 - w1 - w3;\n"
	"    vec2 a = w0 + w1, b = w2 + w3;\n"
	"    vec2 low = clamp(i - 0.5 + w1 / a, vec2(0.0), size - 1.0) + 0.5;\n"
	"    vec2 high = clamp(i + 1.5 + w3 / b, vec2(0.0), size - 1.0) + 0.5;\n"
	"    vec2 s = vec2(1.0, 0.5) / size;\n"
	"    vec2 o = vec2(0.0, 0.5 * layer);\n"
	"    return (textureLod(paneTex, low * s + o, 0.0) * a.x + textureLod(paneTex, vec2(high.x, low.y) * s + o, 0.0) * b.x) * a.y +\n"
	"           (textureLod(paneTex, vec2(low.x, high.y) * s + o, 0.0) * a.x + textureLod(paneTex, high * s + o, 0.0) * b.x) * b.y;\n"
	"}\n"

	/* Feathers of ice: from each seed a spine with barbs at 60 degrees to it, as the crystal
	 * of ice has it. */
	"float feathers(vec2 q) {\n"
	"    vec2 c = floor(q);\n"
	"    float best = 0.0;\n"
	"    for (int j = -1; j <= 1; j++)\n"
	"        for (int i = -1; i <= 1; i++) {\n"
	"            vec2 g = c + vec2(i, j);\n"
	"            vec3 h = hash3(g + pane.w);\n"
	"            vec2 d = q - g - h.xy;\n"
	"            float a = h.z * 6.2832;\n"
	"            vec2 e = vec2(cos(a), sin(a));\n"
	"            d = vec2(dot(d, e), dot(d, vec2(-e.y, e.x)));\n"
	"            d.y += (h.x - 0.5) * 0.7 * d.x * d.x;\n"
	"            float s = abs(d.y);\n"
	"            float len = clamp(1.0 - abs(d.x) * 1.05, 0.0, 1.0);\n"
	"            float spine = (1.0 - smoothstep(0.0, 0.05, s)) * len;\n"
	"            float barb = abs(fract((d.x + 0.577 * s) * 8.0 + h.y) - 0.5) * 2.0;\n"
	"            float wide = clamp(1.0 - s / (0.62 * len + 0.02), 0.0, 1.0);\n"
	"            best = max(best, max(spine, smoothstep(0.35, 0.95, barb) * wide * 0.9));\n"
	"        }\n"
	"    return best;\n"
	"}\n"
	/* how far each place is from being covered: ridges first */
	"float crystals(vec2 q, float pixel) {\n"
	"    float big = feathers(q * 9.0 + 0.35 * noise(q * 11.0));\n"
	"    float small = feathers(q * 27.0 + 7.3);\n"
	"    float c = max(big, 0.75 * small) * 0.8 + 0.2 * noise(q * 420.0);\n"
	"    return mix(c, 0.42, smoothstep(0.0015, 0.006, pixel));\n"
	"}\n"
	"float grown(float is, float c, float rim) {\n"
	"    float g = 1.55 * is + 0.45 * rim * smoothstep(0.0, 0.12, is);\n"
	"    return smoothstep(1.02 - g, 1.45 - g, c + 0.1) * smoothstep(0.0, 0.03, is);\n"
	"}\n"

	/* Drops that stand: the slope of the nearest one in xy, how much of the pixel it has in z. */
	"vec3 stand(vec2 q, float cell, float is, float pixel, float own) {\n"
	"    vec2 p = q / cell;\n"
	"    vec2 c = floor(p);\n"
	"    vec3 best = vec3(0.0);\n"
	"    for (int j = -1; j <= 1; j++)\n"
	"        for (int i = -1; i <= 1; i++) {\n"
	"            vec2 g = c + vec2(i, j);\n"
	"            vec3 h = hash3(g + own + pane.w);\n"
	"            float r = (0.16 + 0.34 * h.z * h.z) * smoothstep(0.0, 1.0, (is * 1.5 - h.z * 0.4 - 0.05) * 2.2);\n"
	"            if (r <= 0.02) continue;\n"
	"            vec2 d = p - g - 0.2 - 0.6 * h.xy;\n"
	/* heavy ones hang down a little */
	"            d.y *= d.y > 0.0 ? 1.0 - 0.8 * r : 1.0;\n"
	"            d.x *= 1.0 + 0.25 * (hash3(g + 3.7).x - 0.5);\n"
	"            float k = length(d) / r;\n"
	"            float m = 1.0 - smoothstep(1.0 - pixel / (cell * r), 1.0 + pixel / (cell * r), k);\n"
	"            if (m > best.z) best = vec3(d / r, m);\n"
	"        }\n"
	"    return best;\n"
	"}\n"

	/* What runs: a drop at the head of a trail, along the way of the water. */
	"vec3 run(vec2 q, float is, float pixel) {\n"
	"    vec2 w = flow.xy;\n"
	"    vec2 p = vec2(dot(q, vec2(w.y, -w.x)), dot(q, w));\n"
	"    vec3 best = vec3(0.0);\n"
	"    for (int k = 0; k < 2; k++) {\n"
	"        float wide = k == 0 ? 0.034 : 0.021;\n"
	"        float lane = p.x / wide + float(k) * 0.5;\n"
	"        float c = floor(lane);\n"
	"        vec3 h = hash3(vec2(c, 17.0 + float(k)) + pane.w);\n"
	"        float far = 0.34 + 0.3 * h.y;\n"
	"        float s = (p.y - flow.z * (0.6 + 0.8 * h.x)) / far + h.z;\n"
	"        float turn = floor(s);\n"
	"        vec3 g = hash3(vec2(c, turn) + 5.1 + pane.w);\n"
	"        if (g.x > (is - 0.35) * 1.6) continue;\n"
	"        float a = (1.0 - fract(s)) * far;\n"       /* m behind the head */
	"        a -= 0.01;\n"
	"        float x = (fract(lane) - 0.5) * wide - (g.y - 0.5) * wide * 0.5 - 0.0022 * sin(p.y * 47.0 + g.z * 40.0) - 0.0012 * sin(p.y * 121.0 + g.x * 9.0);\n"
	"        float head = 0.0026 + 0.0014 * g.z;\n"
	"        float r = a < 0.0 ? head * sqrt(max(1.0 - a * a / (head * head), 0.0)) : mix(head, 0.0011, smoothstep(0.0, 0.03, a)) * (1.0 - smoothstep(0.5 * far, 0.8 * far, a));\n"
	"        if (r <= 1e-5) continue;\n"
	"        float m = 1.0 - smoothstep(r - pixel, r + pixel, abs(x));\n"
	"        float along = a < head ? (head - a) / head * 0.6 : 0.0;\n"
	"        if (m > best.z) best = vec3((x / r) * vec2(w.y, -w.x) + along * w, m);\n"
	"    }\n"
	"    return best;\n"
	"}\n"

	/* puts @c over what is in @to already */
	"void lay(inout vec4 to, vec3 c, float a) { to = vec4(c * a, a) + to * (1.0 - a); }\n"

	"void main() {\n"
	"    vec3 v = projection[3][3] > 0.5 ? toEye : normalize(eye - at);\n"
	"    vec3 n = normalize(up);\n"
	"    bool outside = flow.w > 0.5 ? dot(axisN, v) > 0.0 : spot.z > 0.0;\n"
	/* the narrow sides of the pane */
	"    if (abs(spot.z) < 0.5) discard;\n"
	"    vec3 o = spot.z * n;\n"
	"    if (dot(o, axisN) < 0.0) o = -o;\n"
	"    vec2 q = spot.xy;\n"
	"    vec2 uv = vec2(q.x / grid.z + 0.5, q.y / grid.w);\n"
	"    vec4 A = read_grid(uv, 0.0);\n"             /* fog, frost inside, water, frost */
	"    vec4 B = read_grid(uv, 1.0);\n"             /* ice, snow, dirt */
	"    if (A.x + A.y + A.z + A.w + B.x + B.y + B.z < 0.004) discard;\n"
	"    vec3 p = at - lightOrigin;\n"
	"    float pixel = max(length(fwidth(q)) * 0.7, 1e-5);\n"
	"    float half_wide = 0.5 * grid.z * mix(1.0, pane.x, clamp(uv.y, 0.0, 1.0)) / max(1.0, pane.x);\n"
	"    float edge = max(min(half_wide - abs(q.x), min(q.y, grid.w - q.y)), 0.0);\n"
	"    float rim = exp(-edge / 0.06);\n"

	/* All of it is white by the light that falls on it from both sides. */
	"    vec3 out_ = lrg_light_pbr(p, o, o, vec4(1.0), 0.0, 1.0, 1.0);\n"
	"    vec3 in_ = lrg_light_pbr(p, -o, -o, vec4(1.0), 0.0, 1.0, 1.0);\n"
	"    vec3 white = outside ? 0.72 * out_ + 0.18 * in_ : 0.42 * out_ + 0.45 * in_;\n"

	"    float cry = A.y + A.w > 0.01 ? crystals(q, pixel) : 0.0;\n"
	"    float cry2 = A.y > 0.01 && A.w > 0.01 ? crystals(q * vec2(-1.0, 1.0) + 3.1, pixel) : cry;\n"
	"    float grain = noise(q * 900.0);\n"
	"    grain = mix(grain, 0.5, smoothstep(0.0006, 0.002, pixel));\n"

	"    float fog = 1.0 - (1.0 - A.x) * (1.0 - A.x);\n"
	"    fog *= 0.93 + 0.07 * grain;\n"
	"    float rime = grown(A.y, cry2, rim) * 0.97;\n"
	"    vec3 frosty = white * vec3(0.90, 0.95, 1.0);\n"

	/* water and ice bend what is behind them */
	"    vec3 slope = vec3(0.0);\n"
	"    float film = 0.0;\n"
	"    if (A.z > 0.01) {\n"
	"        vec3 a = stand(q, 0.0085, A.z, pixel, 0.0);\n"
	"        vec3 b = stand(q + 0.013, 0.0042, A.z, pixel, 41.0);\n"
	"        vec3 r = run(q, A.z, pixel);\n"
	"        slope = r.z > 0.3 ? r : a.z > b.z ? a : b;\n"
	"        slope.z = max(r.z, max(a.z, b.z));\n"
	/* drops smaller than a pixel are a haze */
	"        float lost = smoothstep(0.0012, 0.005, pixel);\n"
	"        film = A.z * lost;\n"
	"        slope.z *= 1.0 - lost;\n"
	"    }\n"
	"    vec4 water = vec4(0.0);\n"
	"    float bent = max(slope.z, B.x * 0.95);\n"
	"    if (bent > 0.004) {\n"
	"        vec2 s = slope.xy * slope.z * 0.85;\n"
	"        if (B.x > slope.z) s = 0.5 * vec2(noise(q * 60.0) - 0.5, noise(q * 60.0 + 9.0) - 0.5) + 0.35 * vec2(noise(q * 170.0) - 0.5, noise(q * 170.0 + 4.0) - 0.5);\n"
	"        vec3 m = normalize(o + s.x * axisX + s.y * axisY);\n"
	"        vec3 d = outside ? refract(-v, m, 0.752) : refract(-v, -o, 0.752);\n"
	"        if (!outside) { vec3 e = refract(d, -m, 1.33); d = dot(e, e) > 0.5 ? e : reflect(d, m); }\n"
	"        vec3 seen;\n"
	"        vec3 face = outside ? m : -o;\n"
	"        float nv = clamp(abs(dot(face, v)), 0.0, 1.0);\n"
	"        float f = 0.02 + 0.98 * pow(1.0 - nv, 5.0);\n"
	"        if (pane.y > 0.5) seen = scene(clamp(on_screen(at + d * (outside ? pane.z : 6.0)), vec2(0.002), vec2(0.998)));\n"
	"        else seen = lrg_env_active() ? lrg_env_specular(d, d, 0.2) : lrg_to_linear(ambientColor);\n"
	/* the picture behind has no fog of this pane in it yet */
	"        if (outside) seen = mix(mix(seen, white * 0.80, fog * 0.92), frosty * (0.62 + 0.42 * cry2), rime);\n"
	/* the sun, as a point on the round side */
	"        vec3 l = -sunDirection;\n"
	"        float shine = outside ? pow(max(dot(reflect(-v, m), l), 0.0), 180.0) * 5.0 : pow(max(dot(d, l), 0.0), 60.0) * 1.2;\n"
	"        vec3 c = seen * (1.0 - f) * 0.97 + (lrg_env_active() ? lrg_env_specular(face, v, 0.1) : lrg_to_linear(ambientColor)) * f;\n"
	"        if (shine > 0.01) c += lrg_to_linear(sunColor) * shine * lrg_sun_shade(p, o);\n"
	/* the edge of a drop turns light away */
	"        c *= 1.0 - 0.35 * smoothstep(0.6, 1.0, length(slope.xy)) * slope.z;\n"
	"        water = vec4(c, bent);\n"
	"    }\n"

	/* from the far side to the near one */
	"    vec4 sum = vec4(0.0);\n"
	"    float frost = grown(A.w, cry, rim) * 0.97;\n"
	"    float lumps = noise(q * 45.0) * 0.6 + noise(q * 130.0) * 0.4;\n"
	"    float snow = smoothstep(0.32, 0.60, B.y + 0.28 * (lumps - 0.5));\n"
	"    float dirt = (1.0 - (1.0 - B.z) * (1.0 - B.z)) * (0.45 + 0.75 * noise(q * 38.0) * noise(q * 7.0 + 2.0) + 0.25 * grain);\n"
	/* a film of dirt is thicker in the corners, where no blade and no hand comes */
	"    dirt = clamp(dirt * (0.8 + 0.5 * rim), 0.0, 0.9);\n"
	"    vec3 earth = white * vec3(0.33, 0.28, 0.21);\n"
	"    for (int k = 0; k < 7; k++) {\n"
	"        int w = outside ? k : 6 - k;\n"
	"        if (w == 0) lay(sum, white * 0.80, fog * 0.92);\n"
	"        else if (w == 1) lay(sum, frosty * (0.62 + 0.42 * cry2), rime);\n"
	"        else if (w == 2) { lay(sum, water.rgb, water.a); lay(sum, white * 0.55, film * 0.30); }\n"
	/* from inside the light comes through it: the thick feathers are the dark ones */
	"        else if (w == 3) lay(sum, frosty * (outside ? 0.62 + 0.42 * cry : 0.82 - 0.50 * cry), frost);\n"
	"        else if (w == 4) lay(sum, frosty * (0.7 + 0.2 * grain), B.x * (0.22 + 0.25 * smoothstep(0.62, 0.8, noise(q * 95.0))));\n"
	"        else if (w == 5) lay(sum, white * (0.80 + 0.20 * lumps), snow);\n"
	"        else lay(sum, earth, dirt);\n"
	"    }\n"
	"    if (sum.a < 0.003) discard;\n"
	"    vec3 c = sum.rgb / sum.a;\n"
	"    c = mix(c, lrg_to_linear(lrg_fog_color(p)), lrg_fog_amount(p));\n"
	"    finalColor = vec4((outputLinear != 0 ? c : lrg_to_display(c)) * sum.a, sum.a);\n"
	"}\n";
