/* lrg-smoke-threads-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The clear threads that bullets leave in smoke: finer than the cells of any of the two solvers,
 * so both draw them into what they have.
 */

#pragma once

#include <glib.h>
#include <raylib.h>

G_BEGIN_DECLS

#define SMOKE_THREADS 24u

typedef struct
{
	gfloat   from[3];
	gfloat   to[3];
	gfloat   radius;             /* of the bullet */
	gfloat   age;
	gfloat   seed;
	gboolean dragged;            /* the flow has what it took along */
} SmokeThread;

G_GNUC_INTERNAL GArray * _lrg_smoke_threads_new    (void);
/* The part of the way that lies in the box from @low to @high; nothing when none does. */
G_GNUC_INTERNAL void     _lrg_smoke_threads_add    (GArray       *self,
                                                    const gfloat *low,
                                                    const gfloat *high,
                                                    const gfloat *from,
                                                    const gfloat *to,
                                                    gfloat        radius);
/* Makes them older; they drift with @wind (nullable) and are gone after a while. */
G_GNUC_INTERNAL void     _lrg_smoke_threads_step   (GArray       *self,
                                                    const gfloat *wind,
                                                    gfloat        dt);
/* For a shader that has SMOKE_THREADS_GLSL; @shift is where the origin of its picture is. */
G_GNUC_INTERNAL void     _lrg_smoke_threads_upload (GArray       *self,
                                                    Shader        shader,
                                                    const gfloat *shift);

/* After "eye" is declared.  cut_threads (rd) once for a ray, then clear_thread () for each step:
 * how much of its smoke is left. Threads are thinner than the steps, so how much of the ray lies
 * in each is worked out before. */
#define SMOKE_THREADS_GLSL \
	"uniform int wakes;\n" \
	"uniform vec4 wakeA[24];\n"      /* where it begins, and how wide it is */ \
	"uniform vec4 wakeB[24];\n"      /* where it ends, and how clear it still is */ \
	"uniform vec4 wakeC[24];\n"      /* how far it swings, and its seed */ \
	"vec3 cuts[24];\n"               /* of this ray: from, to, how clear */ \
	"int cut_threads(vec3 rd) {\n" \
	"    int n = 0;\n" \
	"    for (int i = 0; i < wakes; i++) {\n" \
	"        vec3 u = wakeB[i].xyz - wakeA[i].xyz;\n" \
	"        float len = length(u);\n" \
	"        if (len < 1e-4) continue;\n" \
	"        u /= len;\n" \
	"        vec3 w = wakeA[i].xyz - eye;\n" \
	"        float k = dot(u, rd), away = max(1.0 - k * k, 1e-4);\n" \
	"        float t = (dot(w, rd) - k * dot(w, u)) / away;\n" \
	"        float s = clamp(dot(eye + rd * t, u) - dot(wakeA[i].xyz, u), 0.0, len);\n" \
	"        vec3 side = normalize(cross(u, abs(u.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));\n" \
	"        float f = s * 9.0 + wakeC[i].y;\n" \
	"        vec3 at = wakeA[i].xyz + u * s + wakeC[i].x * (side * sin(f) + cross(u, side) * sin(1.37 * f + 1.0));\n" \
	"        t = dot(at - eye, rd);\n" \
	"        float r = wakeA[i].w * (0.8 + 0.35 * sin(2.3 * f + 0.7)), d = length(eye + rd * t - at);\n" \
	"        if (t <= 0.0 || d >= r) continue;\n" \
	"        float half_ = min(sqrt(r * r - d * d) / sqrt(away), 4.0 * r);\n" \
	"        cuts[n++] = vec3(t - half_, t + half_, wakeB[i].w * smoothstep(1.0, 0.5, d / r));\n" \
	"    }\n" \
	"    return n;\n" \
	"}\n" \
	"float clear_thread(int n, float t, float dt) {\n" \
	"    float left = 1.0;\n" \
	"    for (int j = 0; j < n; j++)\n" \
	"        left *= 1.0 - cuts[j].z * clamp((min(t + 0.5 * dt, cuts[j].y) - max(t - 0.5 * dt, cuts[j].x)) / dt, 0.0, 1.0);\n" \
	"    return left;\n" \
	"}\n" \
	/* the far wall of a hole lies in its shadow, or nobody would see one in thick smoke */ \
	"float shade_thread(int n, float t) {\n" \
	"    float light = 1.0;\n" \
	"    for (int j = 0; j < n; j++) {\n" \
	"        float deep = max(cuts[j].y - cuts[j].x, 1e-3);\n" \
	"        if (t > cuts[j].x) light *= 1.0 - 0.72 * cuts[j].z * exp(-max(t - cuts[j].y, 0.0) / (0.9 * deep));\n" \
	"    }\n" \
	"    return light;\n" \
	"}\n"

G_END_DECLS
