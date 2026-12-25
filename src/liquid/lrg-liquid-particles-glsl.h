/* lrg-liquid-particles-glsl.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The programs of LrgLiquidParticles for the graphics card.  They do what the
 * functions of the same names in lrg-liquid-particles.c do.  Not installed.
 */

#pragma once

/* Shared by all: sizes, and a thing that moves as its parts. */
#define COMMON \
	"uniform ivec3 n;\n" \
	"uniform vec3 origin;\n" \
	"uniform float dx;\n" \
	"uniform float dt;\n" \
	"uniform int slots;\n" \
	"uniform int parts;\n" \
	"int at(ivec3 c) { return c.x + (n.x + 1) * (c.y + (n.y + 1) * c.z); }\n" \
	"bool inside(ivec3 c) { return all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, n)); }\n"

#define PARTICLES(access) \
	"struct Particle { vec4 a; vec4 b; vec4 c[3]; };\n" \
	"layout(std430, binding = 0) " access " buffer Particles { Particle p[]; };\n"

#define PARTS \
	"struct Part { vec4 r0; vec4 r1; vec4 r2; vec4 c; vec4 v; vec4 w; vec4 o; };\n" \
	"layout(std430, binding = 5) readonly buffer Parts { Part part[]; };\n" \
	"float part_distance(int i, vec3 x, out vec3 normal) {\n" \
	"	Part q = part[i];\n" \
	"	vec3 d = x - q.c.xyz;\n" \
	"	vec3 l = vec3(dot(q.r0.xyz, d), dot(q.r1.xyz, d), dot(q.r2.xyz, d));\n" \
	"	vec3 m = vec3(0.0, 1.0, 0.0);\n" \
	"	float s;\n" \
	"	int kind = int(q.r0.w);\n" \
	"	if (kind == 0) {\n" \
	"		vec3 e = vec3(l.x, l.y - clamp(l.y, -q.r2.w, q.r2.w), l.z);\n" \
	"		float len = length(e);\n" \
	"		s = len - q.r1.w;\n" \
	"		if (len > 1e-9) m = e / len;\n" \
	"	} else {\n" \
	"		vec3 h = vec3(q.r1.w, q.r2.w, q.c.w);\n" \
	"		vec3 g = l;\n" \
	"		vec3 radial = vec3(1.0, 0.0, 0.0);\n" \
	"		if (kind == 2) {\n" \
	"			float r = length(l.xz);\n" \
	"			if (r > 1e-9) radial = vec3(l.x / r, 0.0, l.z / r);\n" \
	"			g = vec3(r, l.y, 0.0);\n" \
	"			h.z = 1e9;\n" \
	"		}\n" \
	"		vec3 e = abs(g) - h;\n" \
	"		vec3 sg = vec3(g.x < 0.0 ? -1.0 : 1.0, g.y < 0.0 ? -1.0 : 1.0, g.z < 0.0 ? -1.0 : 1.0);\n" \
	"		vec3 o = max(e, vec3(0.0));\n" \
	"		float len = length(o);\n" \
	"		if (len > 0.0) { s = len; m = sg * o / len; }\n" \
	"		else if (e.x > e.y && e.x > e.z) { s = e.x; m = vec3(sg.x, 0.0, 0.0); }\n" \
	"		else if (e.y > e.z) { s = e.y; m = vec3(0.0, sg.y, 0.0); }\n" \
	"		else { s = e.z; m = vec3(0.0, 0.0, sg.z); }\n" \
	"		if (kind == 2) m = radial * m.x + vec3(0.0, m.y, 0.0);\n" \
	"	}\n" \
	"	normal = q.r0.xyz * m.x + q.r1.xyz * m.y + q.r2.xyz * m.z;\n" \
	"	return s;\n" \
	"}\n" \
	"uniform ivec3 reach0;\n" \
	"uniform ivec3 reach1;\n" \
	"bool is_near(ivec3 c) { return parts > 0 && all(greaterThanEqual(c, reach0)) && all(lessThanEqual(c, reach1)); }\n" \
	"int part_in(vec3 x) {\n" \
	"	vec3 m;\n" \
	"	for (int k = 0; k < parts; k++) if (part_distance(k, x, m) < 0.0) return k;\n" \
	"	return -1;\n" \
	"}\n" \
	"vec3 part_velocity(int i, vec3 x) { return part[i].v.xyz + cross(part[i].w.xyz, x - part[i].o.xyz); }\n"

/* What the card tells: the fastest particle, how many left, how much each part
 * was pushed (twice: along, and round its point of motion, in cells), and who
 * left.  In 1/256 of a particle at 1 m/s, of 64 bits: a frame of a fast jet far
 * from that point is too much for 32.  So each push is two, the lower half and
 * the upper one.
 *
 * The number of who left comes in the bits of a float.  As its value it would
 * lose the last digits beyond 2^24, and with nothing added small ones are no
 * normal numbers, which a card may take for 0. */
#define GONE_SLOT 0x10000000
#define TOLD(at) \
	"layout(std430, binding = " at ") buffer Gone { int fastest; int gone; int pad[2]; uvec4 push[256]; vec4 list[]; };\n"

/* A part feels only what is above the liquid that stands around it, or lies on
 * it: for the rest there is LrgBuoyancy. */
#define PUSHED(told, floors) \
	TOLD (told) \
	"layout(std430, binding = " floors ") readonly buffer Floors { vec4 ground[]; };\n" \
	"uniform int watch;\n" \
	"bool above(vec3 x, int k) {\n" \
	"	ivec3 c = clamp(ivec3((x - origin) / dx), ivec3(0), n - 1);\n" \
	"	vec4 g = ground[c.x + n.x * c.z];\n" \
	"	return part[k].c.y < g.w - 1.5 * dx || x.y > g.z + 0.5 * dx;\n" \
	"}\n" \
	"void tell(int at, int axis, float value) {\n" \
	"	int v = int(round(clamp(value * 256.0, -2.0e9, 2.0e9)));\n" \
	"	if (v == 0) return;\n" \
	"	uint old = atomicAdd(push[at][axis], uint(v));\n" \
	"	int up = (old + uint(v) < old ? 1 : 0) - (v < 0 ? 1 : 0);\n" \
	"	if (up != 0) atomicAdd(push[at + 1][axis], uint(up));\n" \
	"}\n" \
	"void shove(int k, vec3 x, vec3 j) {\n" \
	"	vec3 round_ = cross((x - part[k].o.xyz) / dx, j);\n" \
	"	for (int a = 0; a < 3; a++) { tell(k * 4, a, j[a]); tell(k * 4 + 2, a, round_[a]); }\n" \
	"}\n"

/* New particles go to their slots. */
static const gchar emit_glsl[] =
	"layout(local_size_x = 64) in;\n" COMMON PARTICLES ("writeonly")
	"struct New { ivec4 slot; vec4 a; vec4 b; };\n"
	"layout(std430, binding = 1) readonly buffer News { New fresh[]; };\n"
	"uniform int count;\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= count) return;\n"
	"	int s = fresh[i].slot.x;\n"
	"	p[s].a = fresh[i].a;\n"
	"	p[s].b = fresh[i].b;\n"
	"	p[s].c[0] = p[s].c[1] = p[s].c[2] = vec4(0.0);\n"
	"}\n";

static const gchar scatter_glsl[] =
	"layout(local_size_x = 64) in;\n" COMMON PARTICLES ("readonly")
	"layout(std430, binding = 1) buffer Sums { int sum[]; };\n"
	"uniform vec4 weight;\n"      /* density by that of the first liquid */
	"uniform vec4 thick;\n"       /* logarithm of how thick each liquid is */
	"uniform vec4 yields;\n"
	"uniform float kept;\n"     /* of the gradients of velocity */
	"uniform int single;\n"       /* 1: all particles are the same liquid */
	"uniform int loaded;\n"       /* 1: particles have a density and thickness of their own */
	"uniform float thick_from;\n"
	"uniform float grain;\n"      /* 64, less when a liquid is heavy or fast */
	"void add(int node, int what, float value) { atomicAdd(sum[node * 9 + what], int(round(value))); }\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots) return;\n"
	"	Particle q = p[i];\n"
	"	if (q.a.w < 0.0) return;\n"
	"	int kind = int(q.a.w);\n"
	"	float heavy = loaded == 1 ? q.c[0].w : weight[kind];\n"
	"	float tough = loaded == 1 ? q.c[1].w + thick_from : thick[kind];\n"
	/* thicken() */
	"	if (loaded == 0 && yields[kind] > 0.0) {\n"
	"		vec3 e = vec3(q.c[0].x, q.c[1].y, q.c[2].z);\n"
	"		vec3 g = vec3(q.c[0].y + q.c[1].x, q.c[0].z + q.c[2].x, q.c[1].z + q.c[2].y);\n"
	"		tough = min(2.0 * log(exp(0.5 * tough) + sqrt(yields[kind] / (sqrt(2.0 * dot(e, e) + dot(g, g)) / kept + 1e-2))), 16.118);\n"
	"	}\n"
	"	vec3 x = (q.a.xyz - origin) / dx;\n"
	"	for (int a = 0; a < 4; a++) {\n"
	"		vec3 off = vec3(0.5);\n"
	"		if (a < 3) off[a] = 0.0;\n"
	"		vec3 g = x - off;\n"
	"		ivec3 b = ivec3(floor(g));\n"
	"		vec3 f = g - vec3(b);\n"
	"		for (int k = 0; k < 8; k++) {\n"
	"			ivec3 o = ivec3(k & 1, (k >> 1) & 1, k >> 2);\n"
	"			ivec3 c = b + o;\n"
	"			if (any(lessThan(c, ivec3(0))) || any(greaterThan(c, n))) continue;\n"
	"			vec3 t = mix(vec3(1.0) - f, f, vec3(o));\n"
	"			float w = t.x * t.y * t.z * 16384.0;\n"
	"			if (a < 3) {\n"
	"				float m = w * heavy;\n"
	"				float v = q.b[a] + dot(q.c[a].xyz, (vec3(o) - f) * dx);\n"
	"				add(at(c), a, m * v * grain);\n"
	"				add(at(c), a + 3, m);\n"
	"			} else {\n"
	"				add(at(c), 6, w);\n"
	"				if (single == 1) continue;\n"
	"				add(at(c), 7, w * heavy);\n"
	"				add(at(c), 8, w * tough * 4.0);\n"
	"			}\n"
	"		}\n"
	"	}\n"
	"}\n";

/* Velocities on the faces, gravity, and what is closed. */
static const gchar faces_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON PARTS
	"layout(std430, binding = 1) buffer Sums { int sum[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 3) writeonly buffer Cells { vec4 cell[]; };\n"
	"layout(std430, binding = 4) readonly buffer Solids { uint solid[]; };\n"
	"layout(std430, binding = 6) writeonly buffer Mix { vec4 blend[]; };\n"
	PUSHED ("7", "0")
	"uniform vec3 gravity;\n"
	"uniform int single;\n"
	"uniform float thick;\n"
	"uniform float grain;\n"
	"uniform int slip;\n"
	"struct Mouth { vec4 a; vec4 b; };\n"
	"uniform int mouths;\n"
	"uniform Mouth mouth[8];\n"
	"int mouth_at(vec3 w) {\n"
	"	for (int k = 0; k < mouths; k++) {\n"
	"		vec3 d = w - mouth[k].a.xyz;\n"
	"		float s = dot(d, mouth[k].b.xyz) * mouth[k].b.w;\n"
	"		if (s > -2.1 * dx && s < 0.25 * dx && dot(d, d) - s * s < mouth[k].a.w * mouth[k].a.w) return k;\n"
	"	}\n"
	"	return -1;\n"
	"}\n"
	"bool is_solid(int node) { return ((solid[node >> 2] >> uint((node & 3) * 8)) & 1u) != 0u; }\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	uint s = (solid[i >> 2] >> uint((i & 3) * 8)) & 255u;\n"
	"	int bits = 0;\n"
	"	vec3 v = vec3(0.0);\n"
	"	bool hard = (s & 1u) != 0u || !inside(c);\n"
	"	bool close = is_near(c);\n"
	"	int mine = close && !hard ? part_in(origin + (vec3(c) + 0.5) * dx) : -1;\n"
	"	if (mine >= 0) hard = true;\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		float m = float(sum[i * 9 + a + 3]);\n"
	"		if (m > 80.0) {\n"
	"			v[a] = float(sum[i * 9 + a]) / grain / m + gravity[a] * dt;\n"
	"			bits |= 1 << a;\n"
	"		}\n"
	"		bool shut = (s & (2u << uint(a))) != 0u;\n"
	"		float vs = 0.0;\n"
	"		bool deep = false;\n"
	"		if (hard && slip == 1) {\n"
	"			ivec3 e = c;\n"
	"			e[a] -= 1;\n"
	"			deep = c[a] == 0 || is_solid(at(e)) || (close && part_in(origin + (vec3(e) + 0.5) * dx) >= 0);\n"
	"		}\n"
	"		if (close) {\n"
	"			vec3 x = vec3(c) + 0.5;\n"
	"			int k = mine;\n"
	"			x[a] -= 1.0;\n"
	"			if (k < 0 && c[a] > 0) k = part_in(origin + x * dx);\n"
	"			x[a] += 0.5;\n"
	"			x = origin + x * dx;\n"
	"			if (k < 0) k = part_in(x);\n"
	"			if (k >= 0) {\n"
	"				shut = true;\n"
	"				vs = part_velocity(k, x)[a];\n"
	/* what flew at it stops there */
	"				if (watch == 1 && !deep && m > 80.0 && above(x, k)) {\n"
	"					vec3 j = vec3(0.0);\n"
	"					j[a] = m / 16384.0 * (v[a] - vs);\n"
	"					shove(k, x, j);\n"
	"				}\n"
	"			}\n"
	"		}\n"
	"		if (mouths > 0 && !shut && !hard) {\n"
	"			vec3 x = vec3(c) + 0.5;\n"
	"			x[a] -= 0.5;\n"
	"			int k = mouth_at(origin + x * dx);\n"
	"			if (k >= 0) { shut = true; vs = mouth[k].b[a]; }\n"
	"		}\n"
	"		if (shut) { v[a] = vs; bits |= (deep ? 73 : 9) << a; }\n"
	"	}\n"
	"	u[i] = vec4(v, float(bits));\n"
	"	float count = float(sum[i * 9 + 6]);\n"
	"	blend[i] = vec4(count / (8.0 * 16384.0), count > 0.0 ? float(sum[i * 9 + 7]) / count : 1.0,\n"
	"	                count > 0.0 && slip == 0 ? exp(float(sum[i * 9 + 8]) / 4.0 / count) : 0.0, hard ? 1.0 : 0.0);\n"
	"	if (single == 1) blend[i].yz = vec2(1.0, thick);\n"
	"	for (int a = 0; a < 9; a++) sum[i * 9 + a] = 0;\n"
	"}\n";

/* What each cell is, how full, and what it has too much. */
#define CELLS \
	"layout(std430, binding = 2) buffer Speeds { vec4 u[]; };\n" \
	"layout(std430, binding = 3) buffer Cells { vec4 cell[]; };\n" \
	"layout(std430, binding = 6) buffer Mix { vec4 blend[]; };\n" \
	"layout(std430, binding = 7) buffer Spare { vec4 spare[]; };\n" \
	"const ivec3 axis[3] = ivec3[3](ivec3(1, 0, 0), ivec3(0, 1, 0), ivec3(0, 0, 1));\n" \
	"bool shut(int node, int a) { return (int(u[node].w) & (8 << a)) != 0; }\n"

static const gchar types_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS
	"uniform int late;\n"       /* 1: blurred fillings are there and decide */
	"uniform float raw;\n"      /* what those that are not count beside them */
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	if (late == 1) {\n"
	"		vec4 q = cell[i];\n"
	"		if (!inside(c)) return;\n"
	"		blend[i].z = spare[i].x;\n"
	"		if (q.z > 0.5) q.z = max(spare[i].x, raw * q.w) >= 0.5 ? 2.0 : 1.0;\n"
	"		if (q.z != 2.0) q.x = 0.0;\n"
	"		cell[i] = q;\n"
	"		return;\n"
	"	}\n"
	"	float full = blend[i].x;\n"
	"	int closed = 0;\n"
	"	if (!inside(c)) { cell[i] = vec4(0.0); return; }\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		int k = (shut(i, a) ? 1 : 0) + (shut(at(c + axis[a]), a) ? 1 : 0);\n"
	"		full /= 1.0 - 0.125 * float(k);\n"
	"		closed += k;\n"
	"	}\n"
	"	float type = blend[i].w > 0.5 || closed == 6 ? 0.0 : 1.0;\n"
	"	cell[i] = vec4(cell[i].x, 0.0, type, full);\n"
	"}\n";

/* Fillings blurred, for the curvature. */
static const gchar blur_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	float s = 0.0;\n"
	"	float w = 0.0;\n"
	"	for (int z = -1; z <= 1; z++) for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
	"		ivec3 d = c + ivec3(x, y, z);\n"
	"		if (!inside(d)) continue;\n"
	"		vec4 q = cell[at(d)];\n"
	"		if (q.z < 0.5) continue;\n"
	"		float k = float((2 - abs(x)) * (2 - abs(y)) * (2 - abs(z)));\n"
	"		s += k * min(q.w, 2.0);\n"
	"		w += k;\n"
	"	}\n"
	"	spare[at(c)] = vec4(w > 0.0 ? s / w : 0.0, 0.0, 0.0, 0.0);\n"
	"}\n";

/* cohere() */
static const gchar cohere_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS
	"layout(std430, binding = 5) readonly buffer Shares { vec4 part[]; };\n"
	"uniform int along;\n"
	"uniform float tension;\n"    /* dt / (density dx) and what makes it a pressure */
	"uniform vec4 pulls;\n"       /* tension of each phase */
	"uniform int phases;\n"
	"uniform float wet;\n"
	"uniform int clings;\n"      /* 1: @held has how each solid cell is wetted */
	"layout(std430, binding = 1) readonly buffer Held { float held[]; };\n"
	"const float bell[5] = float[5](70.0 / 256.0, 56.0 / 256.0, 28.0 / 256.0, 8.0 / 256.0, 1.0 / 256.0);\n"
	"float value(ivec3 d) {\n"
	"	if (d[along] < 0 || d[along] >= n[along]) {\n"
	"		if (clings == 0) return wet;\n"
	"		d[along] = clamp(d[along], 0, n[along] - 1);\n"
	"		return 0.5 + 0.5 * held[at(d)];\n"
	"	}\n"
	"	int j = at(d);\n"
	"	if (along > 0) return spare[j][along];\n"
	"	if (cell[j].z < 0.5) return clings == 0 ? wet : 0.5 + 0.5 * held[j];\n"
	"	float f = clamp(0.5 + 2.05 * (spare[j].x - 0.5), 0.0, 1.0);\n"
	"	return clings == 0 ? f : max(f, min(0.8 * spare[j].x, 1.0));\n"
	"}\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	float s = bell[0] * value(c);\n"
	"	for (int k = 1; k <= 4; k++) s += bell[k] * (value(c + axis[along] * k) + value(c - axis[along] * k));\n"
	"	int i = at(c);\n"
	"	if (along == 0) spare[i].y = s;\n"
	"	else if (along == 1) spare[i].z = s;\n"
	"	else {\n"
	"		float own = phases > 1 ? dot(part[i], pulls) : 0.0;\n"
	"		blend[i].x = tension * (own > 0.0 ? own : pulls.x) * (1.0 - 2.0 * s);\n"
	"	}\n"
	"}\n";

/* faces(), rub_edges() and hold(), as far as liquid clings by them. */
static const gchar cling_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON PARTS CELLS
	"layout(std430, binding = 1) buffer Held { float held[]; };\n"
	"uniform int what;\n"
	"uniform int turn;\n"        /* the half that passes on what it has */
	"uniform vec4 numbers;\n"    /* cosines of the walls, how stiff an edge is, what it loses */
	"bool at_side(ivec3 c) { return any(equal(c, ivec3(0))) || any(equal(c, n - 1)); }\n"
	"float edge(ivec3 c, int along, out float to) {\n"
	"	int i = at(c);\n"
	"	float here = blend[i].z;\n"
	"	to = 0.0;\n"
	"	if (cell[i].z < 0.5 || here < 0.02) return 0.0;\n"
	"	for (int k = 0; k < 6; k++) {\n"
	"		int b = k >> 1;\n"
	"		if (b == along || !shut((k & 1) == 1 ? at(c + axis[b]) : i, b)) continue;\n"
	"		float thin = 0.0;\n"
	"		for (int a = 0; a < 3; a++) {\n"
	"			if (a == b) continue;\n"
	"			ivec3 l = c - axis[a];\n"
	"			ivec3 h = c + axis[a];\n"
	"			if (inside(l) && cell[at(l)].z > 0.5) thin = max(thin, abs(min(blend[at(l)].z, 1.0) - min(here, 1.0)));\n"
	"			if (inside(h) && cell[at(h)].z > 0.5) thin = max(thin, abs(min(blend[at(h)].z, 1.0) - min(here, 1.0)));\n"
	"		}\n"
	"		if (thin < 0.12) continue;\n"
	"		ivec3 o = c + axis[b] * ((k & 1) == 1 ? 1 : -1);\n"
	"		if (is_near(o)) {\n"
	"			vec3 x = origin + (vec3(o) + 0.5) * dx;\n"
	"			int q = part_in(x);\n"
	"			if (q >= 0) to = part_velocity(q, x)[along];\n"
	"		}\n"
	"		return numbers.w;\n"
	"	}\n"
	"	return 0.0;\n"
	"}\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	int i = at(c);\n"
	"	if (what == 1) {\n"
	"		vec3 v = u[i].xyz;\n"
	"		for (int a = 0; a < 3; a++) {\n"
	"			if (c[a] == 0 || shut(i, a)) continue;\n"
	"			float to; float other;\n"
	"			float lose = edge(c, a, to);\n"
	"			float more = edge(c - axis[a], a, other);\n"
	"			if (more > lose) { lose = more; to = other; }\n"
	"			v[a] += lose * (to - v[a]);\n"
	"		}\n"
	"		u[i].xyz = v;\n"
	"		return;\n"
	"	}\n"
	"	bool open = cell[i].z >= 0.5;\n"
	"	if (open && !at_side(c)) { if (what == 0) held[i] = 0.0; return; }\n"
	"	vec2 wets = numbers.xy;\n"
	"	vec3 vw = vec3(0.0);\n"
	"	if (!open && is_near(c)) {\n"
	"		vec3 x = origin + (vec3(c) + 0.5) * dx;\n"
	"		int q = part_in(x);\n"
	"		if (q >= 0) { wets = vec2(part[q].v.w, part[q].w.w); vw = part_velocity(q, x); }\n"
	"	}\n"
	"	if (what == 0) { held[i] = clamp(held[i] != 0.0 ? held[i] : 0.5 * (wets.x + wets.y), wets.x, wets.y); return; }\n"
	"	if (wets.y - wets.x < 1e-4) return;\n"
	"	float rate = 0.0;\n"
	"	float weight = 0.0;\n"
	"	for (int k = 0; k < 6; k++) {\n"
	"		int b = k >> 1;\n"
	"		int up = (k & 1) == 1 ? 1 : -1;\n"
	"		if (inside(c + axis[b] * up) == open) continue;\n"
	"		ivec3 p = open ? c : c + axis[b] * up;\n"
	"		if (cell[at(p)].z < 0.5) continue;\n"
	"		vec3 slope = vec3(0.0);\n"
	"		for (int a = 0; a < 3; a++) {\n"
	"			if (a == b) continue;\n"
	"			float low = blend[at(p)].z;\n"
	"			float high = low;\n"
	"			for (int m = 1; m <= 2; m++) { ivec3 q = p - axis[a] * m; if (!inside(q) || cell[at(q)].z < 0.5) break; low = blend[at(q)].z; }\n"
	"			for (int m = 1; m <= 2; m++) { ivec3 q = p + axis[a] * m; if (!inside(q) || cell[at(q)].z < 0.5) break; high = blend[at(q)].z; }\n"
	"			slope[a] = 0.25 * (min(high, 1.0) - min(low, 1.0));\n"
	"		}\n"
	"		float steep = length(slope);\n"
	"		if (steep < 0.12) continue;\n"
	"		for (int r = 0; r < 4; r++) {\n"
	"			if (blend[at(p)].z >= 0.8) break;\n"
	"			int best = -1;\n"
	"			for (int a = 0; a < 3; a++) if (a != b && (best < 0 || abs(slope[a]) > abs(slope[best]))) best = a;\n"
	"			int first = best;\n"
	"			for (int a = 0; a < 3; a++) if (a != b && a != first && abs(slope[a]) > 0.5 * abs(slope[first]) && (r & 1) == 1) best = a;\n"
	"			ivec3 q = p + axis[best] * (slope[best] > 0.0 ? 1 : -1);\n"
	"			if (!inside(q) || cell[at(q)].z < 0.5) break;\n"
	"			p = q;\n"
	"		}\n"
	"		if (blend[at(p)].z < 0.5) continue;\n"
	"		vec3 mean = vec3(0.0);\n"
	"		float full = 0.0;\n"
	"		ivec3 lo = max(p - 3, ivec3(0));\n"
	"		ivec3 hi = min(p + 3, n - 1);\n"
	"		for (int z = lo.z; z <= hi.z; z++) for (int y = lo.y; y <= hi.y; y++) for (int x = lo.x; x <= hi.x; x++) {\n"
	"			ivec3 q = ivec3(x, y, z);\n"
	"			int o = at(q);\n"
	"			float w = min(blend[o].z, 1.0);\n"
	"			if (cell[o].z < 0.5 || w < 0.5) continue;\n"
	"			full += w;\n"
	"			mean += w * 0.5 * vec3(u[o].x + u[at(q + axis[0])].x, u[o].y + u[at(q + axis[1])].y, u[o].z + u[at(q + axis[2])].z);\n"
	"		}\n"
	"		rate -= dot(slope / steep, mean / full - vw);\n"
	"		weight += 1.0;\n"
	"	}\n"
	"	if (weight > 0.0) { held[i] = clamp(held[i] - numbers.z * (wets.y - wets.x) * rate / weight, wets.x, wets.y); return; }\n"
	"	if (((c.x + c.y + c.z) & 1) != turn) return;\n"
	"	float mean = 0.5 * (wets.x + wets.y);\n"
	"	float most = 0.0;\n"
	"	for (int k = 0; k < 6; k++) {\n"
	"		ivec3 q = c + axis[k >> 1] * ((k & 1) == 1 ? 1 : -1);\n"
	"		if (!inside(q)) continue;\n"
	"		float there = held[at(q)];\n"
	"		if (there != 0.0 && abs(there - mean) > abs(most)) most = there - mean;\n"
	"	}\n"
	"	held[i] = clamp(mean + 0.95 * most, wets.x, wets.y);\n"
	"}\n";

/* The divergence to take away. */
static const gchar source_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS
	"uniform float hurry;\n"
	"uniform int second;\n"      /* 1: what cells hold too much, not velocities */
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	int i = at(c);\n"
	"	vec4 q = cell[i];\n"
	"	if (q.z < 0.5) return;\n"
	"	if (q.z < 1.5) return;\n"
	"	float out_ = 0.0;\n"
	"	bool air = false;\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		out_ += u[at(c + axis[a])][a] - u[i][a];\n"
	"		if (!shut(at(c + axis[a]), a) && inside(c + axis[a]) && cell[at(c + axis[a])].z == 1.0) air = true;\n"
	"		if (!shut(i, a) && inside(c - axis[a]) && cell[at(c - axis[a])].z == 1.0) air = true;\n"
	"	}\n"
	"	float t = blend[i].z - 1.0;\n"
	"	t = (t < 0.0 && air ? 0.0 : t) * hurry;\n"
	"	cell[i].y = second == 1 ? t * dx / dt : -out_;\n"
	"}\n";

/* Between two cells: how easily pressure moves the liquid, and what is on the
 * other side. */
#define PRESSURE \
	"uniform int second;\n" \
	"float share(float here, float there) { here = min(here, 1.0); there = min(there, 1.0); return clamp((here - 0.5) / max(here - there, 1e-3), 0.25, 1.0); }\n" \
	"uniform int pull;\n" \
	"float skin(int i, int j) {\n" \
	"	float drop = blend[i].z - blend[j].z;\n" \
	"	return mix(blend[i].x, blend[j].x, drop > 1e-3 ? clamp((blend[i].z - 0.5) / drop, 0.0, 1.0) : 1.0);\n" \
	"}\n"

/* What each cell needs to know of its neighbours, so that the sweeps read
 * little: 2 bits for each of the six (1 liquid, 2 air), its right side with
 * what the air adds, and one over the sum of the weights. */
static const gchar prepare_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS PRESSURE
	"layout(std430, binding = 0) writeonly buffer Facts { vec4 fact[]; };\n"
	"layout(std430, binding = 1) buffer Pressures { float p[]; };\n"
	"uniform float again;\n"     /* this step by the last */
	"uniform float most;\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	vec4 q = cell[i];\n"
	"	if (!inside(c) || q.z != 2.0) {\n"
	"		fact[i] = vec4(0.0);\n"
	"		if (second == 0) p[i] = 0.0;\n"
	"		return;\n"
	"	}\n"
	"	int bits = 0;\n"
	"	float sum = q.y;\n"
	"	float diag = 0.0;\n"
	"	float rho = blend[i].y;\n"
	"	for (int k = 0; k < 6; k++) {\n"
	"		int a = k >> 1;\n"
	"		ivec3 d = (k & 1) == 1 ? c + axis[a] : c - axis[a];\n"
	"		if (shut((k & 1) == 1 ? at(d) : i, a)) continue;\n"
	"		int j = at(d);\n"
	"		vec4 o = cell[j];\n"
	"		if (o.z == 2.0) {\n"
	"			diag += 2.0 / (rho + blend[j].y);\n"
	"			bits |= 1 << (2 * k);\n"
	"		} else if (o.z == 1.0) {\n"
	"			float b = 1.0 / (rho * share(blend[i].z, blend[j].z));\n"
	"			if (second == 0 && pull == 1) sum += b * skin(i, j);\n"
	"			diag += b;\n"
	"		}\n"
	"	}\n"
	"	fact[i] = vec4(sum, diag > 0.0 ? 1.0 / diag : 0.0, float(bits), rho);\n"
	"	if (second == 1) p[(n.x + 1) * (n.y + 1) * (n.z + 1) + i] = 0.0;\n"
	"	else p[i] = clamp(p[i] * again, -most, most);\n"
	"}\n";

static const gchar pressure_glsl[] =
	"layout(local_size_x = 8, local_size_y = 4, local_size_z = 4) in;\n" COMMON
	"layout(std430, binding = 0) readonly buffer Facts { vec4 fact[]; };\n"
	"layout(std430, binding = 1) buffer Pressures { float p[]; };\n"
	"uniform int color;\n"
	"uniform int second;\n"
	"uniform int single;\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	c.x = c.x * 2 + ((c.y + c.z + color) & 1);\n"
	"	if (!inside(c)) return;\n"
	"	int i = at(c);\n"
	"	vec4 f = fact[i];\n"
	"	if (f.y == 0.0) return;\n"
	"	int bits = int(f.z);\n"
	"	int base = second * (n.x + 1) * (n.y + 1) * (n.z + 1);\n"
	"	ivec3 s = ivec3(1, n.x + 1, (n.x + 1) * (n.y + 1));\n"
	"	float sum = f.x;\n"
	"	if (single == 1) {\n"
	"		if ((bits & 1) != 0) sum += p[base + i - s.x];\n"
	"		if ((bits & 4) != 0) sum += p[base + i + s.x];\n"
	"		if ((bits & 16) != 0) sum += p[base + i - s.y];\n"
	"		if ((bits & 64) != 0) sum += p[base + i + s.y];\n"
	"		if ((bits & 256) != 0) sum += p[base + i - s.z];\n"
	"		if ((bits & 1024) != 0) sum += p[base + i + s.z];\n"
	"	} else {\n"
	"		for (int k = 0; k < 6; k++) {\n"
	"			if ((bits & (1 << (2 * k))) == 0) continue;\n"
	"			int j = (k & 1) == 1 ? i + s[k >> 1] : i - s[k >> 1];\n"
	"			sum += 2.0 / (f.w + fact[j].w) * p[base + j];\n"
	"		}\n"
	"	}\n"
	"	p[base + i] = mix(p[base + i], sum * f.y, 1.7);\n"
	"}\n";

static const gchar project_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS PRESSURE PARTS
	"uniform int clings;\n"
	PUSHED ("4", "0")
	"layout(std430, binding = 1) readonly buffer Pressures { float p[]; };\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	vec4 v = u[i];\n"
	"	vec4 q = cell[i];\n"
	"	int base = second * (n.x + 1) * (n.y + 1) * (n.z + 1);\n"
	"	q.x = p[base + i];\n"
	"	bool draw = second == 0 && pull == 1;\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		if (watch == 1 && second == 0 && inside(c) && c[a] > 0 && shut(i, a) && is_near(c)) {\n"
	/* and what comes after it leans on that: 8 particles fill a cell */
	"			int j = at(c - axis[a]);\n"
	"			bool up = q.z == 2.0 && cell[j].z == 0.0;\n"
	"			bool down = q.z == 0.0 && cell[j].z == 2.0;\n"
	"			if (up || down) {\n"
	"				vec3 x = origin + (vec3(c) + 0.5) * dx;\n"
	"				vec3 y = x - vec3(axis[a]) * dx;\n"
	"				vec3 m = 0.5 * (x + y);\n"
	"				int k = part_in(up ? y : x);\n"
	"				if (k < 0) k = part_in(m);\n"
	"				if (k >= 0 && above(m, k)) shove(k, m, vec3(axis[a]) * (up ? -8.0 * q.x : 8.0 * p[base + j]));\n"
	"			}\n"
	"		}\n"
	"		if (shut(i, a) || !inside(c) || c[a] == 0) continue;\n"
	"		int j = at(c - axis[a]);\n"
	"		vec4 o = cell[j];\n"
	"		o.x = p[base + j];\n"
	"		if (q.z == 2.0 && o.z == 2.0) v[a] -= 2.0 / (blend[i].y + blend[j].y) * (q.x - o.x);\n"
	"		else if (q.z == 2.0 && o.z == 1.0) v[a] -= (q.x - (draw ? skin(i, j) : 0.0)) / (blend[i].y * share(blend[i].z, blend[j].z));\n"
	"		else if (q.z == 1.0 && o.z == 2.0) v[a] -= ((draw ? skin(j, i) : 0.0) - o.x) / (blend[j].y * share(blend[j].z, blend[i].z));\n"
	"		else if (draw && q.z == 1.0 && o.z == 1.0 && (int(v.w) & (1 << a)) != 0)\n"
	"			v[a] -= (clings == 1 ? clamp((0.5 - 0.5 * (blend[i].z + blend[j].z)) / 0.1, 0.0, 1.0) : max(1.0 - 0.5 * (blend[i].z + blend[j].z) / 0.3, 0.0)) * 2.0 / (blend[i].y + blend[j].y) * (blend[i].x - blend[j].x);\n"
	"	}\n"
	"	spare[i] = v;\n"
	"}\n";

/* Velocities a cell further out, from @spare to @u or back. */
static const gchar spread_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON
	"layout(std430, binding = 2) writeonly buffer To { vec4 u[]; };\n"
	"layout(std430, binding = 7) readonly buffer From { vec4 spare[]; };\n"
	"const ivec3 axis[3] = ivec3[3](ivec3(1, 0, 0), ivec3(0, 1, 0), ivec3(0, 0, 1));\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	vec4 v = spare[i];\n"
	"	int bits = int(v.w);\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		if ((bits & (65 << a)) == (1 << a)) continue;\n"
	"		float s = 0.0;\n"
	"		float w = 0.0;\n"
	"		for (int k = 0; k < 6; k++) {\n"
	"			ivec3 d = (k & 1) == 1 ? c + axis[k >> 1] : c - axis[k >> 1];\n"
	"			if (any(lessThan(d, ivec3(0))) || any(greaterThan(d, n))) continue;\n"
	"			vec4 o = spare[at(d)];\n"
	"			if ((int(o.w) & (9 << a)) != (1 << a)) continue;\n"
	"			s += o[a];\n"
	"			w += 1.0;\n"
	"		}\n"
	"		if (w > 0.0) { v[a] = s / w; bits = (bits | (1 << a) | ((bits & (64 << a)) << 3)) & ~(72 << a); }\n"
	"	}\n"
	"	u[i] = vec4(v.xyz, float(bits));\n"
	"}\n";

/* Velocities from @spare to @u, or join(): what was missing in the pressure. */
static const gchar thick_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" COMMON CELLS
	"layout(std430, binding = 0) readonly buffer Hold { vec4 hold[]; };\n"
	"layout(std430, binding = 1) buffer Pressures { float p[]; };\n"
	"uniform int keep;\n"
	"uniform int early;\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	if (keep == 1) { u[i] = spare[i]; return; }\n"
	"	if (cell[i].z == 2.0)\n"
	"		p[i] += p[(n.x + 1) * (n.y + 1) * (n.z + 1) + i] + (early == 1 ? 0.0 : hold[i].x * cell[i].y);\n"
	"}\n";

/* Back to the particles, which move. */
static const gchar gather_glsl[] =
	"layout(local_size_x = 64) in;\n" COMMON PARTICLES ("") PARTS
	"layout(std430, binding = 2) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 3) readonly buffer Cells { vec4 cell[]; };\n"
	"layout(std430, binding = 4) readonly buffer Solids { uint solid[]; };\n"
	PUSHED ("7", "1")
	"layout(std430, binding = 6) readonly buffer Ways { vec4 way[]; };\n"
	"#ifdef DRIFT\n"
	"layout(std430, binding = 8) readonly buffer Drifts { vec4 drift[]; };\n"
	"#endif\n"
	"uniform int columns;\n"      /* 1: there is liquid on the floors */
	"uniform int room;\n"         /* of the list */
	"uniform float keep;\n"       /* of whirls within a cell */
	"uniform float crowd;\n"      /* how far those too near go apart, in cells */
	"uniform int open;\n"         /* sides without a wall, as LrgAirSides */
	"uniform vec4 weight;\n"
	"uniform int windy;\n"
	"uniform vec4 drops[4];\n" /* of each liquid: density, tension, largest drop */
	/* the wind, from 4 x 4 x 4 places behind the floors */
	"vec3 wind_at(vec3 x) {\n"
	"	vec3 g = clamp(x / vec3(n) * 4.0 - 0.5, vec3(0.0), vec3(2.999));\n"
	"	ivec3 b = ivec3(g);\n"
	"	vec3 f = g - vec3(b);\n"
	"	vec3 v = vec3(0.0);\n"
	"	for (int k = 0; k < 8; k++) {\n"
	"		ivec3 o = ivec3(k & 1, (k >> 1) & 1, k >> 2);\n"
	"		vec3 t = mix(vec3(1.0) - f, f, vec3(o));\n"
	"		ivec3 c = b + o;\n"
	"		v += t.x * t.y * t.z * ground[n.x * n.z + c.x + 4 * (c.y + 4 * c.z)].xyz;\n"
	"	}\n"
	"	return v;\n"
	"}\n"
	/* feel_air() of the processor */
	"vec3 feel_air(vec3 v, vec3 x, ivec3 h, int kind) {\n"
	"	float sum = 0.0;\n"
	"	for (int k = 0; k < 7; k++) {\n"
	"		ivec3 d = ivec3(0);\n"
	"		if (k > 0) d[(k - 1) >> 1] = (k & 1) == 1 ? 1 : -1;\n"
	"		sum += min(cell[at(clamp(h + d, ivec3(0), n - 1))].w, 1.0);\n"
	"	}\n"
	"	float alone = 1.0 - smoothstep(0.08, 0.3, sum / 7.0);\n"
	"	vec4 l = drops[kind];\n"
	"	vec3 w = wind_at(x);\n"
	"	float s = length(v - w);\n"
	"	if (alone > 0.0 && s > 0.01) {\n"
	"		float d = min(min(0.62 * dx, l.z), 12.0 * l.y / (1.2 * s * s));\n"
	"		d = max(d, 1e-4);\n"
	"		float re = s * d / 1.5e-5;\n"
	"		float c = 24.0 / re + 6.0 / (1.0 + sqrt(re)) + 0.4 + 0.25 * pow(d / l.z, 4.0);\n"
	"		float k = 0.75 * c * 1.2 / l.x * s / d;\n"
	"		v += alone * (w - v) * (k * dt / (1.0 + k * dt));\n"
	"	}\n"
	"	if (alone < 1.0 && (h.y + 1 >= n.y || cell[at(h + ivec3(0, 1, 0))].z == 1.0) && (int(u[at(h + ivec3(0, 1, 0))].w) & 16) == 0) {\n"
	"		vec2 r = w.xz - v.xz;\n"
	"		float full = max(min(cell[at(h)].w, 1.0), 0.3);\n"
	"		v.xz += (1.0 - alone) * r * (dt * 1.2 * 0.0013 * length(r) / (l.x * dx * full));\n"
	"	}\n"
	"	return v;\n"
	"}\n"	"vec3 sampled(vec3 x) {\n"
	"	vec3 v = vec3(0.0);\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		vec3 off = vec3(0.5);\n"
	"		off[a] = 0.0;\n"
	"		vec3 g = clamp(x - off, vec3(0.0), vec3(n) - 0.501 - off);\n"
	"		ivec3 b = ivec3(floor(g));\n"
	"		vec3 f = g - vec3(b);\n"
	"		for (int k = 0; k < 8; k++) {\n"
	"			ivec3 o = ivec3(k & 1, (k >> 1) & 1, k >> 2);\n"
	"			vec3 t = mix(vec3(1.0) - f, f, vec3(o));\n"
	"			v[a] += t.x * t.y * t.z * way[at(min(b + o, n))][a];\n"
	"		}\n"
	"	}\n"
	"	return v;\n"
	"}\n"
	/* see the functions of the same names on the processor */
	"bool stop_at(int k, vec3 from, inout vec3 to, out vec3 m) {\n"
	"	float margin = 0.1 * dx;\n"
	"	float d = part_distance(k, to, m);\n"
	"	vec3 x = from + part_velocity(k, from) * dt;\n"
	"	vec3 way = to - x;\n"
	"	float len = length(way);\n"
	"	float went = 0.0;\n"
	"	if (d - margin >= len || len < 1e-3 * dx) return false;\n"
	"	for (int i = 0; i < 16; i++) {\n"
	"		vec3 q = x + way * (went / len);\n"
	"		float s = part_distance(k, q, m) - margin;\n"
	"		if (i == 0 && s < -margin) return false;\n"
	"		if (s < 0.01 * dx) {\n"
	"			vec3 left = way * (1.0 - went / len);\n"
	"			float into = dot(left, m);\n"
	"			if (into >= 0.0) return false;\n"
	"			to = q + left - into * m;\n"
	"			return true;\n"
	"		}\n"
	"		went += s;\n"
	"		if (went >= len) return false;\n"
	"	}\n"
	"	return false;\n"
	"}\n"
	"void touch(int k, vec3 w, vec3 m, int kind, inout vec3 v) {\n"
	"	float into = dot(v - part_velocity(k, w), m);\n"
	"	if (into >= 0.0) return;\n"
	"	if (watch == 1 && above(w, k)) shove(k, w, m * into * weight[kind]);\n"
	"	v -= m * into;\n"
	"}\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots) return;\n"
	"	Particle q = p[i];\n"
	"	if (q.a.w < 0.0) return;\n"
	"	vec3 x = (q.a.xyz - origin) / dx;\n"
	"	vec3 v = vec3(0.0);\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		vec3 off = vec3(0.5);\n"
	"		off[a] = 0.0;\n"
	"		vec3 g = clamp(x - off, vec3(0.0), vec3(n) - 0.501 - off);\n"
	"		ivec3 b = ivec3(floor(g));\n"
	"		vec3 f = g - vec3(b);\n"
	"		vec3 grad = vec3(0.0);\n"
	"		int bits = 0;\n"
	"		vec2 span = vec2(1e30, -1e30);\n"
	"		for (int k = 0; k < 8; k++) {\n"
	"			ivec3 o = ivec3(k & 1, (k >> 1) & 1, k >> 2);\n"
	"			vec3 t = mix(vec3(1.0) - f, f, vec3(o));\n"
	"			vec3 e = vec3(o) * 2.0 - 1.0;\n"
	"			vec4 near = u[at(min(b + o, n))];\n"
	"			float s = near[a];\n"
	"			bits |= int(near.w);\n"
	"			span = vec2(min(span.x, s), max(span.y, s));\n"
	"			v[a] += t.x * t.y * t.z * s;\n"
	"			grad += s * vec3(e.x * t.y * t.z, e.y * t.x * t.z, e.z * t.x * t.y);\n"
	"		}\n"
	"		if ((bits & (512 << a)) != 0) {\n"        /* hold_back() */
	"			vec3 up = max(grad * (1.0 - f), -grad * f);\n"
	"			vec3 down = max(-grad * (1.0 - f), grad * f);\n"
	"			float rise = up.x + up.y + up.z;\n"
	"			float fall = down.x + down.y + down.z;\n"
	"			float part = 1.0;\n"
	"			if (rise > span.y - v[a]) part = min(part, max(span.y - v[a], 0.0) / rise);\n"
	"			if (fall > v[a] - span.x) part = min(part, max(v[a] - span.x, 0.0) / fall);\n"
	"			grad *= part;\n"
	"		}\n"
	"		q.c[a].xyz = grad / dx * keep;\n"
	"	}\n"
	"	ivec3 h = clamp(ivec3(x), ivec3(0), n - 1);\n"
	"	vec3 move = sampled(x + 0.5 * dt / dx * v) * (dt / dx);\n"
	"	if (windy == 1) v = feel_air(v, x, h, int(q.a.w));\n"
	"	vec4 full = cell[at(h)];\n"
	"	if (full.w >= 1.5 && full.z == 2.0) {\n"
	"		for (int a = 0; a < 3; a++) {\n"
	"			ivec3 e = ivec3(0);\n"
	"			e[a] = 1;\n"
	"			float below = h[a] > 0 && (int(u[at(h)].w) & (8 << a)) == 0 ? cell[at(h - e)].w : full.w;\n"
	"			float above = (int(u[at(h + e)].w) & (8 << a)) == 0 ? cell[at(h + e)].w : full.w;\n"
	"			move[a] += crowd * clamp(below - above, -1.0, 1.0);\n"
	"		}\n"
	"	}\n"
	"#ifdef DRIFT\n"
	"	move += clamp(drift[i].xyz / dx, vec3(-0.5), vec3(0.5));\n"
	"#endif\n"
	"	int pieces = clamp(int(ceil(max(abs(move.x), max(abs(move.y), abs(move.z))))), 1, 6);\n"
	"	for (int s = 0; s < pieces; s++) {\n"
	"		for (int a = 0; a < 3; a++) {\n"
	"			ivec3 c = clamp(ivec3(floor(x)), ivec3(0), n - 1);\n"
	"			float y = x[a] + clamp(move[a] / float(pieces), -1.0, 1.0);\n"
	"			ivec3 d = c;\n"
	"			int face = 0;\n"
	"			if (y >= float(c[a] + 1)) { d[a] += 1; face = at(d); }\n"
	"			else if (y < float(c[a])) { d[a] -= 1; face = at(c); }\n"
	"			if (d[a] != c[a]) {\n"
	"				bool shut = d[a] < 0 || d[a] >= n[a] || ((solid[face >> 2] >> uint((face & 3) * 8)) & (2u << uint(a))) != 0u;\n"
	"				if (shut) {\n"
	"					y = d[a] > c[a] ? float(c[a] + 1) - 0.01 : float(c[a]) + 0.01;\n"
	"					v[a] = 0.0;\n"
	"				}\n"
	"			}\n"
	"			x[a] = y;\n"
	"		}\n"
	"	}\n"
	"	vec3 w = origin + x * dx;\n"
	"	bool near = is_near(ivec3(x)) || is_near(ivec3((q.a.xyz - origin) / dx));\n"
	"	bool met = near;\n"
	"	for (int s = 0; s < 2 && met; s++) {\n"
	"		met = false;\n"
	"		for (int k = 0; k < parts; k++) {\n"
	"			vec3 m;\n"
	"			if (stop_at(k, q.a.xyz, w, m)) { met = true; touch(k, w, m, int(q.a.w), v); }\n"
	"		}\n"
	"	}\n"
	"	for (int k = near ? 0 : parts; k < parts; k++) {\n"
	"		vec3 m;\n"
	"		float d = part_distance(k, w, m);\n"
	"		if (d < 0.12 * dx) {\n"
	"			w += m * max(0.1 * dx - d, 0.0);\n"
	"			touch(k, w, m, int(q.a.w), v);\n"
	"		}\n"
	"	}\n"
	"	w = clamp(w, origin + 0.01 * dx, origin + (vec3(n) - 0.01) * dx);\n"
	"	ivec3 c = clamp(ivec3(floor((w - origin) / dx)), ivec3(0), n - 1);\n"
	"	q.a.xyz = w;\n"
	"	q.b = vec4(v, min(cell[at(c)].w, 4.0));\n"
	"	atomicMax(fastest, int(length(v) * 1000.0));\n"
	"	if (columns == 1 || open != 0) {\n"
	"		vec4 g = ground[c.x + n.x * c.z];\n"
	"		bool out_ = false;\n"
	"		for (int a = 0; a < 3; a++)\n"
	"			out_ = out_ || (c[a] == 0 && (open & (1 << (2 * a))) != 0) || (c[a] == n[a] - 1 && (open & (2 << (2 * a))) != 0);\n"
	"		if (out_ || (columns == 1 && g.y > 0.0 && w.y < g.x)) {\n"
	"			int k = atomicAdd(gone, 1);\n"
	"			if (k < room) {\n"
	"				list[k * 2] = vec4(w, intBitsToFloat(i + " G_STRINGIFY (GONE_SLOT) "));\n"
	"				list[k * 2 + 1] = q.b;\n"
	"				q.a.w = -1.0;\n"
	"			}\n"
	"		}\n"
	"	}\n"
	"	p[i] = q;\n"
	"}\n";

/* look_cpu(): the thickest run of liquid in each column. */
static const gchar look_glsl[] =
	"layout(local_size_x = 8, local_size_y = 8) in;\n"
	"uniform ivec3 n;\n"
	"uniform vec3 origin;\n"
	"uniform float dx;\n"
	"struct Column { vec4 a; vec4 b; };\n"
	"layout(std430, binding = 1) writeonly buffer Seen { Column seen[]; };\n"
	"layout(std430, binding = 2) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 3) readonly buffer Cells { vec4 cell[]; };\n"
	"layout(std430, binding = 4) readonly buffer Solids { uint solid[]; };\n"
	"layout(std430, binding = 6) readonly buffer Mix { vec4 blend[]; };\n"
	"int at(ivec3 c) { return c.x + (n.x + 1) * (c.y + (n.y + 1) * c.z); }\n"
	"void main() {\n"
	"	ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
	"	if (p.x >= n.x || p.y >= n.z) return;\n"
	"	Column best = Column(vec4(0.0), vec4(0.0));\n"
	"	Column run = best;\n"
	"	int start = -1;\n"
	"	int top = -1;\n"
	"	bool part = false;\n"
	"	int under = 0;\n"         /* 0 the floor, 1 liquid, 2 a thing */
	"	int gap = 0;\n"           /* cells of air above that */
	"	bool stands = false;\n"
	"	for (int y = 0; y <= n.y; y++) {\n"
	"		int i = at(ivec3(p.x, y, p.y));\n"
	"		int type = y == n.y ? 1 : int(cell[i].z);\n"
	"		if (type == 2) {\n"
	"			if (start < 0) { start = y; run = Column(vec4(0.0), vec4(0.0)); stands = gap <= 2; }\n"
	"			top = y;\n"
	"			run.a.y += 0.5 * (u[i].x + u[at(ivec3(p.x + 1, y, p.y))].x);\n"
	"			run.a.z += 0.5 * (u[i].y + u[at(ivec3(p.x, y + 1, p.y))].y);\n"
	"			run.a.w += 0.5 * (u[i].z + u[at(ivec3(p.x, y, p.y + 1))].z);\n"
	"			run.b.y += blend[i].y;\n"
	"			run.b.z += 1.0;\n"
	"			run.b.w = 1.0;\n"
	"			continue;\n"
	"		}\n"
	"		if (type == 0 && ((solid[i >> 2] >> uint((i & 3) * 8)) & 1u) == 0u) {\n"
	"			part = true;\n"
	"			if (start < 0) { under = 2; gap = 0; } else run.b.w = 2.0;\n"
	"			continue;\n"
	"		}\n"
	/* on a thing it is what lies there, if it does not fall on it */
	"		if (start >= 0 && under == 2) {\n"
	"			run.b.w = 2.0;\n"
	"			if (abs(run.a.z / run.b.z) > 1.0) stands = false;\n"
	"		}\n"
	"		if (start >= 0 && stands && run.b.z > best.b.z) {\n"
	"			int low = max(start, top - 2);\n"
	"			float sum = 0.0;\n"
	"			for (int k = low; k <= min(top + 2, n.y - 1); k++) sum += blend[at(ivec3(p.x, k, p.y))].z;\n"
	"			best = run;\n"
	"			best.a.yzw /= run.b.z;\n"
	"			best.b.y /= run.b.z;\n"
	"			best.b.x = origin.y + float(start) * dx;\n"
	"			best.a.x = origin.y + (float(low) + sum) * dx;\n"
	"		}\n"
	"		if (start >= 0) { under = 1; gap = 0; }\n"
	"		start = -1;\n"
	"		if (type == 0) { under = 0; gap = 0; } else gap++;\n"
	"	}\n"
	"	if (part && best.b.z == 0.0) best.b.w = 2.0;\n"
	"	seen[p.x + n.x * p.y] = best;\n"
	"}\n";
