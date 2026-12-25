/* lrg-liquid-viscous-glsl.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The programs of lrg-liquid-viscous.c for the graphics card, which do what the
 * functions there do.  Not installed.
 */

#pragma once

#define VISCOUS_COMMON \
	"uniform ivec3 n;\n" \
	"int at(ivec3 c) { return c.x + (n.x + 1) * (c.y + (n.y + 1) * c.z); }\n" \
	"bool inside(ivec3 c) { return all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, n)); }\n" \
	"const ivec3 axis[3] = ivec3[3](ivec3(1, 0, 0), ivec3(0, 1, 0), ivec3(0, 0, 1));\n"

/* The numbers of a group of nodes added up, for the next to add. */
#define VISCOUS_SUMS \
	"layout(std430, binding = 7) buffer Sums { vec4 sum[]; };\n" \
	"shared vec4 part[64];\n" \
	"void add_up(vec4 mine) {\n" \
	"	uint k = gl_LocalInvocationIndex;\n" \
	"	part[k] = mine;\n" \
	"	memoryBarrierShared();\n" \
	"	barrier();\n" \
	"	for (uint h = 32u; h > 0u; h >>= 1) {\n" \
	"		if (k < h) part[k] += part[k + h];\n" \
	"		memoryBarrierShared();\n" \
	"		barrier();\n" \
	"	}\n" \
	"	if (k == 0u) sum[gl_WorkGroupID.x + 256u * gl_WorkGroupID.y] = part[0];\n" \
	"}\n"

#define VISCOUS_SHARE \
	"float share(float here, float there) { here = min(here, 1.0); there = min(there, 1.0); return clamp((here - 0.5) / max(here - there, 1e-3), 0.25, 1.0); }\n"

/* How it stands, and which blocks of 4 x 4 x 4 nodes hold liquid: only these
 * are called for. */
#define VISCOUS_LISTED \
	"layout(std430, binding = 6) readonly buffer State {\n" \
	"	uvec4 grid;\n" \
	"	uvec4 one;\n" \
	"	float alpha; float beta; float gamma; float enough;\n" \
	"	int rounds; int done; float error; int count;\n" \
	"	uint list[];\n" \
	"};\n" \
	"ivec3 node() {\n" \
	"	uint k = gl_WorkGroupID.x + 256u * gl_WorkGroupID.y;\n" \
	"	if (k >= uint(count)) return ivec3(1 << 20);\n" \
	"	uint g = list[k];\n" \
	"	return 4 * ivec3(int(g & 1023u), int((g >> 10) & 1023u), int(g >> 20)) + ivec3(gl_LocalInvocationID);\n" \
	"}\n"

#define VISCOUS_FIND \
	"layout(std430, binding = 7) buffer State {\n" \
	"	uvec4 grid;\n" \
	"	uvec4 one;\n" \
	"	float alpha; float beta; float gamma; float enough;\n" \
	"	int rounds; int done; float error; int count;\n" \
	"	uint list[];\n" \
	"};\n" \
	"shared uint used;\n" \
	"void list_up(bool mine) {\n" \
	"	if (mine) atomicOr(used, 1u);\n" \
	"	memoryBarrierShared();\n" \
	"	barrier();\n" \
	"	uvec3 g = uvec3(gl_WorkGroupID);\n" \
	"	if (gl_LocalInvocationIndex == 0u && used != 0u) list[atomicAdd(count, 1)] = g.x | (g.y << 10) | (g.z << 20);\n" \
	"}\n"

/* apply_at() */
#define VISCOUS_RUB \
	"vec3 rub(ivec3 c, int i, vec3 m) {\n" \
	"	vec3 f = vec3(0.0);\n" \
	"	int X = 1;\n" \
	"	int Y = n.x + 1;\n" \
	"	int Z = Y * (n.y + 1);\n" \
	"	vec4 h = hold[i];\n" \
	"	vec3 v = V(i);\n" \
	"	vec3 xm = c.x > 0 ? V(i - X) : vec3(0.0);\n" \
	"	vec3 ym = c.y > 0 ? V(i - Y) : vec3(0.0);\n" \
	"	vec3 zm = c.z > 0 ? V(i - Z) : vec3(0.0);\n" \
	"	vec3 xp = V(i + X);\n" \
	"	vec3 yp = V(i + Y);\n" \
	"	vec3 zp = V(i + Z);\n" \
	"	float yz = h.y * (v.y - zm.y + v.z - ym.z);\n" \
	"	float xz = h.z * (v.x - zm.x + v.z - xm.z);\n" \
	"	float xy = h.w * (v.x - ym.x + v.y - xm.y);\n" \
	"	vec4 hx = hold[i + X];\n" \
	"	vec4 hy = hold[i + Y];\n" \
	"	vec4 hz = hold[i + Z];\n" \
	"	if (m.x > 0.0) {\n" \
	"		float up = hy.w * (yp.x - v.x + yp.y - V(i + Y - X).y);\n" \
	"		float on = hz.z * (zp.x - v.x + zp.z - V(i + Z - X).z);\n" \
	"		f.x = m.x * v.x - 2.0 * (h.x * (xp.x - v.x) - hold[i - X].x * (v.x - xm.x)) - (up - xy) - (on - xz);\n" \
	"	}\n" \
	"	if (m.y > 0.0) {\n" \
	"		float up = hx.w * (xp.x - V(i + X - Y).x + xp.y - v.y);\n" \
	"		float on = hz.y * (zp.y - v.y + zp.z - V(i + Z - Y).z);\n" \
	"		f.y = m.y * v.y - 2.0 * (h.x * (yp.y - v.y) - hold[i - Y].x * (v.y - ym.y)) - (up - xy) - (on - yz);\n" \
	"	}\n" \
	"	if (m.z > 0.0) {\n" \
	"		float up = hx.z * (xp.x - V(i + X - Z).x + xp.z - v.z);\n" \
	"		float on = hy.y * (yp.y - V(i + Y - Z).y + yp.z - v.z);\n" \
	"		f.z = m.z * v.z - 2.0 * (h.x * (zp.z - v.z) - hold[i - Z].x * (v.z - zm.z)) - (up - xz) - (on - yz);\n" \
	"	}\n" \
	"	return f;\n" \
	"}\n"

/* How thick, how heavy and how full each cell is. */
static const gchar viscous_cells_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 3) readonly buffer Cells { vec4 cell[]; };\n"
	"layout(std430, binding = 6) readonly buffer Mix { vec4 blend[]; };\n"
	"layout(std430, binding = 0) writeonly buffer Tight { vec4 tight[]; };\n"
	"layout(std430, binding = 7) readonly buffer Fill { vec4 even[]; };\n"
	"layout(std430, binding = 2) buffer Pressures { float p[]; };\n"
	"layout(std430, binding = 1) readonly buffer Hold { vec4 hold[]; };\n"
	"uniform float most;\n"
	"uniform float speed;\n"
	"uniform int again;\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	float full = inside(c) && cell[i].z > 0.5 && cell[i].w > 0.0 ? min(max(cell[i].w, even[i].x), 1.0) : 0.0;\n"
	"	/* what melts lets go of the pressure that friction alone made in it */\n"
	"	float thick = clamp(again == 0 ? blend[i].z : full > 0.0 ? hold[i].x / full : 0.0, 1e-12, 6e5);\n"
	"	int was = 2 * (n.x + 1) * (n.y + 1) * (n.z + 1) + i;\n"
	"	if (full > 0.0 && full * thick < 0.3 * p[was]) p[i] *= full * thick / p[was];\n"
	"	if (full > 0.0) p[was] = full * thick;\n"
	"	/* and none has more than depth and speed make of it, and friction */\n"
	"	p[i] = clamp(p[i], -most - 8.0 * min(thick, 1e3) * speed, most + 8.0 * min(thick, 1e3) * speed);\n"
	"	tight[i] = vec4(full * thick, full * blend[i].y, full, full / thick);\n"
	"}\n";

/* What edges and faces hold; an edge in a wall gives it to the faces. */
static const gchar viscous_edges_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) readonly buffer Tight { vec4 tight[]; };\n"
	"layout(std430, binding = 1) writeonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 2) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 3) writeonly buffer Mass { vec4 mass[]; };\n"
	"layout(std430, binding = 4) writeonly buffer Wall { vec4 wall[]; };\n"
	"layout(std430, binding = 5) writeonly buffer Own { vec4 own[]; };\n"
	"const ivec2 other[3] = ivec2[3](ivec2(1, 2), ivec2(0, 2), ivec2(0, 1));\n"
	"bool shut(ivec3 c, int a) { return (int(u[at(c)].w) & (8 << a)) != 0; }\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	int bits = int(u[i].w);\n"
	"	vec4 h = vec4(tight[i].x, 0.0, 0.0, 0.0);\n"
	"	vec4 m = vec4(0.0);\n"
	"	vec4 w = vec4(0.0);\n"
	"	vec4 o = vec4(0.0);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		int a = other[k].x;\n"
	"		int b = other[k].y;\n"
	"		if (inside(c) && c[a] > 0 && c[b] > 0) {\n"
	"			ivec3 aa = c - axis[a];\n"
	"			ivec3 bb = c - axis[b];\n"
	"			if (!(shut(c, a) && shut(bb, a)) && !(shut(c, b) && shut(aa, b))) {\n"
	"				vec4 s = tight[i] + tight[at(aa)] + tight[at(bb)] + tight[at(aa - axis[b])];\n"
	"				if (s.z > 0.0) h[1 + k] = 0.25 * s.z * s.z / s.w;\n"
	"			}\n"
	"		}\n"
	"		if (!inside(c) || c[k] == 0 || (bits & (8 << k)) != 0) continue;\n"
	"		vec4 t = 0.5 * (tight[i] + tight[at(c - axis[k])]);\n"
	"		float held = 0.0;\n"
	"		float pull = 0.0;\n"
	"		for (int e = 0; e < 4; e++) {\n"
	"			int d = other[k][e >> 1];\n"
	"			bool up = (e & 1) == 1;\n"
	"			ivec3 edge = up ? c + axis[d] : c;\n"
	"			float speed = 0.0;\n"
	"			if (up ? c[d] + 1 < n[d] : c[d] > 0) {\n"
	"				ivec3 f = up ? c + axis[d] : c - axis[d];\n"
	"				if (!shut(edge, d) || !shut(edge - axis[k], d)) continue;\n"
	"				if (shut(f, k)) speed = u[at(f)][k];\n"
	"			}\n"
	"			held += 2.0 * t.x;\n"
	"			pull += 2.0 * t.x * speed;\n"
	"		}\n"
	"		o[k] = (bits & (1 << k)) != 0 ? max(t.y, 1e-3) : 1e-5;\n"
	"		m[k] = o[k] + held;\n"
	"		w[k] = pull;\n"
	"	}\n"
	"	hold[i] = h;\n"
	"	mass[i] = m;\n"
	"	wall[i] = w;\n"
	"	own[i] = o;\n"
	"}\n";

static const gchar viscous_diagonal_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 1) readonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 3) buffer Mass { vec4 mass[]; };\n"
	"layout(std430, binding = 4) writeonly buffer Diagonal { vec4 diagonal[]; };\n"
	VISCOUS_FIND
	"void main() {\n"
	"	if (gl_LocalInvocationIndex == 0u) used = 0u;\n"
	"	memoryBarrierShared();\n"
	"	barrier();\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	bool mine = false;\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"	int i = at(c);\n"
	"	vec4 m = mass[i];\n"
	"	vec4 d = vec4(0.0);\n"
	"	vec4 h = hold[i];\n"
	"	if (inside(c)) {\n"
	"		vec4 x = hold[at(c + axis[0])];\n"
	"		vec4 y = hold[at(c + axis[1])];\n"
	"		vec4 z = hold[at(c + axis[2])];\n"
	"		if (m.x > 0.0) d.x = 1.0 / (m.x + 2.0 * (h.x + hold[i - 1].x) + h.w + y.w + h.z + z.z);\n"
	"		if (m.y > 0.0) d.y = 1.0 / (m.y + 2.0 * (h.x + hold[at(c - axis[1])].x) + h.w + x.w + h.y + z.y);\n"
	"		if (m.z > 0.0) d.z = 1.0 / (m.z + 2.0 * (h.x + hold[at(c - axis[2])].x) + h.z + x.z + h.y + y.y);\n"
	"	}\n"
	"	/* air that touches no liquid is left out */\n"
	"	for (int a = 0; a < 3; a++) if (m[a] * d[a] > 0.99999) { m[a] = 0.0; d[a] = 0.0; }\n"
	"	mass[i] = m;\n"
	"	diagonal[i] = d;\n"
	"	mine = d.x + d.y + d.z > 0.0 || h.x + h.y + h.z + h.w > 0.0;\n"
	"	}\n"
	"	list_up(mine);\n"
	"}\n";

/* What is left of the forces at first, with the squares of it, of speeds and masses. */
static const gchar viscous_start_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 1) readonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Rest { vec4 r[]; };\n"
	"layout(std430, binding = 3) readonly buffer Mass { vec4 mass[]; };\n"
	"layout(std430, binding = 4) readonly buffer Wall { vec4 wall[]; };\n"
	"layout(std430, binding = 5) readonly buffer Own { vec4 own[]; };\n"
	VISCOUS_LISTED
	VISCOUS_SUMS
	"#define V(k) u[k].xyz\n"
	VISCOUS_RUB
	"void main() {\n"
	"	ivec3 c = node();\n"
	"	vec4 s = vec4(0.0);\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"		int i = at(c);\n"
	"		vec3 m = mass[i].xyz;\n"
	"		vec3 left = vec3(0.0);\n"
	"		if (m.x + m.y + m.z > 0.0) {\n"
	"			vec3 o = own[i].xyz;\n"
	"			left = (o * u[i].xyz + wall[i].xyz - rub(c, i, m)) * vec3(greaterThan(m, vec3(0.0)));\n"
	"			s = vec4(0.0, dot(left, left), dot(o * u[i].xyz, o * u[i].xyz), dot(o, o));\n"
	"		}\n"
	"		r[i] = vec4(left, 0.0);\n"
	"	}\n"
	"	add_up(s);\n"
	"}\n";

/* Nowhere to go, for the nodes that are left out. */
static const gchar viscous_clear_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) writeonly buffer Way { vec4 z[]; };\n"
	"layout(std430, binding = 1) writeonly buffer Ahead { vec4 p[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Second { vec4 q[]; };\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	z[at(c)] = p[at(c)] = q[at(c)] = vec4(0.0);\n"
	"}\n";

/* How many blocks there are to call. */
static const gchar viscous_count_glsl[] =
	"layout(local_size_x = 1) in;\n"
	"layout(std430, binding = 7) buffer State {\n"
	"	uvec4 grid;\n"
	"	uvec4 one;\n"
	"	float alpha; float beta; float gamma; float enough;\n"
	"	int rounds; int done; float error; int count;\n"
	"};\n"
	"void main() {\n"
	"	/* one.w: some of it meets air */\n"
	"	uint k = uint(count);\n"
	"	grid = k > 0u ? uvec4(k < 256u ? k : 256u, (k + 255u) / 256u, 1u, 0u) : uvec4(0u);\n"
	"	one.xyz = uvec3(1u);\n"
	"	rounds = 0;\n"
	"	done = k > 0u ? 0 : 1;\n"
	"	alpha = beta = gamma = error = 0.0;\n"
	"}\n";

/* What friction inside of a block of 4 x 4 x 4 nodes makes of the forces left
 * over, by a few rounds of Chebyshev's that no other block has to wait for.  It
 * is a better guess of where to go than each node alone has, and halves the
 * rounds that all of them take part in.  No number of the block's equations by
 * their diagonal is larger than 4: an edge holds four speeds, (a - b + c - d)2
 * is at most 4 (a2 + b2 + c2 + d2).  So the guess is always one downhill. */
#define VISCOUS_BLOCK \
	"#ifdef BLOCKS\n" \
	"layout(std430, binding = 8) readonly buffer Tight { vec4 hold[]; };\n" \
	"shared vec4 zb[216];\n" \
	"shared vec4 hb[216];\n" \
	"vec3 guess(vec3 r, vec3 d, vec4 h) {\n" \
	"	const float middle = 0.5 * (4.0 + LEAST);\n" \
	"	const float reach = 0.5 * (4.0 - LEAST);\n" \
	"	ivec3 l = ivec3(gl_LocalInvocationID) + 1;\n" \
	"	int k = l.x + 6 * (l.y + 6 * l.z);\n" \
	"	for (int j = int(gl_LocalInvocationIndex); j < 216; j += 64) { zb[j] = vec4(0.0); hb[j] = vec4(0.0); }\n" \
	"	memoryBarrierShared();\n" \
	"	barrier();\n" \
	"	vec3 own = vec3(d.x > 0.0 ? 1.0 / d.x : 0.0, d.y > 0.0 ? 1.0 / d.y : 0.0, d.z > 0.0 ? 1.0 / d.z : 0.0);\n" \
	"	vec3 way = r * d / middle;\n" \
	"	vec3 v = way;\n" \
	"	float last = reach / middle;\n" \
	"	hb[k] = h;\n" \
	"	zb[k].xyz = v;\n" \
	"	for (int i = 1; i < SWEEPS; i++) {\n" \
	"		memoryBarrierShared();\n" \
	"		barrier();\n" \
	"		vec3 xm = zb[k - 1].xyz, ym = zb[k - 6].xyz, zm = zb[k - 36].xyz;\n" \
	"		vec3 xp = zb[k + 1].xyz, yp = zb[k + 6].xyz, zp = zb[k + 36].xyz;\n" \
	"		vec4 hx = hb[k + 1], hy = hb[k + 6], hz = hb[k + 36];\n" \
	"		vec3 f = own * v;\n" \
	"		f.x -= 2.0 * (h.x * xp.x + hb[k - 1].x * xm.x) + hy.w * (yp.x + yp.y - zb[k + 5].y) + hz.z * (zp.x + zp.z - zb[k + 35].z)\n" \
	"		     + h.w * (ym.x - v.y + xm.y) + h.z * (zm.x - v.z + xm.z);\n" \
	"		f.y -= 2.0 * (h.x * yp.y + hb[k - 6].x * ym.y) + hx.w * (xp.x - zb[k - 5].x + xp.y) + hz.y * (zp.y + zp.z - zb[k + 30].z)\n" \
	"		     + h.w * (xm.y - v.x + ym.x) + h.y * (zm.y - v.z + ym.z);\n" \
	"		f.z -= 2.0 * (h.x * zp.z + hb[k - 36].x * zm.z) + hx.z * (xp.x - zb[k - 35].x + xp.z) + hy.y * (yp.y - zb[k - 30].y + yp.z)\n" \
	"		     + h.z * (xm.z - v.x + zm.x) + h.y * (ym.z - v.y + zm.y);\n" \
	"		float next = 1.0 / (2.0 * middle / reach - last);\n" \
	"		way = next * last * way + 2.0 * next / reach * d * (r - f);\n" \
	"		last = next;\n" \
	"		v += way;\n" \
	"		memoryBarrierShared();\n" \
	"		barrier();\n" \
	"		zb[k].xyz = v;\n" \
	"	}\n" \
	"	return v;\n" \
	"}\n" \
	"#endif\n"

/* The first way to go: along the weight, or as the forces left over say. */
static const gchar viscous_begin_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) writeonly buffer Way { vec4 z[]; };\n"
	"layout(std430, binding = 1) readonly buffer Diagonal { vec4 diagonal[]; };\n"
	"layout(std430, binding = 2) readonly buffer Rest { vec4 r[]; };\n"
	VISCOUS_LISTED
	VISCOUS_SUMS
	VISCOUS_BLOCK
	"uniform int fall;\n"
	"uniform vec3 push;\n"
	"void main() {\n"
	"	ivec3 c = node();\n"
	"	vec4 s = vec4(0.0);\n"
	"#ifdef BLOCKS\n"
	"	bool there = all(lessThanEqual(c, n));\n"
	"	int at_ = there ? at(c) : 0;\n"
	"	vec3 ahead = guess(there ? r[at_].xyz : vec3(0.0), there ? diagonal[at_].xyz : vec3(0.0), there ? hold[at_] : vec4(0.0));\n"
	"#endif\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"		int i = at(c);\n"
	"#ifdef PRESS\n"
	"		vec4 q = vec4(diagonal[i].w > 0.0 ? r[i].x / diagonal[i].w : 0.0, 0.0, 0.0, 0.0);\n"
	"#else\n"
	"#ifdef BLOCKS\n"
	"		vec4 q = vec4(ahead, 0.0);\n"
	"#else\n"
	"		vec4 q = r[i] * diagonal[i];\n"
	"#endif\n"
	"		if (fall == 1) q = vec4(push * vec3(greaterThan(diagonal[i].xyz, vec3(0.0))), 0.0);\n"
	"#endif\n"
	"		z[i] = q;\n"
	"		s = vec4(dot(r[i].xyz, q.xyz), 0.0, dot(r[i].xyz, r[i].xyz), 0.0);\n"
	"	}\n"
	"	add_up(s);\n"
	"}\n";

/* The way to go, turned by the last one, and what friction or pressure makes of it. */
static const gchar viscous_apply_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) readonly buffer Way { vec4 z[]; };\n"
	"layout(std430, binding = 1) readonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 2) readonly buffer Before { vec4 last[]; };\n"
	"layout(std430, binding = 3) readonly buffer Mass { vec4 mass[]; };\n"
	"layout(std430, binding = 4) writeonly buffer Work { vec4 w[]; };\n"
	"layout(std430, binding = 5) writeonly buffer Ahead { vec4 p[]; };\n"
	VISCOUS_LISTED
	VISCOUS_SUMS
	"float turn;\n"
	"vec3 way(int k) { return turn == 0.0 ? z[k].xyz : z[k].xyz + turn * last[k].xyz; }\n"
	"#define V(k) way(k)\n"
	"#ifndef PRESS\n"
	VISCOUS_RUB
	"#endif\n"
	"void main() {\n"
	"	ivec3 c = node();\n"
	"	vec4 s = vec4(0.0);\n"
	"	turn = beta;\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"		int i = at(c);\n"
	"#ifdef PRESS\n"
	"		vec4 b = hold[i];\n"
	"		float f = 0.0;\n"
	"		float q = 0.0;\n"
	"		if (b.w > 0.0) {\n"
	"			int Y = n.x + 1;\n"
	"			int Z = Y * (n.y + 1);\n"
	"			q = way(i).x;\n"
	"			f = b.w * q * (one.w != 0u ? 1.0 : 1.000002);\n"
	"			if (b.x > 0.0) f -= b.x * way(i - 1).x;\n"
	"			if (b.y > 0.0) f -= b.y * way(i - Y).x;\n"
	"			if (b.z > 0.0) f -= b.z * way(i - Z).x;\n"
	"			f -= hold[i + 1].x * way(i + 1).x + hold[i + Y].y * way(i + Y).x + hold[i + Z].z * way(i + Z).x;\n"
	"		}\n"
	"		w[i] = vec4(f, 0.0, 0.0, 0.0);\n"
	"		p[i] = vec4(q, 0.0, 0.0, 0.0);\n"
	"		s.y = f * q;\n"
	"#else\n"
	"		vec3 m = mass[i].xyz;\n"
	"		vec3 f = vec3(0.0);\n"
	"		vec3 q = vec3(0.0);\n"
	"		if (m.x + m.y + m.z > 0.0) {\n"
	"			q = way(i);\n"
	"			f = rub(c, i, m);\n"
	"		}\n"
	"		w[i] = vec4(f, 0.0);\n"
	"		p[i] = vec4(q, 0.0);\n"
	"		s.y = dot(f, q);\n"
	"#endif\n"
	"	}\n"
	"	add_up(s);\n"
	"}\n";

/* How cells hang together for the pressure; the pressure begins with none. */
static const gchar viscous_ways_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) writeonly buffer Pressures { float p[]; };\n"
	"layout(std430, binding = 1) writeonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 2) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 3) readonly buffer Cells { vec4 cell[]; };\n"
	"layout(std430, binding = 4) writeonly buffer Rest { vec4 r[]; };\n"
	"layout(std430, binding = 6) readonly buffer Mix { vec4 blend[]; };\n"
	VISCOUS_FIND
	VISCOUS_SHARE
	"void main() {\n"
	"	if (gl_LocalInvocationIndex == 0u) used = 0u;\n"
	"	memoryBarrierShared();\n"
	"	barrier();\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	bool mine = false;\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"		int i = at(c);\n"
	"		vec4 b = vec4(0.0);\n"
	"		if (inside(c) && cell[i].z == 2.0)\n"
	"			for (int k = 0; k < 6; k++) {\n"
	"				int a = k >> 1;\n"
	"				int j = at((k & 1) == 1 ? c + axis[a] : c - axis[a]);\n"
	"				if ((int(u[(k & 1) == 1 ? j : i].w) & (8 << a)) != 0) continue;\n"
	"				if (cell[j].z == 2.0) {\n"
	"					float w = 2.0 / (blend[i].y + blend[j].y);\n"
	"					b.w += w;\n"
	"					if ((k & 1) == 0) b[a] = w;\n"
	"				} else if (cell[j].z == 1.0) {\n"
	"					b.w += 1.0 / (blend[i].y * share(blend[i].z, blend[j].z));\n"
	"					one.w = 1u;\n"
	"				}\n"
	"			}\n"
	"		mine = b.w > 0.0;\n"
	"		hold[i] = b;\n"
	"		/* with it the square of the speed, for what is enough */\n"
	"		r[i] = vec4(mine ? cell[i].y : 0.0, mine ? dot(u[i].xyz, u[i].xyz) : 0.0, 0.0, 0.0);\n"
	"		p[(n.x + 1) * (n.y + 1) * (n.z + 1) + i] = 0.0;\n"
	"	}\n"
	"	list_up(mine);\n"
	"}\n";

static const gchar viscous_volume_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 1) readonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 2) buffer Rest { vec4 r[]; };\n"
	VISCOUS_LISTED
	VISCOUS_SUMS
	"void main() {\n"
	"	ivec3 c = node();\n"
	"	vec4 s = vec4(0.0);\n"
	"	if (all(lessThanEqual(c, n))) {\n"
	"		int i = at(c);\n"
	"		if (hold[i].w > 0.0) s = vec4(0.0, r[i].x * r[i].x, r[i].y, 1.0);\n"
	"		r[i].y = 0.0;\n"
	"	}\n"
	"	add_up(s);\n"
	"}\n";

/* All of them added, and what follows: how far to go, or that it is enough. */
static const gchar viscous_step_glsl[] =
	"layout(local_size_x = 64) in;\n"
	"layout(std430, binding = 7) readonly buffer Sums { vec4 sum[]; };\n"
	"layout(std430, binding = 6) buffer State {\n"
	"	uvec4 grid;\n"
	"	uvec4 one;\n"
	"	float alpha; float beta; float gamma; float enough;\n"
	"	int rounds; int done; float error; int count;\n"
	"};\n"
	"uniform int phase;\n"
	"uniform float scale;\n"
	"uniform float tolerance;\n"
	"uniform float loose;\n"
	"uniform float speed;\n"
	"shared vec4 part[64];\n"
	"void main() {\n"
	"	uint i = gl_LocalInvocationIndex;\n"
	"	vec4 s = vec4(0.0);\n"
	"	for (int k = int(i); k < count; k += 64) s += sum[k];\n"
	"	part[i] = s;\n"
	"	memoryBarrierShared();\n"
	"	barrier();\n"
	"	for (uint h = 32u; h > 0u; h >>= 1) {\n"
	"		if (i < h) part[i] += part[i + h];\n"
	"		memoryBarrierShared();\n"
	"		barrier();\n"
	"	}\n"
	"	if (i != 0u) return;\n"
	"	s = part[0];\n"
	"	if (phase < 2) {\n"
	"		if (phase == 0) {\n"
	"			float e = scale + 0.01 * min(sqrt(s.z / max(s.w, 1e-20)), speed) + 1e-7;\n"
	"			e = e * e * s.w;\n"
	"			enough = tolerance * tolerance * clamp(s.y, 1e-6 * e, e);\n"
	"		} else enough = max(tolerance * tolerance * max(s.z / 3.0, 1e-14 * s.w), loose * loose * s.y);\n"
	"		if (!(s.w > 0.0)) done = 1;\n"
	"	} else if (done == 0 && phase == 3) {\n"
	"		alpha = s.y > 0.0 ? gamma / s.y : 0.0;\n"
	"		if (isnan(alpha) || isinf(alpha)) { alpha = 0.0; done = 1; }\n"
	"		else rounds++;\n"
	"	} else if (done == 0) {\n"
	"		error = tolerance * sqrt(s.z / enough);\n"
	"		beta = phase == 4 && gamma > 0.0 ? s.x / gamma : 0.0;\n"
	"		gamma = s.x;\n"
	"		if (!(s.z > enough) || isnan(gamma) || isinf(gamma)) done = 1;\n"
	"	}\n"
	"	if (done != 0) grid = one = uvec4(0u);\n"
	"}\n";

/* As far along it as leaves the least, and where to go then. */
static const gchar viscous_move_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 0) writeonly buffer Way { vec4 z[]; };\n"
	"layout(std430, binding = 1) readonly buffer Diagonal { vec4 diagonal[]; };\n"
	"layout(std430, binding = 2) buffer Rest { vec4 r[]; };\n"
	"layout(std430, binding = 4) readonly buffer Work { vec4 w[]; };\n"
	"layout(std430, binding = 5) readonly buffer Ahead { vec4 p[]; };\n"
	VISCOUS_LISTED
	"#ifdef PRESS\n"
	"layout(std430, binding = 3) buffer Result { float x[]; };\n"
	"#else\n"
	"layout(std430, binding = 3) buffer Result { vec4 x[]; };\n"
	"#endif\n"
	VISCOUS_SUMS
	VISCOUS_BLOCK
	"void main() {\n"
	"	ivec3 c = node();\n"
	"	vec4 s = vec4(0.0);\n"
	"	bool there = all(lessThanEqual(c, n));\n"
	"	int i = there ? at(c) : 0;\n"
	"	vec4 d = vec4(0.0);\n"
	"	vec4 left = vec4(0.0);\n"
	"	if (there) {\n"
	"#ifdef PRESS\n"
	"		if (diagonal[i].w > 0.0) d.x = 1.0 / diagonal[i].w;\n"
	"#else\n"
	"		d = diagonal[i];\n"
	"#endif\n"
	"		if (d.x + d.y + d.z > 0.0) left = r[i] - alpha * w[i];\n"
	"	}\n"
	"#ifdef BLOCKS\n"
	"	vec4 q = vec4(guess(left.xyz, d.xyz, there ? hold[i] : vec4(0.0)), 0.0);\n"
	"#else\n"
	"	vec4 q = left * d;\n"
	"#endif\n"
	"	if (d.x + d.y + d.z > 0.0) {\n"
	"		r[i] = left;\n"
	"		z[i] = q;\n"
	"#ifdef PRESS\n"
	"		x[(n.x + 1) * (n.y + 1) * (n.z + 1) + i] += alpha * p[i].x;\n"
	"#else\n"
	"		x[i].xyz += alpha * p[i].xyz;\n"
	"#endif\n"
	"		s = vec4(dot(left.xyz, q.xyz), 0.0, dot(left.xyz, left.xyz), 0.0);\n"
	"	}\n"
	"	add_up(s);\n"
	"}\n";

/* What hangs on to the liquid now has a velocity that can be used. */
static const gchar viscous_mark_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	VISCOUS_COMMON
	"layout(std430, binding = 1) readonly buffer Diagonal { vec4 diagonal[]; };\n"
	"layout(std430, binding = 3) readonly buffer Mass { vec4 mass[]; };\n"
	"layout(std430, binding = 7) buffer Result { vec4 x[]; };\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	int bits = int(x[i].w);\n"
	"	for (int k = 0; k < 3; k++)\n"
	"		if (mass[i][k] > 0.0 && mass[i][k] * diagonal[i][k] < 0.99) bits |= 1 << k;\n"
	"	x[i].w = float(bits);\n"
	"}\n";
