/* lrg-liquid-mix-glsl.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The programs of lrg-liquid-mix.c for the graphics card.  They do what the
 * functions there named beside them do.  Not installed.
 */

#pragma once

/* The grid, and CardNumbers: what liquids and matters are. */
#define MIX_COMMON \
	"uniform ivec3 n;\n" \
	"uniform vec3 origin;\n" \
	"uniform float dx;\n" \
	"uniform float dt;\n" \
	"uniform vec3 gravity;\n" \
	"int at(ivec3 c) { return c.x + (n.x + 1) * (c.y + (n.y + 1) * c.z); }\n" \
	"bool inside(ivec3 c) { return all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, n)); }\n" \
	"const ivec3 axis[3] = ivec3[3](ivec3(1, 0, 0), ivec3(0, 1, 0), ivec3(0, 0, 1));\n" \
	"ivec3 cell_of(vec3 x) { return clamp(ivec3((x - origin) / dx), ivec3(0), n - 1); }\n" \
	"struct Liquid { vec4 a; vec4 b; vec4 c; vec4 d; vec4 e; };\n" \
	"struct Matter { vec4 a; vec4 b; };\n" \
	"layout(std430, binding = 7) readonly buffer Numbers {\n" \
	"	ivec4 counts;\n" \
	"	vec4 air;\n" \
	"	vec4 more;\n" \
	"	Liquid liquid[4];\n" \
	"	Matter matter[3];\n" \
	"	vec4 pair[16];\n" \
	"	vec4 rule[16];\n" \
	"};\n"

#define MIX_PARTICLES \
	"struct Particle { vec4 a; vec4 b; vec4 c[3]; };\n" \
	"layout(std430, binding = 0) buffer Particles { Particle p[]; };\n" \
	"uniform int slots;\n" \
	"int phase_of(float kind) { return int(liquid[int(kind)].e.y); }\n"

/* CellMean */
#define MIX_MEANS \
	"struct Mean { vec4 a; vec4 share; vec4 rest; vec4 heat; vec4 sink; };\n"

/* warmth_of(), _lrg_liquid_log_viscosity(), traits_of() */
#define MIX_LAWS \
	"void warmth(vec4 share, float heat, out float t, out float room) {\n" \
	"	int most = 0;\n" \
	"	room = 0.0;\n" \
	"	for (int i = 0; i < counts.x; i++) {\n" \
	"		room += share[i] * liquid[i].b.w;\n" \
	"		if (share[i] > share[most]) most = i;\n" \
	"	}\n" \
	"	room = max(room, 1.0);\n" \
	"	t = heat + 273.15;\n" \
	"	vec4 f = liquid[most].d;\n" \
	"	if (share[most] > 2.0 / 3.0 && f.x > 0.0) {\n" \
	"		float below = f.x - t;\n" \
	"		if (below > 0.0) t = below >= f.y + f.z ? t + f.z : f.x - below * f.y / (f.y + f.z);\n" \
	"	}\n" \
	"	t = clamp(t, 1.0, 1e5);\n" \
	"}\n" \
	"float log_thick(int i, float t) {\n" \
	"	vec4 a = liquid[i].a;\n" \
	"	vec4 f = liquid[i].d;\n" \
	"	float m = a.y;\n" \
	"	if (a.z != 0.0) m += a.z * (1.0 / (max(t, a.w + 1.0) - a.w) - 1.0 / (liquid[i].b.x - a.w));\n" \
	"	if (f.x > 0.0 && t < f.x) {\n" \
	"		float solid = clamp((f.x - t) / max(f.y, 0.1), 0.0, 1.0);\n" \
	"		float room = 1.0 - solid / 0.6;\n" \
	"		m = room > 1e-3 ? m - 2.5 * log(room) : 13.815510558;\n" \
	"	}\n" \
	"	return clamp(m, -16.118095651, 13.815510558);\n" \
	"}\n" \
	"vec3 traits(vec4 share, vec3 carried, float heat, float shear) {\n" \
	"	vec4 logs = vec4(0.0);\n" \
	"	vec4 own = vec4(0.0);\n" \
	"	float density = 0.0;\n" \
	"	float tension = 0.0;\n" \
	"	float yield = 0.0;\n" \
	"	float thick = 0.0;\n" \
	"	float grains = 0.0;\n" \
	"	float packing = 0.6;\n" \
	"	float t;\n" \
	"	float room;\n" \
	"	warmth(share, heat, t, room);\n" \
	"	for (int i = 0; i < counts.x; i++) {\n" \
	"		if (share[i] <= 0.0) continue;\n" \
	"		Liquid l = liquid[i];\n" \
	"		float x = clamp(t - l.b.x, -500.0, 500.0);\n" \
	"		own[i] = share[i] * l.a.x * clamp(1.0 - x * (l.c.x + x * (l.c.y + x * l.c.z)), 0.5, 1.5);\n" \
	"		logs[i] = log_thick(i, share[i] > 2.0 / 3.0 ? t : max(t, l.d.x));\n" \
	"		density += own[i];\n" \
	"		tension += share[i] * max(l.b.y + l.b.z * (t - l.b.x), 0.0);\n" \
	"		yield += share[i] * share[i] * l.c.w;\n" \
	"	}\n" \
	"	density = max(density, 1.0);\n" \
	"	own /= density;\n" \
	"	thick = dot(own, logs);\n" \
	"	for (int i = 0; i < counts.x; i++)\n" \
	"		for (int j = i + 1; j < counts.x; j++) {\n" \
	"			if (own[i] <= 0.0 || own[j] <= 0.0) continue;\n" \
	"			vec4 r = pair[i * 4 + j];\n" \
	"			float both = own[i] + own[j];\n" \
	"			float s = (r.w > 0.5 ? own[i] : own[j]) / both;\n" \
	"			float more = r.w > 0.5 ? logs[i] - logs[j] : logs[j] - logs[i];\n" \
	"			float below = r.x * s + r.y * (1.0 - s);\n" \
	"			float extra = r.z * s * (1.0 - s);\n" \
	"			if (below > 1e-6) extra -= more * r.x * r.y * s * (1.0 - s) / below;\n" \
	"			thick += both * extra;\n" \
	"		}\n" \
	"	for (int i = 0; i < counts.y; i++) {\n" \
	"		vec4 m = matter[i].a;\n" \
	"		density += carried[i] * (1.0 - density * (1.0 - m.z) / m.x);\n" \
	"		if (m.y <= 0.0) continue;\n" \
	"		grains += carried[i] / m.x;\n" \
	"		packing = m.w;\n" \
	"	}\n" \
	"	density = max(density, 1.0);\n" \
	"	if (grains > 0.0) thick -= 2.5 * packing * log(max(1.0 - grains / packing, 0.02));\n" \
	"	if (yield > 0.0) thick = 2.0 * log(exp(0.5 * thick) + sqrt(yield / (shear + 1e-3)));\n" \
	"	return vec3(density / liquid[0].a.x, min(thick, 13.815510558), tension);\n" \
	"}\n"

/* New particles, and what they bring. */
static const gchar mix_put_glsl[] =
	"layout(local_size_x = 64) in;\n"
	"struct New { ivec4 slot; vec4 share; vec4 rest; };\n"
	"layout(std430, binding = 1) readonly buffer News { New fresh[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Loads { vec4 load[]; };\n"
	"uniform int count;\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= count) return;\n"
	"	load[fresh[i].slot.x * 2] = fresh[i].share;\n"
	"	load[fresh[i].slot.x * 2 + 1] = fresh[i].rest;\n"
	"}\n";

/* Every particle as its liquid is, once. */
static const gchar mix_fill_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	"layout(std430, binding = 2) writeonly buffer Loads { vec4 load[]; };\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots || p[i].a.w < 0.0) return;\n"
	"	int k = int(p[i].a.w);\n"
	"	vec4 s = vec4(0.0);\n"
	"	s[k] = 1.0;\n"
	"	load[i * 2] = s;\n"
	"	load[i * 2 + 1] = vec4(0.0, 0.0, 0.0, liquid[k].e.z);\n"
	"}\n";

static const gchar mix_wipe_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	MIX_COMMON
	"layout(std430, binding = 1) writeonly buffer Counts { ivec4 count[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Sums { uint sum[]; };\n"
	"uniform int loaded;\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	count[i] = ivec4(0);\n"
	"	if (loaded == 1) for (int k = 0; k < 12; k++) sum[i * 12 + k] = 0u;\n"
	"}\n";

/* count_layers(): first how many of each phase a cell has. */
static const gchar mix_count_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	"layout(std430, binding = 1) buffer Counts { int count[]; };\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots || p[i].a.w < 0.0) return;\n"
	"	atomicAdd(count[at(cell_of(p[i].a.xyz)) * 4 + phase_of(p[i].a.w)], 1);\n"
	"}\n";

/* Then the sums over those of the phase there is most of. */
static const gchar mix_sum_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	"layout(std430, binding = 1) readonly buffer Counts { ivec4 count[]; };\n"
	"layout(std430, binding = 2) buffer Sums { uint sum[]; };\n"
	"layout(std430, binding = 3) readonly buffer Loads { vec4 load[]; };\n"
	"void add(int k, float v) {\n"
	"	if (v == 0.0) return;\n"
	"	uint old = sum[k];\n"
	"	for (int i = 0; i < 1000; i++) {\n"
	"		uint got = atomicCompSwap(sum[k], old, floatBitsToUint(uintBitsToFloat(old) + v));\n"
	"		if (got == old) return;\n"
	"		old = got;\n"
	"	}\n"
	"}\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots || p[i].a.w < 0.0) return;\n"
	"	int k = at(cell_of(p[i].a.xyz));\n"
	"	ivec4 c = count[k];\n"
	"	int most = 0;\n"
	"	for (int q = 1; q < counts.z; q++) if (c[q] > c[most]) most = q;\n"
	"	vec4 share = load[i * 2];\n"
	"	vec4 rest = load[i * 2 + 1];\n"
	"	float room = 0.0;\n"
	"	for (int q = 0; q < counts.x; q++) room += share[q] * liquid[q].b.w;\n"
	"	room = max(room, 1.0);\n"
	"	add(k * 12 + 10, room * rest.w);\n"
	"	add(k * 12 + 11, room);\n"
	"	if (phase_of(p[i].a.w) != most) return;\n"
	"	add(k * 12, 1.0);\n"
	"	for (int q = 0; q < 4; q++) add(k * 12 + 1 + q, share[q]);\n"
	"	for (int q = 0; q < 3; q++) add(k * 12 + 5 + q, rest[q]);\n"
	"	add(k * 12 + 8, room * rest.w);\n"
	"	add(k * 12 + 9, room);\n"
	"}\n";

/* blur_layers() */
static const gchar mix_blur_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	MIX_COMMON
	"layout(std430, binding = 1) readonly buffer Counts { ivec4 count[]; };\n"
	"layout(std430, binding = 2) writeonly buffer Parts { vec4 part[]; };\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	vec4 s = vec4(0.0);\n"
	"	for (int z = -1; z <= 1; z++) for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
	"		ivec3 d = c + ivec3(x, y, z);\n"
	"		if (inside(d)) s += float((2 - abs(x)) * (2 - abs(y)) * (2 - abs(z))) * vec4(count[at(d)]);\n"
	"	}\n"
	"	float all_ = s.x + s.y + s.z + s.w;\n"
	"	part[at(c)] = all_ > 0.0 ? s / all_ : vec4(0.0);\n"
	"}\n";

/* part_layers() */
static const gchar mix_drift_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	"layout(std430, binding = 1) readonly buffer Counts { ivec4 count[]; };\n"
	"layout(std430, binding = 2) readonly buffer Parts { vec4 part[]; };\n"
	"layout(std430, binding = 3) writeonly buffer Drifts { vec4 drift[]; };\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots) return;\n"
	"	drift[i] = vec4(0.0);\n"
	"	if (p[i].a.w < 0.0) return;\n"
	"	int me = phase_of(p[i].a.w);\n"
	"	vec3 x = p[i].a.xyz;\n"
	"	int k = at(cell_of(x));\n"
	"	vec4 c = vec4(count[k]);\n"
	"	float all_ = c.x + c.y + c.z + c.w;\n"
	"	if (c[me] >= all_) return;\n"
	"	vec3 g = clamp((x - origin) / dx - 0.5, vec3(0.0), vec3(n) - 1.001);\n"
	"	ivec3 b = ivec3(g);\n"
	"	vec3 f = g - vec3(b);\n"
	"	vec4 sx = vec4(0.0);\n"
	"	vec4 sy = vec4(0.0);\n"
	"	vec4 sz = vec4(0.0);\n"
	"	for (int e = 0; e < 8; e++) {\n"
	"		ivec3 o = ivec3(e & 1, (e >> 1) & 1, e >> 2);\n"
	"		vec3 t = mix(vec3(1.0) - f, f, vec3(o));\n"
	"		vec3 s = vec3(o) * 2.0 - 1.0;\n"
	"		vec4 v = part[at(b + o)] / dx;\n"
	"		sx += v * s.x * t.y * t.z;\n"
	"		sy += v * s.y * t.x * t.z;\n"
	"		sz += v * s.z * t.x * t.y;\n"
	"	}\n"
	"	vec3 out_ = vec3(0.0);\n"
	"	for (int j = 0; j < counts.z; j++) {\n"
	"		float share = c[j] / all_;\n"
	"		if (j == me || share <= 0.0) continue;\n"
	"		vec3 way = vec3(sx[me] - sx[j], sy[me] - sy[j], sz[me] - sz[j]);\n"
	"		float len = length(way);\n"
	"		vec4 here = part[k];\n"
	"		bool drops = here[me] < here[j];\n"
	"		vec4 r = drops ? rule[me * 4 + j] : rule[j * 4 + me];\n"
	"		float v = (drops ? r.x : -r.x) * pow(max(1.0 - min(here[me], here[j]), 1e-3), r.y - 1.0);\n"
	"		if (more.x > 0.0) out_ -= share * v * gravity / more.x;\n"
	"		if (len > 1e-3 / dx) out_ += share * r.w * way / len;\n"
	"	}\n"
	"	out_ *= dt;\n"
	"	float far = length(out_);\n"
	"	if (far > 0.4 * dx) out_ *= 0.4 * dx / far;\n"
	"	drift[i] = vec4(out_, 0.0);\n"
	"}\n";

/* mean_layers() */
static const gchar mix_mean_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	MIX_COMMON
	MIX_MEANS
	MIX_LAWS
	"layout(std430, binding = 0) writeonly buffer Means { Mean mean[]; };\n"
	"layout(std430, binding = 1) readonly buffer Counts { ivec4 count[]; };\n"
	"layout(std430, binding = 2) readonly buffer Sums { float sum[]; };\n"
	"layout(std430, binding = 3) readonly buffer Speeds { vec4 u[]; };\n"
	"float across(ivec3 c, int b, int way, int a) {\n"
	"	bool wall = way > 0 ? c[b] + 1 >= n[b] : c[b] == 0;\n"
	"	ivec3 j = wall ? c : c + way * axis[b];\n"
	"	float s = u[at(j)][a] + u[at(j + axis[a])][a];\n"
	"	return wall ? -s : s;\n"
	"}\n"
	"float shear_at(ivec3 c, int i) {\n"
	"	float s = 0.0;\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		float own = u[at(c + axis[a])][a] - u[i][a];\n"
	"		s += 2.0 * own * own;\n"
	"		for (int b = a + 1; b < 3; b++) {\n"
	"			float d = 0.0;\n"
	"			if (more.y > 0.0 || (c[b] > 0 && c[b] + 1 < n[b])) d += 0.25 * (across(c, b, 1, a) - across(c, b, -1, a));\n"
	"			if (more.y > 0.0 || (c[a] > 0 && c[a] + 1 < n[a])) d += 0.25 * (across(c, a, 1, b) - across(c, a, -1, b));\n"
	"			s += d * d;\n"
	"		}\n"
	"	}\n"
	"	return sqrt(s) / dx;\n"
	"}\n"
	"float grain_speed(vec4 m, float density, float thick, float much) {\n"
	"	float excess = (m.x - density) / density * more.x;\n"
	"	float nu = max(thick, 1e-7) / density;\n"
	"	float share = max(much, 0.0) / m.x;\n"
	"	float room = 1.0 - share / m.w;\n"
	"	if (m.y <= 0.0 || room <= 0.0 || excess == 0.0) return 0.0;\n"
	"	float alone = excess * m.y * m.y / (18.0 * nu + sqrt(0.33 * abs(excess) * m.y * m.y * m.y));\n"
	"	float re = abs(alone) * m.y / nu;\n"
	"	float power = re < 0.2 ? 4.65 : re < 1.0 ? 4.35 * pow(re, -0.03) : re < 500.0 ? 4.45 * pow(re, -0.1) : 2.39;\n"
	"	return alone * pow(max(1.0 - share, 1e-3), power) * min(1.0, 4.0 * room);\n"
	"}\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	Mean m;\n"
	"	m.a = m.share = m.rest = m.heat = m.sink = vec4(0.0);\n"
	"	int s = i * 12;\n"
	"	if (inside(c) && sum[s + 11] > 0.0) {\n"
	"		ivec4 k = count[i];\n"
	"		int most = 0;\n"
	"		for (int q = 1; q < counts.z; q++) if (k[q] > k[most]) most = q;\n"
	"		float number = sum[s];\n"
	"		m.share = vec4(sum[s + 1], sum[s + 2], sum[s + 3], sum[s + 4]) / number;\n"
	"		m.rest = vec4(vec3(sum[s + 5], sum[s + 6], sum[s + 7]) / number, sum[s + 10] / sum[s + 11]);\n"
	"		float t;\n"
	"		float room;\n"
	"		warmth(m.share, m.rest.w, t, room);\n"
	"		m.a = vec4(number, float(most), t, shear_at(c, i));\n"
	"		m.heat = vec4(sum[s + 8] / number, sum[s + 11], 0.0, 0.0);\n"
	"		for (int q = 0; q < counts.x; q++) m.heat.zw += m.share[q] * vec2(liquid[q].d.w, liquid[q].e.x);\n"
	"		vec3 w = traits(m.share, m.rest.xyz, m.rest.w, 1e6);\n"
	"		m.sink.x = exp(w.y);\n"
	"		for (int q = 0; q < counts.y; q++) m.sink[1 + q] = grain_speed(matter[q].a, w.x * liquid[0].a.x, m.sink.x, m.rest[q]);\n"
	"	}\n"
	"	mean[i] = m;\n"
	"}\n";

/* trade_layers() */
static const gchar mix_trade_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	MIX_COMMON
	MIX_MEANS
	"struct Change { vec4 a; vec4 share; vec4 rest; };\n"
	"layout(std430, binding = 0) readonly buffer Means { Mean mean[]; };\n"
	"layout(std430, binding = 1) writeonly buffer Changes { Change change[]; };\n"
	"layout(std430, binding = 3) readonly buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 4) readonly buffer Solids { uint solid[]; };\n"
	"layout(std430, binding = 5) readonly buffer Cells { vec4 cell[]; };\n"
	"bool walled(int node, int a) { return ((solid[node >> 2] >> uint((node & 3) * 8)) & (2u << uint(a))) != 0u; }\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (any(greaterThan(c, n))) return;\n"
	"	int i = at(c);\n"
	"	Change d;\n"
	"	d.a = d.share = d.rest = vec4(0.0);\n"
	"	Mean me = mean[i];\n"
	"	float area = dt / (dx * dx);\n"
	"	for (int e = 0; e < 6 && me.a.x > 0.0; e++) {\n"
	"		int a = e >> 1;\n"
	"		bool up = (e & 1) == 1;\n"
	"		bool edge = up ? c[a] + 1 >= n[a] : c[a] == 0;\n"
	"		int j = edge ? i : at(up ? c + axis[a] : c - axis[a]);\n"
	"		Mean it = mean[j];\n"
	"		bool shut = edge || walled(up ? j : i, a);\n"
	"		if (!shut && it.a.x <= 0.0 && u[j].w != 0.0 && cell[j].z < 0.5) shut = true;\n"
	"		if (shut || it.a.x <= 0.0) {\n"
	"			float to = shut ? air.z : air.x;\n"
	"			float w = shut ? air.w : air.y;\n"
	"			if (w <= 0.0) continue;\n"
	"			if (!shut) w += me.heat.w * 5.670374e-8 * (me.a.z * me.a.z + to * to) * (me.a.z + to);\n"
	"			w = 1.0 / (1.0 / w + 0.5 * dx / max(me.heat.z, 1e-3));\n"
	"			w *= min(2.0 * me.a.x / 8.0, 1.0);\n"
	"			d.a.z += min(8.0 * w * dt / dx, me.heat.y / 7.0) * (to - me.a.z);\n"
	"			continue;\n"
	"		}\n"
	"		float flow = 2.0 * me.heat.z * it.heat.z / max(me.heat.z + it.heat.z, 1e-6);\n"
	"		d.a.z += min(8.0 * flow * area, min(me.heat.y, it.heat.y) / 7.0) * (it.a.z - me.a.z);\n"
	"		if (me.a.y != it.a.y) continue;\n"
	"		float both = min(me.a.x, it.a.x);\n"
	"		float stir = 0.0289 / 0.7 * dx * dx * 0.5 * (me.a.w + it.a.w);\n"
	"		flow = min((stir + 1e-9) * area, 1.0 / 7.0);\n"
	"		d.a.x += flow * both / me.a.x;\n"
	"		d.share += flow * both * (it.share - me.share);\n"
	"		d.a.y += flow * both * (it.heat.x - me.heat.x);\n"
	"		for (int k = 0; k < counts.y; k++) {\n"
	"			vec4 m = matter[k].a;\n"
	"			float thin = 1e-3 / max(0.5 * (me.sink.x + it.sink.x), 1e-3);\n"
	"			float down = more.x > 0.0 ? (up ? 1.0 : -1.0) * gravity[a] / more.x : 0.0;\n"
	"			float spread = min((stir + matter[k].b.x * thin) * area, 1.0 / 7.0);\n"
	"			d.rest[k] += spread * both * (it.rest[k] - me.rest[k]);\n"
	"			d.a.x += max(spread - flow, 0.0) * both / me.a.x;\n"
	"			if (m.y <= 0.0 || down == 0.0) continue;\n"
	"			bool out_ = down * me.sink[1 + k] > 0.0;\n"
	"			float from = out_ ? me.rest[k] * me.a.x : it.rest[k] * it.a.x;\n"
	"			float speed = abs(down * (out_ ? me.sink[1 + k] : it.sink[1 + k]));\n"
	"			float left = max(m.w * m.x - (out_ ? it.rest[k] : me.rest[k]), 0.0) * (out_ ? it.a.x : me.a.x);\n"
	"			float q = min(min(speed * dt / dx, 0.16) * from, left * 0.16);\n"
	"			d.rest[k] += out_ ? -q : q;\n"
	"			if (out_ && from > 0.0) d.a.x += q / from;\n"
	"		}\n"
	"	}\n"
	"	change[i] = d;\n"
	"}\n";

/* load_layers() */
static const gchar mix_load_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	MIX_MEANS
	MIX_LAWS
	"struct Change { vec4 a; vec4 share; vec4 rest; };\n"
	"layout(std430, binding = 1) readonly buffer Changes { Change change[]; };\n"
	"layout(std430, binding = 2) readonly buffer Means { Mean mean[]; };\n"
	"layout(std430, binding = 3) buffer Loads { vec4 load[]; };\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (i >= slots || p[i].a.w < 0.0) return;\n"
	"	int k = at(cell_of(p[i].a.xyz));\n"
	"	Mean m = mean[k];\n"
	"	Change d = change[k];\n"
	"	vec4 share = load[i * 2];\n"
	"	vec4 rest = load[i * 2 + 1];\n"
	"	float was = 0.0;\n"
	"	float room = 0.0;\n"
	"	float grown = 0.0;\n"
	"	float even = 1.0 - exp(-dt * (0.4 * m.a.w + 4e-8 / (dx * dx)));\n"
	"	even = clamp(max(even, d.a.x), 0.0, 1.0);\n"
	"	for (int q = 0; q < counts.x; q++) {\n"
	"		was += share[q] * liquid[q].b.w;\n"
	"		grown += d.share[q] * liquid[q].b.w;\n"
	"	}\n"
	"	if (float(phase_of(p[i].a.w)) == m.a.y) {\n"
	"		float heat = was * rest.w;\n"
	"		share = max(share + even * (m.share - share) + d.share / m.a.x, vec4(0.0));\n"
	"		rest.xyz = max(rest.xyz + even * (m.rest.xyz - rest.xyz) + d.rest.xyz / m.a.x, vec3(0.0));\n"
	"		for (int q = 0; q < counts.x; q++) room += share[q] * liquid[q].b.w;\n"
	"		rest.w = (heat + even * (m.heat.x - heat) + d.a.y / m.a.x) / max(room, 1.0);\n"
	"	}\n"
	"	float all_ = max(m.heat.y + grown, 1.0);\n"
	"	float mean_ = (m.rest.w * m.heat.y + d.a.y) / all_;\n"
	"	float warm = 1.0 - exp(-dt * (0.4 * m.a.w + 40.0 * m.heat.z * m.a.x / (m.heat.y * dx * dx)));\n"
	"	rest.w += warm * (mean_ - rest.w) + d.a.z / all_;\n"
	"	load[i * 2] = share;\n"
	"	load[i * 2 + 1] = rest;\n"
	"	vec3 w = traits(share, rest.xyz, rest.w, m.a.w);\n"
	"	p[i].c[0].w = w.x;\n"
	"	p[i].c[1].w = w.y;\n"
	"	p[i].c[2].w = w.z;\n"
	"}\n";

/* hand_out(): who is in reach, then what each gets. */
static const gchar mix_gift_glsl[] =
	"layout(local_size_x = 64) in;\n"
	MIX_COMMON
	MIX_PARTICLES
	MIX_LAWS
	"struct Gift { vec4 place; vec4 what; ivec4 state; };\n"
	"layout(std430, binding = 1) buffer Gifts { Gift gift[]; };\n"
	"layout(std430, binding = 3) buffer Loads { vec4 load[]; };\n"
	"uniform int pass_;\n"
	"uniform int gifts;\n"
	"uniform float fine;\n"      /* a whole particle's room, in the whole numbers that are added up */
	"int room_for(int m, float there) { return int(floor(clamp(1.0 - there / (matter[m].a.x * matter[m].a.w), 0.0, 1.0) * fine)); }\n"
	"void main() {\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (pass_ == 2) {\n"
	"		if (i < gifts && gift[i].state.x == 1 && gift[i].state.y > 0) gift[i].state.x = 2;\n"
	"		return;\n"
	"	}\n"
	"	if (i >= slots || p[i].a.w < 0.0) return;\n"
	"	vec4 first = load[i * 2 + 1];\n"
	"	for (int g = 0; g < gifts; g++) {\n"
	"		if (gift[g].state.x != 1 || distance(p[i].a.xyz, gift[g].place.xyz) > gift[g].place.w) continue;\n"
	"		int m = int(gift[g].what.x);\n"
	"		if (pass_ == 0) {\n"
	"			atomicAdd(gift[g].state.y, 1);\n"
	"			if (m < 0) continue;\n"
	"			int k = room_for(m, first[m]);\n"
	"			atomicAdd(gift[g].state.z, k);\n"
	"			atomicMin(gift[g].state.w, k);\n"
	"			continue;\n"
	"		}\n"
	"		float much = gift[g].what.y / (float(gift[g].state.y) * dx * dx * dx / 8.0);\n"
	"		vec4 rest = load[i * 2 + 1];\n"
	"		if (m >= 0) {\n"
	"			float most = matter[m].a.x * matter[m].a.w;\n"
	"			if (much > float(gift[g].state.w) / fine * most)\n"
	"				much = gift[g].state.z > 0 ? float(room_for(m, first[m])) *\n"
	"				       min(gift[g].what.y / (float(gift[g].state.z) * dx * dx * dx / 8.0), most / fine) : 0.0;\n"
	/* others of this step may have filled it by now */
	"			rest[m] = much > 0.0 ? max(rest[m], min(rest[m] + much, most)) : max(rest[m] + much, 0.0);\n"
	"		}\n"
	"		else {\n"
	"			float t;\n"
	"			float room;\n"
	"			warmth(load[i * 2], rest.w, t, room);\n"
	"			rest.w += clamp(much / room, 1.0 - t, 1e5 - t);\n"
	"		}\n"
	"		load[i * 2 + 1] = rest;\n"
	"	}\n"
	"}\n";

/* pull_layers() */
static const gchar mix_pull_glsl[] =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	MIX_COMMON
	"layout(std430, binding = 1) readonly buffer Parts { vec4 part[]; };\n"
	"layout(std430, binding = 2) buffer Speeds { vec4 u[]; };\n"
	"layout(std430, binding = 6) readonly buffer Mix { vec4 blend[]; };\n"
	"float bend(ivec3 c, int p, int q) {\n"
	"	float s = 0.0;\n"
	"	for (int a = 0; a < 3; a++)\n"
	"		for (int e = -1; e <= 1; e += 2) {\n"
	"			ivec3 d = c;\n"
	"			d[a] = clamp(d[a] + e, 0, n[a] - 1);\n"
	"			vec3 m;\n"
	"			for (int k = 0; k < 3; k++) {\n"
	"				vec4 f = part[at(min(d + axis[k], n - 1))];\n"
	"				vec4 b = part[at(max(d - axis[k], ivec3(0)))];\n"
	"				m[k] = (f[p] - f[q]) - (b[p] - b[q]);\n"
	"			}\n"
	"			float len = length(m);\n"
	"			if (len > 1e-3) s -= 0.5 * float(e) * m[a] / len;\n"
	"		}\n"
	"	return s / dx;\n"
	"}\n"
	"void main() {\n"
	"	ivec3 c = ivec3(gl_GlobalInvocationID);\n"
	"	if (!inside(c)) return;\n"
	"	int i = at(c);\n"
	"	int bits = int(u[i].w);\n"
	"	vec3 v = u[i].xyz;\n"
	"	for (int a = 0; a < 3; a++) {\n"
	"		if (c[a] == 0 || (bits & (9 << a)) != (1 << a)) continue;\n"
	"		int j = at(c - axis[a]);\n"
	"		vec4 here = part[i];\n"
	"		vec4 there = part[j];\n"
	"		for (int p = 0; p < counts.z; p++)\n"
	"			for (int q = p + 1; q < counts.z; q++) {\n"
	"				float jump = 0.5 * ((here[q] + there[q]) * (here[p] - there[p]) - (here[p] + there[p]) * (here[q] - there[q]));\n"
	"				if (abs(jump) < 1e-3) continue;\n"
	"				float k = clamp(0.5 * (bend(c, p, q) + bend(c - axis[a], p, q)), -1.0 / dx, 1.0 / dx);\n"
	"				float density = 0.5 * (blend[i].y + blend[j].y) * liquid[0].a.x;\n"
	"				v[a] += dt * rule[p * 4 + q].z * k * jump / (dx * density);\n"
	"			}\n"
	"	}\n"
	"	u[i].xyz = v;\n"
	"}\n";
