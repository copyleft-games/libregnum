/* lrg-glass-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LRG_GLASS_GLSL: the lit shader's second main, for materials with a
 * transmission (#LrgMaterial:transmission) while a render quality has
 * `glass` on.  It comes after the lit library in a program of its own
 * (lrg_light_set_get_glass_shader_private()), so what is not glass pays
 * nothing for it.
 *
 * What is reflected is what the lit library finds for a black surface with
 * the glass's index of refraction: lights, screen, probes and environment.
 * What lies behind is read from a copy of the picture taken just before
 * the draw (lrgGlassMap, with mipmaps when the glass is rough):
 *
 * - a thin wall lets the light straight through, tinted once by the base
 *   colour, and reflects on both of its sides;
 * - the boundary of a thick body bends it by the index of refraction over
 *   lrgGlassView.w (the thickness of the body, from its bounds), and again
 *   where it leaves a round one, tints it
 *   by the base colour and absorbs it over the way inside;
 * - a rough surface spreads it by the distance between the glass and what
 *   is behind it.
 *
 * lrgGlass = (transmission, index of refraction, 1 for a thin wall,
 * attenuation distance or 0); lrgGlassTint = attenuation colour (display);
 * lrgGlassView = (width and height of the picture, its coarsest useful
 * mip level, thickness); lrgGlassProj = the view projection of the draw.
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#define LRG_GLASS_GLSL \
	"uniform vec4 lrgGlass;\n" \
	"uniform vec3 lrgGlassTint;\n" \
	"uniform sampler2D lrgGlassMap;\n" \
	"uniform vec4 lrgGlassView;\n" \
	"uniform mat4 lrgGlassProj;\n" \
	"vec3 lrg_glass_behind(vec2 uv, float spread) {\n" \
	"    if (spread < 0.75 || lrgGlassView.z <= 0.0) return lrg_to_linear(textureLod(lrgGlassMap, uv, 0.0).rgb);\n" \
	/* mip levels alone look like tiles: a disc of eight, turned per pixel */ \
	"    float lod = clamp(log2(spread) - 0.5, 0.0, lrgGlassView.z);\n" \
	"    float turn = 6.2831853 * lrg_screen_noise(3.0);\n" \
	"    vec3 sum = vec3(0.0);\n" \
	"    for (int i = 0; i < 8; i++) {\n" \
	"        float a = turn + 2.39996323 * float(i);\n" \
	"        vec2 o = vec2(cos(a), sin(a)) * (sqrt((float(i) + 0.5) / 8.0) * spread);\n" \
	"        sum += lrg_to_linear(textureLod(lrgGlassMap, clamp(uv + o / lrgGlassView.xy, vec2(0.0), vec2(1.0)), lod).rgb);\n" \
	"    }\n" \
	"    return sum / 8.0;\n" \
	"}\n" \
	"vec2 lrg_glass_uv(vec3 p) {\n" \
	"    vec4 q = lrgGlassProj * vec4(p, 1.0);\n" \
	"    return clamp(q.xy / max(q.w, 1e-4) * 0.5 + 0.5, vec2(0.001), vec2(0.999));\n" \
	"}\n" \
	"vec4 lrg_glass_shade(vec3 p, vec3 normal, vec2 uv, vec4 vcol) {\n" \
	"    float nlen = length(normal);\n" \
	"    vec3 ng = nlen > 0.0 ? normal / nlen : vec3(0.0, 1.0, 0.0);\n" \
	"    LrgSurface s = lrg_surface(p, ng, uv, vcol);\n" \
	"    vec3 dv = mapCamera - p;\n" \
	"    float dist = max(length(dv), 1e-4);\n" \
	"    vec3 v = dv / dist;\n" \
	"    if (dot(ng, v) < 0.0) { ng = -ng; s.normal = -s.normal; }\n" \
	"    bool thin = lrgGlass.z > 0.5;\n" \
	"    if (lrgWetOn != 0 && lrgWetTake.z > 0.0) {\n" \
	"        LrgSurface w = s;\n" \
	"        vec3 coat = ng;\n" \
	"        lrg_wet_surface(p, 0.5, w, coat);\n" \
	"        s.normal = w.normal;\n" \
	"    }\n" \
	"    float open = clamp(lrgGlass.x * (1.0 - s.metallic), 0.0, 1.0);\n" \
	"    vec3 n = s.normal;\n" \
	"    float nv = max(dot(n, v), 1e-3);\n" \
	"    float f0 = (lrgGlass.y - 1.0) / (lrgGlass.y + 1.0);\n" \
	"    f0 *= f0;\n" \
	"    float F = f0 + (1.0 - f0) * pow(max(1.0 - nv, 0.0), 5.0);\n" \
	"    float sides = thin ? 2.0 / (1.0 + F) : 1.0;\n" \
	"    vec3 body = s.albedo.rgb * (1.0 - open);\n" \
	"    vec3 lit = lrg_light_pbr_ex(p, ng, n, v, vec4(body, 1.0), s.metallic, s.roughness, s.occlusion);\n" \
	"    lit = lit * sides + s.emission;\n" \
	"    vec3 through = vec3(0.0);\n" \
	"    if (open > 0.0) {\n" \
	"        vec2 here = gl_FragCoord.xy / lrgGlassView.xy;\n" \
	"        vec2 at = here;\n" \
	"        vec3 tint = s.albedo.rgb;\n" \
	"        float gap = 0.5;\n" \
	"        if (!thin) {\n" \
	"            vec3 r = refract(-v, n, 1.0 / max(lrgGlass.y, 1.0));\n" \
	"            float way = lrgGlassView.w * clamp(-dot(r, ng), 0.2, 1.0);\n" \
	/* it leaves the way it came through flat sides, and is bent once more by
	 * round ones: how round is what the normal says */ \
	"            float curve = length(fwidth(ng)) / max(length(fwidth(p)), 1e-6);\n" \
	"            vec3 out2 = normalize(-v + (r + v) * (2.0 * clamp(curve * way, 0.0, 1.0)));\n" \
	"            if (lrgScreenOn != 0) gap = clamp(textureLod(lrgScreenAux, here, 0.0).g - 1.0 / gl_FragCoord.w, 0.0, 50.0);\n" \
	"            at = lrg_glass_uv(p + r * way + out2 * max(gap - way, 0.0));\n" \
	"            if (lrgGlass.w > 0.0) tint *= pow(max(lrg_to_linear(lrgGlassTint), vec3(1e-4)), vec3(way / lrgGlass.w));\n" \
	"        } else if (n != ng) {\n" \
	/* a wavy pane: what the bent surface shifts at arm's length */ \
	"            at = lrg_glass_uv(p - v * 0.3 + (ng - n) * (0.3 * (lrgGlass.y - 1.0)));\n" \
	"        }\n" \
	"        if (lrgScreenOn != 0) {\n" \
	"            float z = 1.0 / gl_FragCoord.w;\n" \
	/* what stands in front of the glass is not behind it */ \
	"            if (at != here && textureLod(lrgScreenAux, at, 0.0).g < z * 0.995) at = here;\n" \
	"            gap = max(textureLod(lrgScreenAux, at, 0.0).g - z, 0.0);\n" \
	"        }\n" \
	"        float rough = clamp(s.roughness, 0.0, 1.0);\n" \
	"        float cone = rough * rough * 0.7 * gap / (dist + gap);\n" \
	"        through = lrg_glass_behind(at, rough > 0.08 ? cone * lrgGlassView.y : 0.0)\n" \
	"                  * tint * (open * (thin ? (1.0 - F) / (1.0 + F) : 1.0 - F));\n" \
	"    }\n" \
	/* the fog behind is in the picture already */ \
	"    float haze = lrg_fog_amount(p);\n" \
	"    vec3 fog = lrg_to_linear(fogColor.rgb) * (1.0 - open);\n" \
	"    vec3 col = lrg_to_display(mix(lit, fog, haze) + through);\n" \
	"    if (outputLinear != 0) col = lrg_to_linear(col);\n" \
	"    return vec4(col, s.albedo.a);\n" \
	"}\n"
