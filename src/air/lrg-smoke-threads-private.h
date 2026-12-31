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

#define SMOKE_THREADS 32u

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

/* After "eye" is declared.  cut_threads (rd) once for a ray finds the threads near it, then
 * clear_thread () for each step says how much of its smoke is left, and shade_thread () how light
 * it is there: the far wall of a hole lies in its shadow, or nobody would see one in thick smoke.
 * wakeA: where it begins, and how wide it is; wakeB: where it ends, and how clear it still is;
 * wakeC: how far it swings, and its seed. */
#define SMOKE_THREADS_GLSL \
	"uniform int wakes;\n" \
	"uniform vec4 wakeA[32];\n" \
	"uniform vec4 wakeB[32];\n" \
	"uniform vec4 wakeC[32];\n" \
	"int near_wakes[32];\n" \
	"float wake_cleared, wake_since;\n" \
	"int cut_threads(vec3 rd) {\n" \
	"    int n = 0;\n" \
	"    wake_cleared = 0.0; wake_since = 1e3;\n" \
	"    for (int i = 0; i < wakes; i++) {\n" \
	"        vec3 u = wakeB[i].xyz - wakeA[i].xyz;\n" \
	"        float len = length(u);\n" \
	"        if (len < 1e-4) continue;\n" \
	"        u /= len;\n" \
	"        vec3 w = wakeA[i].xyz - eye;\n" \
	"        float k = dot(u, rd), away = max(1.0 - k * k, 1e-4);\n" \
	"        float s = clamp(dot(eye + rd * ((dot(w, rd) - k * dot(w, u)) / away), u) - dot(wakeA[i].xyz, u), 0.0, len);\n" \
	"        vec3 at = wakeA[i].xyz + u * s;\n" \
	"        float t = dot(at - eye, rd);\n" \
	"        if (t > 0.0 && length(eye + rd * t - at) < 1.2 * wakeA[i].w + 1.6 * wakeC[i].x) near_wakes[n++] = i;\n" \
	"    }\n" \
	"    return n;\n" \
	"}\n" \
	"float clear_thread(int n, vec3 rd, float t, float dt) {\n" \
	"    float left = 0.0;\n" \
	"    for (int j = 0; j < 3; j++) {\n" \
	"        vec3 q = eye + rd * (t + (float(j) - 1.0) * dt / 3.0);\n" \
	"        float here = 1.0;\n" \
	"        for (int c = 0; c < n; c++) {\n" \
	"            int i = near_wakes[c];\n" \
	"            vec3 u = wakeB[i].xyz - wakeA[i].xyz;\n" \
	"            float len = length(u);\n" \
	"            u /= len;\n" \
	"            float s = dot(q - wakeA[i].xyz, u);\n" \
	"            if (s < 0.0 || s > len) continue;\n" \
	"            float f = 3.0 * (s + dot(wakeA[i].xyz, u)) + wakeC[i].y;\n" \
	"            vec3 side = normalize(cross(u, abs(u.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));\n" \
	"            vec3 at = wakeA[i].xyz + u * s + wakeC[i].x * (side * sin(f) + cross(u, side) * sin(1.37 * f + 1.0));\n" \
	"            float r = wakeA[i].w * (0.85 + 0.25 * sin(2.3 * f + 0.7) + 0.10 * sin(7.1 * f));\n" \
	"            here *= 1.0 - wakeB[i].w * smoothstep(1.0, 0.6, length(q - at) / r);\n" \
	"        }\n" \
	"        left += here / 3.0;\n" \
	"    }\n" \
	"    wake_cleared += (1.0 - left) * dt;\n" \
	"    wake_since = left < 0.7 ? 0.0 : wake_since + dt;\n" \
	"    return left;\n" \
	"}\n" \
	"float shade_thread() {\n" \
	"    return 1.0 - 0.75 * clamp(wake_cleared / 0.08, 0.0, 1.0) * exp(-wake_since / 0.14);\n" \
	"}\n"

G_END_DECLS
