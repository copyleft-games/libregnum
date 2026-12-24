/* lrg-voxel-surface-glsl-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the lit shader does with the surfaces of voxel worlds (0.36): blocks
 * that emit light shine brighter than white, and rain wets what stands
 * under the open sky.  LrgVoxelRenderer sets the uniforms around its own
 * draws (surface_begin()), so nothing else drawn with the light set sees
 * any of it.
 *
 * Internal; not installed, not scanned.
 */

#pragma once

/* bits of lrgVoxOn */
#define LRG_VOXEL_SURFACE_GLOW    (1)
#define LRG_VOXEL_SURFACE_WET     (2)
#define LRG_VOXEL_SURFACE_RIPPLES (4)
#define LRG_VOXEL_SURFACE_MIRROR  (8)

/* The texture unit of lrgVoxMap: raylib's BRDF map, which the lit shader has
 * no use for.  Where the hooks take that unit (a driver with 16) there is no
 * wetness: the sampler is not in the shader either (spare_samplers). */
#define LRG_VOXEL_SURFACE_UNIT (10)

/*
 * LRG_VOXEL_SURFACE_GLSL, after LRG_WET_GLSL (it uses its hash and the noise
 * of the clouds):
 *
 * lrgVoxMap      N x N columns of the world, wrapped round (the column (x, z)
 *                at x mod N, z mod N): r the height rain falls on, g the
 *                packed colour of the block there; below them one texel for
 *                each tile: r how much water it takes, g how well puddles
 *                stand on it
 * lrgVoxState    glow, wetness, puddles, rain
 * lrgVoxPlace    the voxel at the origin of the draw space, x and z folded
 *                into 0 .. 1024 (which every N and the noise divide), and
 *                the voxels in a unit
 * lrgVoxSize     N, how far from the eye the map reaches, seconds, the most
 *                of the mirrored picture
 * lrgVoxZenith, lrgVoxHorizon   the sky a puddle mirrors, linear
 *
 * Everything is snapped to sixteenths of a voxel, the grid of the textures:
 * a puddle with a smooth outline looks like it belongs to another game.
 */
#define LRG_VOXEL_SURFACE_GLSL \
	"uniform int lrgVoxOn;\n" \
	"uniform sampler2D lrgVoxMap;\n" \
	"uniform vec4 lrgVoxState;\n" \
	"uniform vec4 lrgVoxPlace;\n" \
	"uniform vec4 lrgVoxSize;\n" \
	"uniform vec3 lrgVoxZenith;\n" \
	"uniform vec3 lrgVoxHorizon;\n" \
	"vec2 lrg_vox_column(vec2 v) {\n" \
	"    return texelFetch(lrgVoxMap, ivec2(mod(floor(v), lrgVoxSize.x)), 0).rg;\n" \
	"}\n" \
	/* one ring in each cell, spreading and fading, as a slope */ \
	"vec2 lrg_vox_ring(vec2 at, float t) {\n" \
	"    vec2 id = floor(at);\n" \
	"    vec3 h = lrg_wet_hash(mod(id, 1024.0));\n" \
	"    float beat = t * 0.9 + h.x;\n" \
	"    float age = fract(beat);\n" \
	"    h = lrg_wet_hash(mod(id, 1024.0) + 7.0 * mod(floor(beat), 64.0));\n" \
	"    if (h.z > 0.25 + 0.75 * lrgVoxState.w) return vec2(0.0);\n" \
	"    vec2 d = at - id - 0.3 - 0.4 * h.xy;\n" \
	"    float l = length(d);\n" \
	"    float off = l - 0.3 * age;\n" \
	"    if (l < 1e-3 || abs(off) > 0.09) return vec2(0.0);\n" \
	"    return d / l * sin(off * 70.0) * (1.0 - age) * (1.0 - abs(off) / 0.09);\n" \
	"}\n" \
	/* what a puddle at @q (voxels) mirrors along @r: the sky, or the first
	 * column of the map in the way */ \
	"vec3 lrg_vox_mirror(vec3 q, vec3 r) {\n" \
	"    vec3 sky = mix(lrgVoxHorizon, lrgVoxZenith, sqrt(clamp(r.y, 0.0, 1.0)));\n" \
	"    if ((lrgVoxOn & 8) == 0) return sky;\n" \
	/* from column to column, so that no wall is stepped over; the ray rises,
	 * so it is lowest where it enters one */ \
	"    vec2 cell = floor(q.xz);\n" \
	"    vec2 way = vec2(r.x < 0.0 ? -1.0 : 1.0, r.z < 0.0 ? -1.0 : 1.0);\n" \
	"    vec2 per = 1.0 / max(abs(r.xz), vec2(1e-4));\n" \
	"    vec2 next = (max(way, 0.0) - (q.xz - cell) * way) * per;\n" \
	"    for (int i = 0; i < 48; i++) {\n" \
	"        float t;\n" \
	"        if (next.x < next.y) { t = next.x; next.x += per.x; cell.x += way.x; }\n" \
	"        else { t = next.y; next.y += per.y; cell.y += way.y; }\n" \
	"        if (r.y * t > 64.0) break;\n" \
	"        vec2 c = lrg_vox_column(cell);\n" \
	"        if (q.y + r.y * t < c.x) {\n" \
	"            float g = c.y;\n" \
	"            vec3 col = vec3(floor(g / 65536.0), mod(floor(g / 256.0), 256.0), mod(g, 256.0)) / 255.0;\n" \
	"            vec3 lit = lrg_to_linear(ambientColor) + 0.3 * lrg_to_linear(sunColor);\n" \
	"            return mix(lrg_to_linear(col) * lit, sky, smoothstep(30.0, 46.0, float(i)));\n" \
	"        }\n" \
	"    }\n" \
	"    return sky;\n" \
	"}\n" \
	"void lrg_voxel_wet(vec3 p, vec3 ng, vec3 v, vec2 take, inout LrgSurface s) {\n" \
	"    vec3 q = p * lrgVoxPlace.w + lrgVoxPlace.xyz;\n" \
	"    vec2 away = abs(p.xz - mapCamera.xz) * lrgVoxPlace.w;\n" \
	"    float far = max(away.x, away.y);\n" \
	/* walls are as open as the column in front of them; far off the meshes
	 * are coarser than the map, which forgives them a block or two */ \
	"    vec2 front = q.xz + ng.xz * 0.25;\n" \
	"    float slack = 0.07 + 2.0 * clamp((far - 48.0) / 32.0, 0.0, 1.0);\n" \
	"    if (far < lrgVoxSize.y && q.y + slack < lrg_vox_column(front).x) return;\n" \
	"    vec3 g = (floor(q * 16.0 + 0.01) + 0.5) / 16.0;\n" \
	"    bool ground = ng.y > 0.9;\n" \
	/* it dries in patches */ \
	"    float patches = lrg_cloud_noise(ground ? g.xz : vec2(g.x + g.z, g.y));\n" \
	"    float wet = clamp(lrgVoxState.y * 1.5 - 0.5 * patches, 0.0, 1.0) * take.x * (ground ? 1.0 : 0.6);\n" \
	"    s.albedo.rgb *= mix(1.0, 0.40, wet);\n" \
	"    s.roughness = mix(s.roughness, min(s.roughness, 0.45), wet);\n" \
	"    if (!ground || take.y <= 0.0 || lrgVoxState.z <= 0.0) return;\n" \
	/* low places fill first; water runs off where the ground ends */ \
	"    float low = 0.62 * lrg_cloud_noise(g.xz * 0.25) + 0.38 * lrg_cloud_noise(g.xz + 11.0);\n" \
	"    float depth = lrgVoxState.z * take.y * 0.53 + 0.02 - low;\n" \
	"    if (depth <= -0.08) return;\n" \
	"    if (far < lrgVoxSize.y) {\n" \
	"        vec2 f = fract(g.xz);\n" \
	"        float edge = 1.0;\n" \
	"        if (lrg_vox_column(q.xz + vec2(1.0, 0.0)).x < q.y - 0.2) edge = min(edge, 1.0 - f.x);\n" \
	"        if (lrg_vox_column(q.xz - vec2(1.0, 0.0)).x < q.y - 0.2) edge = min(edge, f.x);\n" \
	"        if (lrg_vox_column(q.xz + vec2(0.0, 1.0)).x < q.y - 0.2) edge = min(edge, 1.0 - f.y);\n" \
	"        if (lrg_vox_column(q.xz - vec2(0.0, 1.0)).x < q.y - 0.2) edge = min(edge, f.y);\n" \
	"        depth -= 0.3 * (1.0 - smoothstep(0.1, 0.5, edge));\n" \
	"    }\n" \
	"    if (depth <= 0.0) {\n" \
	"        s.albedo.rgb *= mix(1.0, 0.75, smoothstep(-0.08, 0.0, depth) * (1.0 - wet));\n" \
	"        return;\n" \
	"    }\n" \
	"    vec3 n = vec3(0.0, 1.0, 0.0);\n" \
	"    if ((lrgVoxOn & 4) != 0 && lrgVoxState.w > 0.0 && far < 24.0) {\n" \
	"        vec2 d = lrg_vox_ring(q.xz * 1.7, lrgVoxSize.z) + lrg_vox_ring(q.zx * 2.3 + 5.3, lrgVoxSize.z * 1.1).yx;\n" \
	"        d *= 0.16 * (1.0 - smoothstep(12.0, 24.0, far));\n" \
	"        n = normalize(vec3(-d.x, 1.0, -d.y));\n" \
	"    }\n" \
	/* more of a mirror than water is from above, or nobody would see it */ \
	"    float k = pow(1.0 - max(dot(n, v), 0.0), 4.0);\n" \
	"    float mirror = (0.10 + 0.90 * k) * lrgVoxSize.w * smoothstep(0.0, 0.04, depth);\n" \
	"    vec3 r = reflect(-v, n);\n" \
	"    r.y = max(r.y, 0.02);\n" \
	"    s.albedo.rgb *= (1.0 - mirror) * 0.62;\n" \
	"    s.normal = n;\n" \
	"    s.roughness = 0.27;\n" \
	"    s.metallic = 0.0;\n" \
	"    s.emission += mirror * lrg_vox_mirror(vec3(q.x, q.y + 0.02, q.z), normalize(r));\n" \
	"}\n" \
	"void lrg_voxel_surface(vec3 p, vec3 ng, vec3 v, inout LrgSurface s) {\n" \
	"    if (lrgAlbedoGlow > 0.0) {\n" \
	/* the bright parts of its picture shine, not the socket it stands on */ \
	"        float m = max(s.albedo.r, max(s.albedo.g, s.albedo.b));\n" \
	"        s.emission += s.albedo.rgb * (lrgAlbedoGlow * lrgVoxState.x * smoothstep(0.16, 0.70, m));\n" \
	"        return;\n" \
	"    }\n" \
	"    if ((lrgVoxOn & 2) == 0 || albedoArrayOn == 0 || ng.y < -0.5) return;\n" \
	"    int side = int(lrgVoxSize.x);\n" \
	"    int tile = int(lrgAlbedoLayer);\n" \
	"    vec2 take = texelFetch(lrgVoxMap, ivec2(tile % side, side + tile / side), 0).rg;\n" \
	"    if (take.x > 0.0 || take.y > 0.0) lrg_voxel_wet(p, ng, v, take, s);\n" \
	"}\n"
