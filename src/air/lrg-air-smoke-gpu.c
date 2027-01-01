/* lrg-air-smoke-gpu.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmoke on the graphics card: the steps of lrg-air-smoke.c as compute
 * programs.  Pressure takes a fixed number of conjugate gradient steps from
 * that of the step before, each with a multigrid cycle; the sums they need are
 * made on the card too.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-smoke-private.h"

#define MOST_LEVELS 8
#define NEW_CYCLES  5u          /* of the pressure when the place is new */
#define MOST_PASSES 8u          /* of heat and smoke in a step */

typedef enum
{
	P_PATCH,
	P_EMIT,
	P_CARRY,
	P_CARRY_BACK,
	P_CURL,
	P_PUSH,
	P_OUTFLOW,
	P_SMOOTH,
	P_RESTRICT,
	P_PROLONG,
	P_BEGIN,
	P_SUM_RHO,
	P_ADD_UP,
	P_TURN,
	P_APPLY,
	P_ADVANCE,
	P_CORRECT,
	P_EXTEND,
	P_FASTEST,
	P_PASS,
	P_READ,
	P_PICTURE,
	P_MOVE,
	N_PROGRAMS
} Program;

struct _SmokeGpu
{
	LrgGpuCompute   *compute;
	LrgGpuProgram   *program[N_PROGRAMS];
	LrgGpuBuffer    *v;           /* velocity through faces */
	LrgGpuBuffer    *w;
	LrgGpuBuffer    *x;
	LrgGpuBuffer    *s;           /* heat and smoke */
	LrgGpuBuffer    *r;
	LrgGpuBuffer    *c;           /* faces and volume */
	LrgGpuBuffer    *e;           /* what the outside says, 2 vec4 a cell */
	LrgGpuBuffer    *pressure;
	LrgGpuBuffer    *p;           /* what a cycle finds, all levels */
	LrgGpuBuffer    *b;           /* what is left over, all levels */
	LrgGpuBuffer    *d;           /* the way of conjugate gradients */
	LrgGpuBuffer    *q;           /* what flows out for it */
	LrgGpuBuffer    *sums;        /* of groups of cells */
	LrgGpuBuffer    *numbers;     /* rho, rho before, d q */
	LrgGpuBuffer    *m;           /* faces and side of all levels */
	LrgGpuBuffer    *patches;
	LrgGpuBuffer    *balls;
	LrgGpuBuffer    *fastest;
	LrgGpuBuffer    *out;
	LrgGpuReadback  *fastest_later;
	LrgGpuReadback  *out_later;
	gfloat          *last;        /* 5 a cell */
	LrgGpuTexture3D *picture;
	guint            n_levels;
	gint             size[MOST_LEVELS][3];
	gsize            offset[MOST_LEVELS];
	gsize            all;
	gboolean         more;        /* the pressure has to be found anew */
};

#define MOST_PATCHES 16384u    /* that are sent at once; more go in several turns */

#define HEAD \
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" \
	"uniform ivec3 u_n;\n" \
	"int at (ivec3 c) { return c.x + u_n.x * (c.y + u_n.y * c.z); }\n" \
	"const ivec3 AX[3] = ivec3[3] (ivec3 (1, 0, 0), ivec3 (0, 1, 0), ivec3 (0, 0, 1));\n"
#define V_IN   "layout(std430, binding = 0) readonly buffer BV { vec4 V[]; };\n"
#define V_IO   "layout(std430, binding = 0) buffer BV { vec4 V[]; };\n"
#define V_OUT  "layout(std430, binding = 0) writeonly buffer BV { vec4 V[]; };\n"
#define W_IN   "layout(std430, binding = 1) readonly buffer BW { vec4 W[]; };\n"
#define W_OUT  "layout(std430, binding = 1) writeonly buffer BW { vec4 W[]; };\n"
#define X_IN   "layout(std430, binding = 2) readonly buffer BX { vec4 X[]; };\n"
#define X_OUT  "layout(std430, binding = 2) writeonly buffer BX { vec4 X[]; };\n"
#define S_IN   "layout(std430, binding = 3) readonly buffer BS { vec2 S[]; };\n"
#define S_IO   "layout(std430, binding = 3) buffer BS { vec2 S[]; };\n"
#define R_OUT  "layout(std430, binding = 4) writeonly buffer BR { vec2 R[]; };\n"
#define C_IN   "layout(std430, binding = 5) readonly buffer BC { vec4 C[]; };\n"
#define E_IN   "layout(std430, binding = 6) readonly buffer BE { vec4 E[]; };\n"
#define P_IO   "layout(std430, binding = 0) buffer BP { float P[]; };\n"
#define P_IN   "layout(std430, binding = 1) readonly buffer BP { float P[]; };\n"
#define B_IO   "layout(std430, binding = 1) buffer BB { float B[]; };\n"
#define M_IN   "layout(std430, binding = 2) readonly buffer BM { vec4 M[]; };\n"
#define BALLS \
	"struct Ball { vec4 at; vec4 v; vec4 give; };\n" \
	"layout(std430, binding = 7) readonly buffer BL { Ball balls[]; };\n" \
	"uniform int u_balls;\n" \
	"float in_ball (int b, vec3 p) {\n" \
	"	vec3 d = p - balls[b].at.xyz;\n" \
	"	float r = dot (d, d) / (balls[b].at.w * balls[b].at.w);\n" \
	"	return r < 1.0 ? (1.0 - r) * (1.0 - r) : 0.0;\n" \
	"}\n"

static const gchar *patch_source =
	"layout(local_size_x = 64) in;\n"
	"struct Edge { uint cell; float weight; float heat; float smoke; vec4 v; };\n"
	"layout(std430, binding = 0) readonly buffer BP { Edge edges[]; };\n"
	"layout(std430, binding = 1) writeonly buffer BE { vec4 E[]; };\n"
	"uniform int u_count;\n"
	"void main () {\n"
	"	uint i = gl_GlobalInvocationID.x;\n"
	"	if (int (i) >= u_count) return;\n"
	"	E[2u * edges[i].cell] = vec4 (edges[i].v.xyz, edges[i].weight);\n"
	"	E[2u * edges[i].cell + 1u] = vec4 (edges[i].heat, edges[i].smoke, 0.0, 0.0);\n"
	"}\n";

static const gchar *emit_source =
	HEAD S_IO C_IN E_IN BALLS
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	float volume = C[i].w;\n"
	"	if (volume < 0.0) S[i] = E[2 * i + 1].xy;\n"
	"	if (volume <= 0.0) return;\n"
	"	vec2 s = S[i];\n"
	"	for (int b = 0; b < u_balls; b++)\n"
	"		s += in_ball (b, vec3 (c) + 0.5) * balls[b].give.yx;\n"
	"	S[i] = vec2 (min (s.x, 20000.0), s.y);\n"
	"}\n";

/* FIELD is what a component is read from. */
#define SAMPLE(name, field) \
	"float " name " (int k, vec3 p, out float lo, out float hi) {\n" \
	"	vec3 q = p - 0.5;\n" \
	"	q[k] -= 0.5;\n" \
	"	q = clamp (q, vec3 (0.0), vec3 (u_n - 1) - 1e-3);\n" \
	"	ivec3 c = ivec3 (q);\n" \
	"	vec3 t = q - vec3 (c);\n" \
	"	int i = at (c), y = u_n.x, z = u_n.x * u_n.y;\n" \
	"	vec4 a = vec4 (" field "[i][k], " field "[i + y][k], " field "[i + z][k], " field "[i + z + y][k]);\n" \
	"	vec4 b = vec4 (" field "[i + 1][k], " field "[i + y + 1][k], " field "[i + z + 1][k], " field "[i + z + y + 1][k]);\n" \
	"	vec4 l = min (a, b), h = max (a, b);\n" \
	"	lo = min (min (l.x, l.y), min (l.z, l.w));\n" \
	"	hi = max (max (h.x, h.y), max (h.z, h.w));\n" \
	"	a = mix (a, b, t.x);\n" \
	"	return mix (mix (a.x, a.y, t.y), mix (a.z, a.w, t.y), t.z);\n" \
	"}\n"
/* here (): the flow at the face of cell i to the next one along k. */
#define FOLLOW \
	"vec3 flow (vec3 p) { float l, h; return vec3 (face (0, p, l, h), face (1, p, l, h), face (2, p, l, h)); }\n" \
	"vec3 here (int i, int k) {\n" \
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n" \
	"	vec3 v;\n" \
	"	for (int a = 0; a < 3; a++)\n" \
	"		v[a] = a == k ? V[i][k] : 0.25 * (V[i][a] + V[i - s[a]][a] + V[i + s[k]][a] + V[i + s[k] - s[a]][a]);\n" \
	"	return v;\n" \
	"}\n" \
	"vec3 follow (vec3 p, vec3 v, float cells) { return p - cells * flow (p - 0.5 * cells * v); }\n"

static const gchar *carry_source =
	HEAD V_IN W_OUT C_IN
	"uniform float u_cells;\n"
	SAMPLE ("face", "V") FOLLOW
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	vec4 g = C[i];\n"
	"	vec4 v = vec4 (0.0);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		if (g[k] <= 0.0) { v[k] = V[i][k]; continue; }\n"
	"		float l, h;\n"
	"		v[k] = face (k, follow (vec3 (c) + 0.5 + 0.5 * vec3 (AX[k]), here (i, k), u_cells), l, h);\n"
	"	}\n"
	"	W[i] = v;\n"
	"}\n";

static const gchar *carry_back_source =
	HEAD V_IN W_IN X_OUT C_IN
	"uniform float u_cells;\n"
	SAMPLE ("face", "V") SAMPLE ("ahead", "W") FOLLOW
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	vec4 g = C[i];\n"
	"	vec4 v = vec4 (0.0);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		if (g[k] <= 0.0) { v[k] = V[i][k]; continue; }\n"
	"		vec3 p = vec3 (c) + 0.5 + 0.5 * vec3 (AX[k]);\n"
	"		float l, h, a, b;\n"
	"		vec3 v0 = here (i, k);\n"
	"		float back = ahead (k, follow (p, v0, -u_cells), a, b);\n"
	"		a = face (k, follow (p, v0, u_cells), l, h);\n"
	"		v[k] = clamp (W[i][k] + 0.5 * (V[i][k] - back), l, h);\n"
	"	}\n"
	"	X[i] = v;\n"
	"}\n";

static const gchar *curl_source =
	HEAD X_IN W_OUT C_IN
	"uniform float u_h;\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	vec3 w = vec3 (0.0);\n"
	"	if (C[i].w > 0.0) {\n"
	"		int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"		for (int k = 0; k < 3; k++) {\n"
	"			int a = (k + 1) % 3, b = (k + 2) % 3;\n"
	"			w[k] = 0.25 / u_h * ((X[i + s[a]][b] + X[i + s[a] - s[b]][b] - X[i - s[a]][b] - X[i - s[a] - s[b]][b])\n"
	"			                     - (X[i + s[b]][a] + X[i + s[b] - s[a]][a] - X[i - s[b]][a] - X[i - s[b] - s[a]][a]));\n"
	"		}\n"
	"	}\n"
	"	W[i] = vec4 (w, length (w));\n"
	"}\n";

static const gchar *push_source =
	HEAD V_OUT W_IN X_IN S_IN C_IN E_IN BALLS
	"uniform float u_dt;\n"
	"uniform float u_swirl;\n"      /* times the edge of a cell */
	"uniform float u_mix;\n"
	"uniform float u_cells;\n"
	/* see from_outside () in lrg-air-smoke.c */
	"float share (float weight, float v, float there, float way) {\n"
	"	float pull = 0.5 * u_cells * (v * v - there * there);\n"
	"	if (v * way <= 0.0 || weight <= 0.0 || pull <= 0.0) return weight;\n"
	"	return max (weight, min (pull, abs (v)) / max (abs (v - there), 1e-3));\n"
	"}\n"
	"vec3 swirl (int i) {\n"
	"	if (C[i].w <= 0.0) return vec3 (0.0);\n"
	"	int y = u_n.x, z = u_n.x * u_n.y;\n"
	"	vec3 n = vec3 (W[i + 1].w - W[i - 1].w, W[i + y].w - W[i - y].w, W[i + z].w - W[i - z].w);\n"
	"	return u_swirl / sqrt (dot (n, n) + 1e-6) * cross (n, W[i].xyz);\n"
	"}\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	vec4 g = C[i];\n"
	"	vec4 e = E[2 * i];\n"
	"	vec4 v = X[i];\n"
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	vec3 here = u_swirl > 0.0 ? swirl (i) : vec3 (0.0);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		if (g[k] <= 0.0) { v[k] = g.w < 0.0 ? mix (v[k], e[k], e.w) : 0.0; continue; }\n"
	"		int j = i + s[k];\n"
	"		if (u_mix > 0.0) {\n"
	"			float sum = -6.0 * X[i][k];\n"
	"			for (int a = 0; a < 3; a++)\n"
	"				sum += X[i - (c[a] > 0 ? s[a] : 0)][k] + X[i + (c[a] < u_n[a] - 1 ? s[a] : 0)][k];\n"
	"			v[k] += min (u_dt * u_mix * 0.5 * (W[i].w + W[j].w), 0.15) * sum;\n"
	"		}\n"
	"		if (u_swirl > 0.0) v[k] += u_dt * 0.5 * (here[k] + swirl (j)[k]);\n"
	"		if (k == 1) {\n"
	"			vec2 m = 0.5 * (S[i] + S[j]);\n"
	"			v[k] += u_dt * 9.81 * (m.x / max (293.15 + m.x, 50.0) - m.y / 1.2);\n"
	"		}\n"
	"		for (int b = 0; b < u_balls; b++)\n"
	"			if (balls[b].v.w > 0.0)\n"
	"				v[k] += balls[b].v.w * min (4.0 * in_ball (b, vec3 (c) + 0.5 + 0.5 * vec3 (AX[k])), 1.0) * (balls[b].v[k] - v[k]);\n"
	"		v[k] = mix (v[k], e[k], g.w < 0.0 ? share (e.w, v[k], e[k], 1.0) : e.w);\n"
	"		if (C[j].w < 0.0) v[k] = mix (v[k], E[2 * j][k], share (E[2 * j].w, v[k], E[2 * j][k], -1.0));\n"
	"	}\n"
	"	V[i] = v;\n"
	"}\n";

static const gchar *outflow_source =
	HEAD V_IN C_IN BALLS
	"uniform float u_h;\n"
	"layout(std430, binding = 1) writeonly buffer BB { float B[]; };\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	float sum = 0.0;\n"
	"	if (C[i].w > 0.0) {\n"
	"		int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"		sum = dot (C[i].xyz, V[i].xyz);\n"
	"		for (int k = 0; k < 3; k++) sum -= C[i - s[k]][k] * V[i - s[k]][k];\n"
	"		for (int b = 0; b < u_balls; b++)\n"
	"			if (balls[b].give.z != 0.0) sum -= C[i].w * u_h * balls[b].give.z * in_ball (b, vec3 (c) + 0.5);\n"
	"	}\n"
	"	B[i] = sum;\n"
	"}\n";

/* Of a level: u_n is its size, u_from where it begins. */
#define AROUND \
	"uniform int u_from;\n" \
	"float around (ivec3 c, int i, out float d) {\n" \
	"	vec4 m = M[i];\n" \
	"	int y = u_n.x, z = u_n.x * u_n.y;\n" \
	"	float s = 0.0;\n" \
	"	d = m.w + m.x + m.y + m.z;\n" \
	"	if (m.x > 0.0) s += m.x * P[i + 1];\n" \
	"	if (m.y > 0.0) s += m.y * P[i + y];\n" \
	"	if (m.z > 0.0) s += m.z * P[i + z];\n" \
	"	if (c.x > 0) { float g = M[i - 1].x; d += g; s += g * P[i - 1]; }\n" \
	"	if (c.y > 0) { float g = M[i - y].y; d += g; s += g * P[i - y]; }\n" \
	"	if (c.z > 0) { float g = M[i - z].z; d += g; s += g * P[i - z]; }\n" \
	"	return s;\n" \
	"}\n"

static const gchar *smooth_source =
	HEAD P_IO B_IO M_IN AROUND
	"uniform int u_color;\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	c.x = 2 * c.x + ((c.y + c.z + u_color) & 1);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = u_from + at (c);\n"
	"	float d;\n"
	"	float s = around (c, i, d);\n"
	"	if (d > 1e-6) P[i] = (s + B[i]) / d;\n"
	"}\n";

/* A cell of the next level: what is left over in its eight. */
static const gchar *restrict_source =
	HEAD P_IO B_IO M_IN AROUND
	"uniform ivec3 u_next;\n"
	"uniform int u_to;\n"
	"void main () {\n"
	"	ivec3 q = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (q, u_next))) return;\n"
	"	float sum = 0.0;\n"
	"	for (int k = 0; k < 8; k++) {\n"
	"		ivec3 c = 2 * q + ivec3 (k & 1, (k >> 1) & 1, k >> 2);\n"
	"		if (any (greaterThanEqual (c, u_n))) continue;\n"
	"		int i = u_from + at (c);\n"
	"		float d;\n"
	"		float s = around (c, i, d);\n"
	"		if (d > 1e-6) sum += B[i] + s - d * P[i];\n"
	"	}\n"
	"	int to = u_to + q.x + u_next.x * (q.y + u_next.y * q.z);\n"
	"	B[to] = sum;\n"
	"	P[to] = 0.0;\n"
	"}\n";

static const gchar *prolong_source =
	HEAD P_IO M_IN AROUND
	"uniform ivec3 u_next;\n"
	"uniform int u_to;\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = u_from + at (c);\n"
	"	ivec3 q = c / 2;\n"
	"	float d = M[i].w + M[i].x + M[i].y + M[i].z;\n"
	"	if (c.x > 0) d += M[i - 1].x;\n"
	"	if (c.y > 0) d += M[i - u_n.x].y;\n"
	"	if (c.z > 0) d += M[i - u_n.x * u_n.y].z;\n"
	"	if (d > 1e-6) P[i] += P[u_to + q.x + u_next.x * (q.y + u_next.y * q.z)];\n"
	"}\n";

/* --- conjugate gradients: the pressure is X0, D the way it goes ----------- */

#define X0_IO  "layout(std430, binding = 3) buffer BX0 { float X0[]; };\n"
#define D_IO   "layout(std430, binding = 4) buffer BD { float D[]; };\n"
#define Q_IO   "layout(std430, binding = 5) buffer BQ { float Q[]; };\n"
#define SUMS   "layout(std430, binding = 6) buffer BSUM { float sums[]; };\n"
#define KNOWN  "layout(std430, binding = 7) buffer BK { float rho, before, way; };\n"
/* Around, for a field of level 0. */
#define NEAR(field) \
	"float near (ivec3 c, int i, out float d) {\n" \
	"	vec4 m = M[i];\n" \
	"	int y = u_n.x, z = u_n.x * u_n.y;\n" \
	"	float s = 0.0;\n" \
	"	d = m.w + m.x + m.y + m.z;\n" \
	"	if (m.x > 0.0) s += m.x * " field "[i + 1];\n" \
	"	if (m.y > 0.0) s += m.y * " field "[i + y];\n" \
	"	if (m.z > 0.0) s += m.z * " field "[i + z];\n" \
	"	if (c.x > 0) { float g = M[i - 1].x; d += g; s += g * " field "[i - 1]; }\n" \
	"	if (c.y > 0) { float g = M[i - y].y; d += g; s += g * " field "[i - y]; }\n" \
	"	if (c.z > 0) { float g = M[i - z].z; d += g; s += g * " field "[i - z]; }\n" \
	"	return s;\n" \
	"}\n"
/* Adds up what 64 cells have. */
#define GROUP_SUM \
	"shared float part[64];\n" \
	"void add_up () {\n" \
	"	memoryBarrierShared (); barrier ();\n" \
	"	if (gl_LocalInvocationIndex != 0u) return;\n" \
	"	float s = 0.0;\n" \
	"	for (int j = 0; j < 64; j++) s += part[j];\n" \
	"	uvec3 w = gl_WorkGroupID, n = gl_NumWorkGroups;\n" \
	"	sums[w.x + n.x * (w.y + n.y * w.z)] = s;\n" \
	"}\n"

static const gchar *begin_source =
	HEAD P_IO B_IO M_IN X0_IO D_IO NEAR ("X0")
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	float d;\n"
	"	float s = near (c, i, d);\n"
	"	if (d <= 1e-6) X0[i] = 0.0;\n"
	"	B[i] = d > 1e-6 ? B[i] + s - d * X0[i] : 0.0;\n"
	"	D[i] = 0.0;\n"
	"	P[i] = 0.0;\n"
	"}\n";

static const gchar *sum_rho_source =
	HEAD P_IO B_IO SUMS GROUP_SUM
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	part[gl_LocalInvocationIndex] = any (greaterThanEqual (c, u_n)) ? 0.0 : P[at (c)] * B[at (c)];\n"
	"	add_up ();\n"
	"}\n";

static const gchar *add_up_source =
	"layout(local_size_x = 1) in;\n"
	SUMS KNOWN
	"uniform int u_count;\n"
	"uniform int u_what;\n"
	"void main () {\n"
	"	float s = 0.0;\n"
	"	for (int j = 0; j < u_count; j++) s += sums[j];\n"
	"	if (u_what == 0) { before = rho; rho = s; }\n"
	"	else if (u_what == 1) { before = 0.0; rho = s; }\n"
	"	else way = s;\n"
	"}\n";

static const gchar *turn_source =
	HEAD P_IO D_IO KNOWN
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	D[i] = P[i] + (before > 0.0 ? rho / before : 0.0) * D[i];\n"
	"	P[i] = 0.0;\n"
	"}\n";

static const gchar *apply_source =
	HEAD M_IN D_IO Q_IO SUMS GROUP_SUM NEAR ("D")
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	float v = 0.0;\n"
	"	if (all (lessThan (c, u_n))) {\n"
	"		int i = at (c);\n"
	"		float d;\n"
	"		float s = near (c, i, d);\n"
	"		Q[i] = d > 1e-6 ? d * D[i] - s : 0.0;\n"
	"		v = Q[i] * D[i];\n"
	"	}\n"
	"	part[gl_LocalInvocationIndex] = v;\n"
	"	add_up ();\n"
	"}\n";

static const gchar *advance_source =
	HEAD B_IO X0_IO D_IO Q_IO KNOWN
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	float a = way > 0.0 && rho > 0.0 ? rho / way : 0.0;\n"
	"	X0[i] += a * D[i];\n"
	"	B[i] -= a * Q[i];\n"
	"}\n";

static const gchar *correct_source =
	HEAD V_IO P_IN C_IN
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	vec4 v = V[i];\n"
	"	for (int k = 0; k < 3; k++)\n"
	"		if (C[i][k] > 0.0) v[k] += P[i + s[k]] - P[i];\n"
	"	V[i] = v;\n"
	"}\n";

static const gchar *extend_source =
	HEAD V_IO C_IN
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	if (C[i].w != 0.0) return;\n"
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	vec4 v = V[i];\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		if (c[k] == u_n[k] - 1 || C[i + s[k]].w != 0.0) continue;\n"
	"		vec2 sum = vec2 (0.0);\n"
	"		for (int j = 1; j < 3; j++) {\n"
	"			int a = (k + j) % 3;\n"
	"			if (c[a] > 0 && C[i - s[a]][k] > 0.0) sum += vec2 (V[i - s[a]][k], 1.0);\n"
	"			if (c[a] < u_n[a] - 1 && C[i + s[a]][k] > 0.0) sum += vec2 (V[i + s[a]][k], 1.0);\n"
	"		}\n"
	"		v[k] = sum.y > 0.0 ? sum.x / sum.y : 0.0;\n"
	"	}\n"
	"	V[i] = v;\n"
	"}\n";

/* What leaves each cell, as a speed, into V.w; and the most of all. */
static const gchar *fastest_source =
	HEAD V_IO C_IN
	"layout(std430, binding = 1) buffer BF { uint most; };\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	V[i].w = 0.0;\n"
	"	if (C[i].w <= 0.0) return;\n"
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	float sum = 0.0;\n"
	"	for (int k = 0; k < 3; k++)\n"
	"		sum += max (C[i][k] * V[i][k], 0.0) + max (-C[i - s[k]][k] * V[i - s[k]][k], 0.0);\n"
	"	V[i].w = sum / C[i].w;\n"
	"	atomicMax (most, floatBitsToUint (sum / C[i].w));\n"
	"}\n";

/* The fastest cell gives away no more than 0.6 of what it has in one go: when
 * there are too few goes for that, heat and smoke go slower than the air does,
 * all by the same share, so that nothing piles up.  corr () holds the sharper
 * value to what the cell can give. */
static const gchar *pass_source =
	HEAD V_IN W_IN S_IN R_OUT C_IN
	"layout(std430, binding = 7) readonly buffer BF { uint most; };\n"
	"uniform float u_mix;\n"
	"uniform float u_cells;\n"
	"uniform float u_keep;\n"
	"uniform float u_cool;\n"
	"vec2 limited (vec2 a, vec2 b) {\n"
	"	vec2 m = a * b;\n"
	"	return vec2 (m.x > 0.0 ? m.x / (a.x + b.x) : 0.0, m.y > 0.0 ? m.y / (a.y + b.y) : 0.0);\n"
	"}\n"
	"float cells = 0.0;\n"
	"float corr (int from, float c) {\n"
	"	float out_of = V[from].w * cells;\n"
	"	return min (1.0 - abs (c), (1.0 - out_of) / max (out_of, 1e-6));\n"
	"}\n"
	"vec2 through (int i, int s, int k, bool before, bool after) {\n"
	"	float g = C[i][k];\n"
	"	if (g <= 0.0) return vec2 (0.0);\n"
	"	float c = clamp (V[i][k] * cells, -0.9, 0.9);\n"
	"	vec2 a = S[i], b = S[i + s];\n"
	/* no more than a tenth of the smaller cell; the ring has -1 */
	"	float room = 0.1 * min (min (abs (C[i].w), abs (C[i + s].w)), 1.0);\n"
	"	vec2 ahead = b - a, behind, value;\n"
	"	if (c >= 0.0) {\n"
	"		behind = before && C[i - s][k] > 0.0 ? a - S[i - s] : vec2 (0.0);\n"
	"		value = a + corr (i, c) * limited (ahead, behind);\n"
	"	} else {\n"
	"		behind = after && C[i + s][k] > 0.0 ? S[i + 2 * s] - b : vec2 (0.0);\n"
	"		value = b - corr (i + s, c) * limited (ahead, behind);\n"
	"	}\n"
	"	return g * (c * value - min (u_mix * (W[i].w + W[i + s].w), room) * ahead);\n"
	"}\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	float volume = C[i].w;\n"
	"	vec2 m = S[i];\n"
	"	cells = u_cells * min (1.0, 0.6 / max (uintBitsToFloat (most) * u_cells, 1e-6));\n"
	"	if (volume > 0.0) {\n"
	"		int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"		vec2 sum = vec2 (0.0);\n"
	"		float net = 0.0;\n"
	"		for (int k = 0; k < 3; k++) {\n"
	"			sum += through (i - s[k], s[k], k, c[k] > 1, true) - through (i, s[k], k, true, c[k] + 2 < u_n[k]);\n"
	"			net += C[i - s[k]][k] * V[i - s[k]][k] - C[i][k] * V[i][k];\n"
	"		}\n"
	/* what flows in and not out, see pass_rows () */
	"		sum.x -= net * cells * m.x;\n"
	"		m += sum / volume;\n"
	"		if (m.x > 0.0) m.x -= u_cool * m.x * min (m.x / 400.0, 1.0);\n"
	"		m.y = max (m.y * u_keep, 0.0);\n"
	"	}\n"
	"	R[i] = m;\n"
	"}\n";

static const gchar *read_source =
	HEAD V_IN S_IN
	"layout(std430, binding = 1) writeonly buffer BO { float O[]; };\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	int s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	for (int k = 0; k < 3; k++) O[5 * i + k] = c[k] > 0 ? 0.5 * (V[i][k] + V[i - s[k]][k]) : V[i][k];\n"
	"	O[5 * i + 3] = S[i].x;\n"
	"	O[5 * i + 4] = S[i].y;\n"
	"}\n";

/* Extinction, kelvin over the reference, and what is left of the light from the
 * sun and from above after the smoke on its way. */
static const gchar *picture_source =
	HEAD S_IN C_IN
	"layout(rgba16f, binding = 0) writeonly uniform highp image3D u_picture;\n"
	"uniform vec3 u_sun;\n"
	"uniform float u_h;\n"
	"float thick (vec3 p) {\n"
	"	ivec3 c = ivec3 (floor (p));\n"
	"	if (any (lessThan (c, ivec3 (0))) || any (greaterThanEqual (c, u_n))) return -1.0;\n"
	"	return S[at (c)].y;\n"
	"}\n"
	"float left (vec3 p, vec3 way) {\n"
	"	float sum = 0.0;\n"
	"	float step = 1.0;\n"
	"	for (int j = 0; j < 14; j++) {\n"
	"		p += way * step;\n"
	"		float s = thick (p);\n"
	"		if (s < 0.0) break;\n"
	"		sum += s * step;\n"
	"		step *= 1.15;\n"
	"	}\n"
	"	return exp (-8700.0 * u_h * sum);\n"
	"}\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	vec2 s = S[at (c)];\n"
	"	vec3 p = vec3 (c) + 0.5;\n"
	"	imageStore (u_picture, c, vec4 (8700.0 * s.y, s.x, left (p, u_sun), left (p, vec3 (0.0, 1.0, 0.0))));\n"
	"}\n";

/* The box went by u_by cells: what was in it goes the other way, the rest comes
 * from O, 5 numbers a cell. */
static const gchar *move_source =
	HEAD V_IN W_OUT S_IN R_OUT C_IN
	"layout(std430, binding = 2) readonly buffer BP { float P[]; };\n"
	"layout(std430, binding = 6) readonly buffer BO { float O[]; };\n"
	"layout(std430, binding = 7) writeonly buffer BD { float D[]; };\n"
	"uniform ivec3 u_by;\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = at (c);\n"
	"	ivec3 f = c + u_by;\n"
	"	vec4 v = vec4 (O[5 * i], O[5 * i + 1], O[5 * i + 2], 0.0);\n"
	"	vec2 s = vec2 (O[5 * i + 3], O[5 * i + 4]);\n"
	"	float p = 0.0;\n"
	"	if (all (greaterThan (f, ivec3 (0))) && all (lessThan (f, u_n - 1))) {\n"
	"		v = V[at (f)];\n"
	"		s = S[at (f)];\n"
	"		p = P[at (f)];\n"
	"	}\n"
	"	W[i] = vec4 (mix (vec3 (0.0), v.xyz, greaterThan (C[i].xyz, vec3 (0.0))), 0.0);\n"
	"	R[i] = s;\n"
	"	D[i] = p;\n"
	"}\n";

static gint
groups (gint cells)
{
	return (cells + 3) / 4;
}

static void
dispatch (LrgAirSmoke *self,
          Program      program,
          const gint  *n)
{
	SmokeGpu *g = self->gpu;

	lrg_gpu_program_set_ints (g->program[program], "u_n", n, 3);
	lrg_gpu_compute_dispatch (g->compute, g->program[program], (guint) (program == P_SMOOTH ? groups ((n[0] + 1) / 2) : groups (n[0])),
	                          (guint) groups (n[1]), (guint) groups (n[2]));
	lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_STORAGE);
}

SmokeGpu *
_lrg_air_smoke_gpu_new (LrgAirSmoke    *self,
                        LrgGpuCompute  *compute,
                        GError        **error)
{
	const gchar *source[N_PROGRAMS] = { patch_source, emit_source, carry_source, carry_back_source, curl_source, push_source,
		                                outflow_source, smooth_source, restrict_source, prolong_source, begin_source, sum_rho_source,
		                                add_up_source, turn_source, apply_source, advance_source, correct_source,
		                                extend_source, fastest_source, pass_source, read_source, picture_source, move_source };
	SmokeGpu    *g = g_new0 (SmokeGpu, 1);
	const gsize  n = self->total;
	gint         size[3] = { self->n[0], self->n[1], self->n[2] };
	gboolean     ok = TRUE;
	guint        i;
	guint        k;

	g->compute = g_object_ref (compute);
	for (i = 0; i < N_PROGRAMS && ok; i++)
	{
		g->program[i] = lrg_gpu_program_new (compute, "air smoke", source[i], NULL, error);
		ok = g->program[i] != NULL;
	}
	for (i = 0; i < MOST_LEVELS; i++)
	{
		memcpy (g->size[i], size, sizeof size);
		g->offset[i] = g->all;
		g->all += (gsize) size[0] * (gsize) size[1] * (gsize) size[2];
		g->n_levels++;
		if (MAX (MAX (size[0], size[1]), size[2]) <= 6)
			break;
		for (k = 0; k < 3; k++)
			size[k] = (size[k] + 1) / 2;
	}
#define BUFFER(field, bytes) \
	if (ok) { g->field = lrg_gpu_buffer_new (compute, (bytes), NULL, error); ok = g->field != NULL; }
	BUFFER (v, 16u * n)
	BUFFER (w, 16u * n)
	BUFFER (x, 16u * n)
	BUFFER (s, 8u * n)
	BUFFER (r, 8u * n)
	BUFFER (c, 16u * n)
	BUFFER (e, 32u * n)
	BUFFER (pressure, 4u * n)
	BUFFER (d, 4u * n)
	BUFFER (q, 4u * n)
	BUFFER (sums, 4u * (n / 64u + 1u))
	BUFFER (numbers, 16u)
	BUFFER (p, 4u * g->all)
	BUFFER (b, 4u * g->all)
	BUFFER (m, 16u * g->all)
	BUFFER (patches, MOST_PATCHES * sizeof (SmokeEdge))
	BUFFER (balls, SMOKE_SOURCES * sizeof (SmokeBall))
	BUFFER (fastest, 16u)
	BUFFER (out, 20u * n)
#undef BUFFER
	if (!ok)
	{
		_lrg_air_smoke_gpu_free (g);
		return NULL;
	}
	lrg_gpu_buffer_clear (g->v);
	lrg_gpu_buffer_clear (g->w);
	lrg_gpu_buffer_clear (g->x);
	lrg_gpu_buffer_clear (g->e);
	lrg_gpu_buffer_clear (g->p);
	lrg_gpu_buffer_clear (g->b);
	lrg_gpu_buffer_clear (g->pressure);
	g->last = g_new0 (gfloat, 5u * n);
	return g;
}

void
_lrg_air_smoke_gpu_free (SmokeGpu *g)
{
	guint i;

	if (g == NULL)
		return;
	for (i = 0; i < N_PROGRAMS; i++)
		g_clear_object (&g->program[i]);
	g_clear_object (&g->v);
	g_clear_object (&g->w);
	g_clear_object (&g->x);
	g_clear_object (&g->s);
	g_clear_object (&g->r);
	g_clear_object (&g->c);
	g_clear_object (&g->e);
	g_clear_object (&g->pressure);
	g_clear_object (&g->d);
	g_clear_object (&g->q);
	g_clear_object (&g->sums);
	g_clear_object (&g->numbers);
	g_clear_object (&g->p);
	g_clear_object (&g->b);
	g_clear_object (&g->m);
	g_clear_object (&g->patches);
	g_clear_object (&g->balls);
	g_clear_object (&g->fastest);
	g_clear_object (&g->out);
	g_clear_object (&g->fastest_later);
	g_clear_object (&g->out_later);
	g_clear_object (&g->picture);
	g_clear_object (&g->compute);
	g_free (g->last);
	g_free (g);
}

LrgGpuCompute *
_lrg_air_smoke_gpu_compute (SmokeGpu *gpu)
{
	return gpu->compute;
}

/* The faces of all levels, as _lrg_air_poisson_set_faces() makes them: the
 * numbers for the buffers c and m, one after the other.  Of @self it reads the
 * place, and of the card's side only the sizes: any thread may do it. */
gfloat *
_lrg_air_smoke_gpu_prepare_place (const LrgAirSmoke *self)
{
	const SmokeGpu    *g = self->gpu;
	gfloat            *c = g_new0 (gfloat, 4u * self->total + 4u * g->all);
	gfloat            *m = c + 4u * self->total;
	const gsize        stride[3] = { 1u, (gsize) self->n[0], (gsize) self->n[0] * (gsize) self->n[1] };
	gsize              i;
	guint              l;
	guint              k;

	for (i = 0; i < self->total; i++)
	{
		for (k = 0; k < 3; k++)
			c[4u * i + k] = self->g[k][i];
		c[4u * i + 3u] = self->volume[i];
	}
	for (i = 0; i < self->total; i++)
		for (k = 0; k < 3; k++)
		{
			gfloat   open = self->g[k][i];
			gboolean here;
			gboolean there;

			if (open <= 0.0f)
				continue;
			here = self->volume[i] > 0.0f;
			there = self->volume[i + stride[k]] > 0.0f;
			if (here && there)
				m[4u * i + k] = open;
			else if (here || there)
				m[4u * (here ? i : i + stride[k]) + 3u] += open;
		}
	for (l = 1; l < g->n_levels; l++)
	{
		const gint   *f = g->size[l - 1u];
		const gint   *t = g->size[l];
		const gfloat *from = m + 4u * g->offset[l - 1u];
		gfloat       *to = m + 4u * g->offset[l];
		gint          at[3];

		for (i = 0, at[2] = 0; at[2] < f[2]; at[2]++)
			for (at[1] = 0; at[1] < f[1]; at[1]++)
				for (at[0] = 0; at[0] < f[0]; at[0]++, i++)
				{
					gfloat *q = to + 4u * ((gsize) (at[0] / 2) + (gsize) t[0] * ((gsize) (at[1] / 2) + (gsize) t[1] * (gsize) (at[2] / 2)));

					for (k = 0; k < 3; k++)
						if (at[k] & 1)
							q[k] += 0.5f * from[4u * i + k];
					q[3] += 0.5f * from[4u * i + 3u];
				}
	}
	return c;
}

/* @prepared: what the call above gave, or NULL to have it made here. */
static void
write_place (LrgAirSmoke  *self,
             const gfloat *prepared)
{
	SmokeGpu          *g = self->gpu;
	g_autofree gfloat *own = prepared == NULL ? _lrg_air_smoke_gpu_prepare_place (self) : NULL;
	const gfloat      *c = prepared != NULL ? prepared : own;

	lrg_gpu_buffer_write (g->c, 0, c, 16u * self->total);
	lrg_gpu_buffer_write (g->m, 0, c + 4u * self->total, 16u * g->all);
}

static void
smooth (LrgAirSmoke *self,
        guint        level,
        gint         color)
{
	SmokeGpu *g = self->gpu;

	lrg_gpu_program_set_int (g->program[P_SMOOTH], "u_from", (gint) g->offset[level]);
	lrg_gpu_program_set_int (g->program[P_SMOOTH], "u_color", color);
	dispatch (self, P_SMOOTH, g->size[level]);
}

/* One cycle for what is left over in b, from 0; the same forwards and back, as
 * conjugate gradients need it. */
static void
cycle (LrgAirSmoke *self)
{
	SmokeGpu *g = self->gpu;
	guint     l;
	guint     i;

	for (l = 0; l + 1u < g->n_levels; l++)
	{
		smooth (self, l, 0);
		smooth (self, l, 1);
		lrg_gpu_program_set_ints (g->program[P_RESTRICT], "u_n", g->size[l], 3);
		lrg_gpu_program_set_ints (g->program[P_RESTRICT], "u_next", g->size[l + 1u], 3);
		lrg_gpu_program_set_int (g->program[P_RESTRICT], "u_from", (gint) g->offset[l]);
		lrg_gpu_program_set_int (g->program[P_RESTRICT], "u_to", (gint) g->offset[l + 1u]);
		lrg_gpu_compute_dispatch (g->compute, g->program[P_RESTRICT], (guint) groups (g->size[l + 1u][0]),
		                          (guint) groups (g->size[l + 1u][1]), (guint) groups (g->size[l + 1u][2]));
		lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_STORAGE);
	}
	for (i = 0; i < 8; i++)
		smooth (self, l, i < 4 ? (gint) (i & 1u) : (gint) (~i & 1u));
	for (; l > 0; l--)
	{
		lrg_gpu_program_set_ints (g->program[P_PROLONG], "u_next", g->size[l], 3);
		lrg_gpu_program_set_int (g->program[P_PROLONG], "u_from", (gint) g->offset[l - 1u]);
		lrg_gpu_program_set_int (g->program[P_PROLONG], "u_to", (gint) g->offset[l]);
		dispatch (self, P_PROLONG, g->size[l - 1u]);
		smooth (self, l - 1u, 1);
		smooth (self, l - 1u, 0);
	}
}

static void
add_up (LrgAirSmoke *self,
        gint         what)
{
	SmokeGpu *g = self->gpu;

	lrg_gpu_program_set_int (g->program[P_ADD_UP], "u_count", groups (self->n[0]) * groups (self->n[1]) * groups (self->n[2]));
	lrg_gpu_program_set_int (g->program[P_ADD_UP], "u_what", what);
	lrg_gpu_compute_dispatch (g->compute, g->program[P_ADD_UP], 1, 1, 1);
	lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_STORAGE);
}

static void
solve_pressure (LrgAirSmoke *self)
{
	SmokeGpu *g = self->gpu;
	guint     turn;
	guint     cycles = g->more ? MAX (self->cycles, NEW_CYCLES) : self->cycles;

	g->more = FALSE;
	lrg_gpu_buffer_bind (g->p, 0);
	lrg_gpu_buffer_bind (g->b, 1);
	lrg_gpu_buffer_bind (g->m, 2);
	lrg_gpu_buffer_bind (g->pressure, 3);
	lrg_gpu_buffer_bind (g->d, 4);
	lrg_gpu_buffer_bind (g->q, 5);
	lrg_gpu_buffer_bind (g->sums, 6);
	lrg_gpu_buffer_bind (g->numbers, 7);
	dispatch (self, P_BEGIN, self->n);
	for (turn = 0; turn < cycles; turn++)
	{
		cycle (self);
		dispatch (self, P_SUM_RHO, self->n);
		add_up (self, turn == 0 ? 1 : 0);
		dispatch (self, P_TURN, self->n);
		dispatch (self, P_APPLY, self->n);
		add_up (self, 2);
		dispatch (self, P_ADVANCE, self->n);
	}
}

void
_lrg_air_smoke_gpu_step (LrgAirSmoke     *self,
                         gfloat           dt,
                         const SmokeBall *balls,
                         guint            n_balls)
{
	SmokeGpu     *g = self->gpu;
	const gfloat  cells = dt / self->h;
	guint         goes;
	guint         i;
	const guint32 none[4] = { 0, 0, 0, 0 };

	lrg_gpu_compute_begin_timer (g->compute, "air.smoke");
	if (self->place_new)
	{
		write_place (self, NULL);
		g->more = TRUE;
	}
	/* the ring of a new place can be hundreds of thousands of them */
	for (i = 0; i < self->patches->len; i += MOST_PATCHES)
	{
		const guint n_patches = MIN (self->patches->len - i, MOST_PATCHES);

		lrg_gpu_buffer_write (g->patches, 0, &g_array_index (self->patches, SmokeEdge, i), n_patches * sizeof (SmokeEdge));
		lrg_gpu_buffer_bind (g->patches, 0);
		lrg_gpu_buffer_bind (g->e, 1);
		lrg_gpu_program_set_int (g->program[P_PATCH], "u_count", (gint) n_patches);
		lrg_gpu_compute_dispatch (g->compute, g->program[P_PATCH], (n_patches + 63u) / 64u, 1, 1);
		lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_STORAGE);
	}
	/* a blast that goes through more than two cells in a step */
	for (i = 0; i < n_balls; i++)
		if (balls[i].blend > 0.0f && cells * (fabsf (balls[i].velocity[0]) + fabsf (balls[i].velocity[1]) + fabsf (balls[i].velocity[2])) > 2.0f)
			g->more = TRUE;
	for (i = 0; i < n_balls; i++)
		if (balls[i].swells != 0.0f)
			g->more = TRUE;
	if (n_balls > 0)
	{
		gfloat packed[SMOKE_SOURCES][12];

		for (i = 0; i < n_balls; i++)
		{
			const gfloat b[12] = { balls[i].center[0], balls[i].center[1], balls[i].center[2], balls[i].radius,
				                   balls[i].velocity[0], balls[i].velocity[1], balls[i].velocity[2], balls[i].blend,
				                   balls[i].smoke, balls[i].heat, balls[i].swells, 0.0f };

			memcpy (packed[i], b, sizeof b);
		}
		lrg_gpu_buffer_write (g->balls, 0, packed, n_balls * sizeof packed[0]);
	}
#define BIND_ALL \
	lrg_gpu_buffer_bind (g->v, 0); \
	lrg_gpu_buffer_bind (g->w, 1); \
	lrg_gpu_buffer_bind (g->x, 2); \
	lrg_gpu_buffer_bind (g->s, 3); \
	lrg_gpu_buffer_bind (g->r, 4); \
	lrg_gpu_buffer_bind (g->c, 5); \
	lrg_gpu_buffer_bind (g->e, 6); \
	lrg_gpu_buffer_bind (g->balls, 7);
	BIND_ALL
	lrg_gpu_program_set_int (g->program[P_EMIT], "u_balls", (gint) n_balls);
	dispatch (self, P_EMIT, self->n);
	lrg_gpu_program_set_float (g->program[P_CARRY], "u_cells", cells);
	dispatch (self, P_CARRY, self->n);
	lrg_gpu_program_set_float (g->program[P_CARRY_BACK], "u_cells", cells);
	dispatch (self, P_CARRY_BACK, self->n);
	lrg_gpu_program_set_float (g->program[P_CURL], "u_h", self->h);
	dispatch (self, P_CURL, self->n);
	lrg_gpu_program_set_float (g->program[P_PUSH], "u_dt", dt);
	lrg_gpu_program_set_float (g->program[P_PUSH], "u_cells", cells);
	lrg_gpu_program_set_float (g->program[P_PUSH], "u_swirl", self->swirl * self->h);
	lrg_gpu_program_set_float (g->program[P_PUSH], "u_mix", self->mixing * self->mixing);
	lrg_gpu_program_set_int (g->program[P_PUSH], "u_balls", (gint) n_balls);
	dispatch (self, P_PUSH, self->n);
	lrg_gpu_buffer_bind (g->b, 1);
	lrg_gpu_program_set_float (g->program[P_OUTFLOW], "u_h", self->h);
	lrg_gpu_program_set_int (g->program[P_OUTFLOW], "u_balls", (gint) n_balls);
	dispatch (self, P_OUTFLOW, self->n);
	solve_pressure (self);
	BIND_ALL
	lrg_gpu_buffer_bind (g->pressure, 1);
	dispatch (self, P_CORRECT, self->n);
	dispatch (self, P_EXTEND, self->n);

	/* how many goes heat and smoke need: from some steps ago, with a reserve.
	 * The card itself holds them to what this step allows. */
	if (g->fastest_later != NULL && (self->offline || lrg_gpu_readback_is_ready (g->fastest_later)))
	{
		GBytes *bytes = lrg_gpu_readback_get_bytes (g->fastest_later);

		if (bytes != NULL && g_bytes_get_size (bytes) >= 4u)
			memcpy (&self->fastest, g_bytes_get_data (bytes, NULL), sizeof self->fastest);
		g_clear_object (&g->fastest_later);
	}
	lrg_gpu_buffer_write (g->fastest, 0, none, sizeof none);
	lrg_gpu_buffer_bind (g->fastest, 1);
	dispatch (self, P_FASTEST, self->n);
	if (g->fastest_later == NULL)
	{
		lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_TRANSFER);
		g->fastest_later = lrg_gpu_buffer_read_later (g->fastest, 0, 4);
	}
	for (i = 0; i < n_balls; i++)
		if (balls[i].blend > 0.0f)
			self->fastest = MAX (self->fastest, fabsf (balls[i].velocity[0]) + fabsf (balls[i].velocity[1]) + fabsf (balls[i].velocity[2]));
	goes = CLAMP ((guint) ceilf (1.2f * self->fastest * cells / 0.6f), 1u, MOST_PASSES);
	lrg_gpu_buffer_bind (g->w, 1);
	lrg_gpu_buffer_bind (g->fastest, 7);
	lrg_gpu_program_set_float (g->program[P_PASS], "u_mix", self->mixing * self->mixing * dt / (gfloat) goes);
	lrg_gpu_program_set_float (g->program[P_PASS], "u_cells", cells / (gfloat) goes);
	lrg_gpu_program_set_float (g->program[P_PASS], "u_keep", expf (-self->fading * dt / (gfloat) goes));
	lrg_gpu_program_set_float (g->program[P_PASS], "u_cool", 1.0f - expf (-self->cooling * dt / (gfloat) goes));
	for (i = 0; i < goes; i++)
	{
		LrgGpuBuffer *t = g->s;

		lrg_gpu_buffer_bind (g->s, 3);
		lrg_gpu_buffer_bind (g->r, 4);
		dispatch (self, P_PASS, self->n);
		g->s = g->r;
		g->r = t;
	}
	lrg_gpu_compute_end_timer (g->compute, "air.smoke");
	/* in a game the end of the frame does it, and does not hold up this thread */
	if (self->offline || !self->live)
		lrg_gpu_compute_flush (g->compute);
}

static void
start_read (LrgAirSmoke *self)
{
	SmokeGpu *g = self->gpu;

	lrg_gpu_buffer_bind (g->v, 0);
	lrg_gpu_buffer_bind (g->out, 1);
	lrg_gpu_buffer_bind (g->s, 3);
	dispatch (self, P_READ, self->n);
	lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_TRANSFER);
}

void
_lrg_air_smoke_gpu_read (LrgAirSmoke *self,
                         gboolean     now,
                         gfloat      *out)
{
	SmokeGpu   *g = self->gpu;
	const gsize size = 20u * self->total;

	if (now)
	{
		start_read (self);
		if (!lrg_gpu_buffer_read (g->out, 0, size, g->last))
			memset (g->last, 0, size);
		memcpy (out, g->last, size);
		return;
	}
	if (g->out_later != NULL && lrg_gpu_readback_is_ready (g->out_later))
	{
		GBytes *bytes = lrg_gpu_readback_get_bytes (g->out_later);

		if (bytes != NULL && g_bytes_get_size (bytes) >= size)
			memcpy (g->last, g_bytes_get_data (bytes, NULL), size);
		g_clear_object (&g->out_later);
	}
	if (g->out_later == NULL)
	{
		start_read (self);
		g->out_later = lrg_gpu_buffer_read_later (g->out, 0, size);
	}
	memcpy (out, g->last, size);
}

void
_lrg_air_smoke_gpu_fill (LrgAirSmoke  *self,
                         const gfloat *fresh)
{
	/* nothing was in a box that comes from that far */
	_lrg_air_smoke_gpu_move (self, self->n, fresh, NULL);
}

void
_lrg_air_smoke_gpu_move (LrgAirSmoke  *self,
                         const gint   *by,
                         const gfloat *fresh,
                         const gfloat *prepared)
{
	SmokeGpu     *g = self->gpu;
	const gsize   size = 5u * self->total;
	gfloat       *last = g_memdup2 (fresh, size * sizeof *fresh);
	LrgGpuBuffer *t;
	gint          c[3];
	gsize         i = 0;

	/* the numbers other systems read go along, those of some steps ago: the
	 * card is not waited for */
	for (c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
			{
				gint     f[3] = { c[0] + by[0], c[1] + by[1], c[2] + by[2] };
				gboolean in = TRUE;
				guint    k;

				for (k = 0; k < 3; k++)
					in = in && f[k] > 0 && f[k] < self->n[k] - 1;
				if (in)
					memcpy (last + 5u * i, g->last + 5u * ((gsize) f[0] + (gsize) self->n[0] * ((gsize) f[1] + (gsize) self->n[1] * (gsize) f[2])),
					        5u * sizeof *last);
			}
	g_free (g->last);
	g->last = last;
	g_clear_object (&g->out_later);

	write_place (self, prepared);
	self->place_new = FALSE;
	lrg_gpu_buffer_write (g->out, 0, fresh, size * sizeof *fresh);
	lrg_gpu_buffer_clear (g->e);
	lrg_gpu_buffer_bind (g->v, 0);
	lrg_gpu_buffer_bind (g->w, 1);
	lrg_gpu_buffer_bind (g->pressure, 2);
	lrg_gpu_buffer_bind (g->s, 3);
	lrg_gpu_buffer_bind (g->r, 4);
	lrg_gpu_buffer_bind (g->c, 5);
	lrg_gpu_buffer_bind (g->out, 6);
	lrg_gpu_buffer_bind (g->d, 7);
	lrg_gpu_program_set_ints (g->program[P_MOVE], "u_by", by, 3);
	dispatch (self, P_MOVE, self->n);
#define SWAP(a, b) t = g->a, g->a = g->b, g->b = t
	SWAP (v, w);
	SWAP (s, r);
	SWAP (pressure, d);
#undef SWAP
	/* the new part has no pressure yet */
	g->more = TRUE;
}

guint
_lrg_air_smoke_gpu_texture (LrgAirSmoke  *self,
                            const gfloat *to_sun)
{
	SmokeGpu *g = self->gpu;

	if (g->picture == NULL)
		g->picture = lrg_gpu_texture3d_new (g->compute, LRG_GPU_TEXEL_RGBA16F, (guint) self->n[0], (guint) self->n[1],
		                                    (guint) self->n[2], NULL);
	if (g->picture == NULL)
		return 0;
	lrg_gpu_compute_begin_timer (g->compute, "air.smoke-light");
	lrg_gpu_buffer_bind (g->s, 3);
	lrg_gpu_buffer_bind (g->c, 5);
	lrg_gpu_texture3d_bind_image (g->picture, 0, TRUE);
	lrg_gpu_program_set_floats (g->program[P_PICTURE], "u_sun", to_sun, 3);
	lrg_gpu_program_set_float (g->program[P_PICTURE], "u_h", self->h);
	dispatch (self, P_PICTURE, self->n);
	lrg_gpu_compute_barrier (g->compute, LRG_GPU_BARRIER_TEXTURE | LRG_GPU_BARRIER_IMAGE);
	lrg_gpu_compute_end_timer (g->compute, "air.smoke-light");
	return lrg_gpu_texture3d_get_gl_id (g->picture);
}
