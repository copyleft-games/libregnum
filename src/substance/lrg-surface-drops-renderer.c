/* lrg-surface-drops-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Draws drops and film.  First what they do to the surface: the film darkens and
 * shines, and each drop throws the sun's light together, by a table of rays that
 * were followed through pieces of balls.  Then the picture is copied, and each
 * drop is a lens over it: the way to the eye is bent where it leaves the water
 * and, when there is glass behind and not skin, where it leaves the glass.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <graylib.h>

#include "lrg-surface-drops-renderer.h"
#include "lrg-surface-drops-private.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../liquid/lrg-liquid-matter.h"

#define GL_FRAMEBUFFER_BIND (0x8D40)
#define GL_ZERO_            (0)
#define GL_ONE_             (1)
#define GL_SRC_COLOR_       (0x0300)
#define GL_SRC_ALPHA_       (0x0302)
#define GL_LESS_SRC_ALPHA_  (0x0303)
#define GL_ADD_             (0x8006)
#define LEVELS       (3)
#define SUN_ANGLES   (6)          /* tiles of the table of light: by angle, 20 .. 150 degrees */
#define SUN_HEIGHTS  (8)          /* and by the sine of the sun's height, 0.12 .. 1 */
#define SUN_TILE     (48)
#define SUN_REACH    (2.5f)       /* radii from the middle to its side */
#define INSTANCE     (16)         /* floats of a drop */

/* One drop: a piece of a ball, flattened, drawn out and leaning. */
static const gchar drop_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec2 grid;\n"        /* from the top to the edge, round */
	"layout(location = 1) in vec4 place;\n"       /* and radius */
	"layout(location = 2) in vec4 up;\n"          /* and height */
	"layout(location = 3) in vec4 way;\n"         /* and stretch */
	"layout(location = 4) in vec4 more;\n"        /* angle, lean, stain, wide in pixels */
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"out vec3 at;\n"
	"out vec3 normal;\n"
	"flat out vec3 base;\n"
	"flat out vec3 above;\n"
	"flat out vec4 kind;\n"                       /* radius, height, stain, pixels */
	"flat out float ball;\n"
	"flat out float bend;\n"                     /* how far it turns from the middle to its edge */
	"void main() {\n"
	"    float angle = more.x;\n"
	"    bend = angle;\n"
	"    float t = grid.x * angle;\n"
	"    vec2 round_ = vec2(cos(grid.y), sin(grid.y));\n"
	"    vec3 p;\n"
	"    vec3 n;\n"
	"    ball = angle > 3.1 ? 1.0 : 0.0;\n"
	"    if (ball > 0.5) {\n"
	"        n = vec3(sin(t) * round_, cos(t));\n"
	"        p = n * place.w;\n"
	"    } else {\n"
	"        float wide = place.w / max(sin(angle), 0.02);\n"
	"        float high = up.w / max(1.0 - cos(angle), 1e-4);\n"
	"        p = vec3(wide * sin(t) * round_, high * (cos(t) - cos(angle)));\n"
	"        n = vec3(sin(t) * round_ / wide, cos(t) / high);\n"
	/* drawn out: more behind than before, as wide and high as that leaves */
	"        float s = way.w;\n"
	"        float along = p.x < 0.0 ? 1.0 + 1.4 * (s - 1.0) : 1.0 + 0.6 * (s - 1.0);\n"
	"        float across = pow(s, -0.35);\n"
	"        float low = pow(s, -0.65);\n"
	"        p *= vec3(along, across, low);\n"
	"        n /= vec3(along, across, low);\n"
	/* and it sags to where it is pulled */
	"        float lean = 0.35 * more.y;\n"
	"        p.x += lean * p.z;\n"
	"        n.z -= lean * n.x;\n"
	"        p.z -= 0.04 * up.w;\n"
	"    }\n"
	"    vec3 side = cross(up.xyz, way.xyz);\n"
	"    mat3 turn = mat3(way.xyz, side, up.xyz);\n"
	"    at = place.xyz + turn * p;\n"
	"    normal = turn * n;\n"
	"    base = place.xyz;\n"
	"    above = up.xyz;\n"
	"    kind = vec4(place.w, up.w, more.z, more.w);\n"
	"    gl_Position = projection * view * vec4(at, 1.0);\n"
	"}\n";

/* The light set's library comes before these: all lamps, shadows, sky. */
static const gchar scene_glsl[] =
	"uniform sampler2D sceneTex;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform vec3 eye;\n"
	"uniform vec3 toEye;\n"         /* without perspective: the way to it */
	"uniform vec3 lightOrigin;\n"
	"uniform vec4 optics;\n"        /* index, 0, 0, smallest in pixels */
	"uniform vec3 absorb;\n"        /* 1/m */
	"uniform vec3 deep;\n"          /* the colour of a lot of it */
	"uniform vec3 stainAbsorb;\n"   /* m2/kg */
	"uniform vec3 stainDeep;\n"
	"vec3 scene(vec2 p) { vec3 c = texture(sceneTex, p).rgb; return outputLinear != 0 ? c : lrg_to_linear(c); }\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return projection[3][3] > 0.5 ? (projection[3][2] - z) / projection[2][2] : projection[3][2] / (z + projection[2][2]);\n"
	"}\n"
	"vec3 on_screen(vec3 w) {\n"
	"    vec4 e = view * vec4(w, 1.0);\n"
	"    vec4 c = projection * e;\n"
	"    return vec3(c.xy / c.w * 0.5 + 0.5, -e.z);\n"
	"}\n"
	"vec3 way_to_eye(vec3 w) { return projection[3][3] > 0.5 ? toEye : normalize(eye - w); }\n"
	"vec3 out_color(vec3 c) { return outputLinear != 0 ? c : lrg_to_display(c); }\n"
	/* The light on water.  It is clear, so what all lamps do to its body is next to
	 * nothing: there is what it mirrors, and the point of the sun, for which alone
	 * the shadow has to be known. */
	"vec3 water_light(vec3 p, vec3 ng, vec3 n, vec3 v, vec3 body, float rough, float mirror) {\n"
	"#if QUALITY > 1\n"
	"    return lrg_light_pbr(p, n, v, vec4(body, 1.0), 0.0, rough, 1.0);\n"
	"#else\n"
	"    vec3 l = -sunDirection;\n"
	"    float nl = dot(n, l);\n"
	"    float nv = max(dot(n, v), 0.05);\n"
	"    bool dull = max(body.r, max(body.g, body.b)) > 0.004;\n"
	"    vec3 c = lrg_env_active() ? lrg_env_specular(n, v, rough) * mirror : lrg_to_linear(ambientColor) * mirror;\n"
	"    float point = 0.0;\n"
	"    if (nl > 0.0) {\n"
	"        vec3 h = normalize(l + v);\n"
	"        float a2 = pow(rough, 4.0);\n"
	"        float nh = clamp(dot(n, h), 0.0, 1.0);\n"
	"        float dd = nh * nh * (a2 - 1.0) + 1.0;\n"
	"        float f = 0.02 + 0.98 * pow(1.0 - clamp(dot(v, h), 0.0, 1.0), 5.0);\n"
	"        point = 0.25 * f * a2 / (dd * dd) / max(nv, 0.3);\n"
	"    }\n"
	"    if ((point > 0.003 || dull) && dot(sunColor, sunColor) > 0.0)\n"
	"        c += lrg_to_linear(sunColor) * lrg_sun_shade(p, ng) * (point + body * max(nl, 0.0));\n"
	"    if (dull) c += body * (lrg_env_active() ? lrg_env_diffuse(n) : lrg_to_linear(ambientColor));\n"
	/* lamps show as points, too, without their shadows */
	"    for (int i = 0; i < 4 && i < lightCount && useGrid == 0; i++) {\n"
	"        vec3 d = lightPosition[i] - p;\n"
	"        float r2 = dot(d, d);\n"
	"        float fade = clamp(1.0 - r2 / max(lightRadius[i] * lightRadius[i], 1e-6), 0.0, 1.0);\n"
	"        vec3 k = d * inversesqrt(max(r2, 1e-8));\n"
	"        vec3 h = normalize(k + v);\n"
	"        float a2 = pow(rough, 4.0);\n"
	"        float nh = clamp(dot(n, h), 0.0, 1.0);\n"
	"        float dd = nh * nh * (a2 - 1.0) + 1.0;\n"
	"        c += lightColor[i] * fade * fade * max(dot(n, k), 0.0) * (0.02 * 0.25 * a2 / (dd * dd) / max(nv, 0.3) + body);\n"
	"    }\n"
	"    return c;\n"
	"#endif\n"
	"}\n";

static const gchar drop_fs[] =
	"in vec3 at;\n"
	"in vec3 normal;\n"
	"flat in vec3 base;\n"
	"flat in vec3 above;\n"
	"flat in vec4 kind;\n"
	"flat in float ball;\n"
	"flat in float bend;\n"
	"out vec4 finalColor;\n"
	/* What is seen along a ray that leaves the water at @w. */
	"vec3 behind(vec3 w, vec3 d, float gap) {\n"
	"    vec3 s = on_screen(w + d * gap);\n"
	"    vec2 p = s.xy;\n"
	/* beyond the picture there is the sky */
	"    float out_ = max(max(-p.x, p.x - 1.0), max(-p.y, p.y - 1.0));\n"
	"    vec3 c = scene(clamp(p, vec2(0.001), vec2(0.999)));\n"
	"    if (out_ > 0.0 && lrg_env_active()) c = mix(c, lrg_env_specular(d, d, 0.1), clamp(out_ * 8.0, 0.0, 1.0));\n"
	"    return c;\n"
	"}\n"
	"void main() {\n"
	"    vec3 v = way_to_eye(at);\n"
	"    vec3 n = normalize(normal);\n"
	"    float shown = smoothstep(0.5 * optics.w, 1.5 * optics.w, kind.w);\n"
	"    if (shown <= 0.0) discard;\n"
	"    float inv = 1.0 / optics.x;\n"
	"    bool through = dot(n, v) < 0.0;\n"        /* seen through what it sits on */
	"    if (through && ball < 0.5 && dot(above, v) > 0.0) discard;\n"
	"    vec3 ng = n;\n"
	"    vec3 col;\n"
	"    float path;\n"
	"    vec3 seen;\n"
	"    vec3 here = on_screen(at);\n"
	"#if QUALITY == 0\n"
	/* what is behind stays where it is: only what it mirrors and takes away */
	"    path = kind.y;\n"
	"    seen = vec3(0.0);\n"
	"    if (through) discard;\n"
	"#else\n"
	"    if (ball > 0.5) {\n"
	/* a ball: in, across and out again */
	"        if (through) discard;\n"
	"        vec3 d = refract(-v, n, inv);\n"
	"        path = 2.0 * kind.x * max(-dot(d, n), 0.0);\n"
	"        vec3 e = at + d * path;\n"
	"        vec3 m = normalize(base - e);\n"
	"        vec3 o = refract(d, m, optics.x);\n"
	"        if (dot(o, o) < 0.5) o = d;\n"
	"        vec3 q = on_screen(e);\n"
	"        float gap = view_dist(texture(sceneDepth, clamp(here.xy, 0.0, 1.0)).r) - q.z;\n"
	"        seen = behind(e, o, clamp(gap, 0.0, 50.0));\n"
	"    } else if (through) {\n"
	/* from behind the glass: in at the flat side, out at the round one */
	"        vec3 d = refract(-v, -above, inv);\n"
	"        vec3 o = refract(d, -n, optics.x);\n"
	"        path = kind.y * 0.7;\n"
	"        float gap = view_dist(texture(sceneDepth, clamp(here.xy, 0.0, 1.0)).r) - here.z;\n"
	"        seen = dot(o, o) < 0.5 ? (lrg_env_active() ? lrg_env_specular(reflect(d, n), reflect(d, n), 0.1) : vec3(0.1))\n"
	"                              : behind(at, o, clamp(gap, 0.0, 50.0));\n"
	"    } else {\n"
	"        vec3 d = refract(-v, n, inv);\n"
	"        float down = max(-dot(d, above), 0.05);\n"
	"        path = max(dot(at - base, above), 0.0) / down;\n"
	"        path = min(path, 4.0 * kind.x);\n"
	"        vec3 e = at + d * path;\n"
	"        vec3 q = on_screen(e);\n"
	"        float gap = view_dist(texture(sceneDepth, clamp(q.xy, 0.0, 1.0)).r) - q.z;\n"
	/* skin is right there; behind glass there is a room */
	"        float far = smoothstep(kind.x, 4.0 * kind.x, gap);\n"
	"        seen = behind(e, d, 0.0);\n"
	"        if (far > 0.0) {\n"
	"            vec3 o = refract(d, above, optics.x);\n"
	"            vec3 b = dot(o, o) < 0.5 ? (lrg_env_active() ? lrg_env_specular(reflect(d, above), reflect(d, above), 0.1) : seen)\n"
	"                                     : behind(e, o, clamp(gap, 0.0, 50.0) / max(dot(o, -v), 0.2));\n"
	"            seen = mix(seen, b, far);\n"
	"        }\n"
	"    }\n"
	"#endif\n"
	"    vec3 lost = exp(-(absorb + stainAbsorb * kind.z) * path * 1.5);\n"
	"    vec3 body = mix(deep, stainDeep, clamp(kind.z * 0.02, 0.0, 1.0)) * (vec3(1.0) - lost);\n"
	"    float nv = clamp(abs(dot(n, v)), 0.0, 1.0);\n"
	"    float f0 = pow((optics.x - 1.0) / (optics.x + 1.0), 2.0);\n"
	"    float mirror = f0 + (1.0 - f0) * pow(1.0 - nv, 5.0);\n"
	/* The sun is seen in a spot that is far smaller than a pixel; what counts is by
	 * how much the surface turns in one: then no drop has a hole where its bright
	 * point falls between two. */
	"    float rough = clamp(sqrt(0.75 * bend / max(kind.w, 1.0)), 0.045, 0.6);\n"
	"    vec3 p = at - lightOrigin;\n"
	"    vec3 lit = through ? body * 0.3 : water_light(p, ball > 0.5 ? n : above, n, v, body, rough, mirror);\n"
	"#if QUALITY == 0\n"
	"    float stays = (1.0 - mirror) * dot(lost, vec3(0.333));\n"
	"    finalColor = vec4(out_color(lit) * shown, 1.0 - stays * shown - (1.0 - shown));\n"
	"    return;\n"
	"#endif\n"
	"    col = seen * lost * (1.0 - mirror) + lit;\n"
	/* where the edge is thin nothing is bent: no line round it */
	"    finalColor = vec4(out_color(col), shown);\n"
	"}\n";

/* Its depth only, for what works by that after. */
static const gchar depth_fs[] =
	"in vec3 at;\n"
	"flat in vec4 kind;\n"
	"out vec4 finalColor;\n"
	"uniform float smallest;\n"
	"void main() {\n"
	"    if (kind.w < smallest) discard;\n"
	"    finalColor = vec4(0.0);\n"
	"}\n";

/* A drop's shadow and the light it gathers, on the surface round it. */
static const gchar sun_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec2 grid;\n"        /* -1 .. 1 */
	"layout(location = 1) in vec4 place;\n"
	"layout(location = 2) in vec4 up;\n"
	"layout(location = 3) in vec4 way;\n"
	"layout(location = 4) in vec4 more;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform vec3 toSun;\n"
	"uniform float reach;\n"
	"out vec3 at;\n"
	"out vec2 local;\n"
	"flat out vec3 above;\n"
	"flat out vec4 kind;\n"                       /* angle, height of the sun, 0, pixels */
	"void main() {\n"
	"    float h = dot(toSun, up.xyz);\n"
	"    vec3 s = toSun - h * up.xyz;\n"
	"    s = dot(s, s) > 1e-6 ? normalize(s) : way.xyz;\n"
	"    vec3 t = cross(up.xyz, s);\n"
	"    float wide = place.w * reach * (0.5 + 0.5 * way.w);\n"
	"    at = place.xyz + (grid.x * s + grid.y * t) * wide;\n"
	"    local = grid;\n"
	"    above = up.xyz;\n"
	"    float angle = 2.0 * atan(up.w / max(place.w, 1e-9));\n"
	"    kind = vec4(angle, h, 0.0, more.w);\n"
	"    vec4 e = view * vec4(at, 1.0);\n"
	"    e.xyz *= projection[3][3] > 0.5 ? 1.0 : 0.998;\n"
	"    gl_Position = more.x > 3.1 || h < 0.05 ? vec4(2.0, 2.0, 2.0, 1.0) : projection * e;\n"
	"}\n";

static const gchar sun_fs[] =
	"in vec3 at;\n"
	"in vec2 local;\n"
	"flat in vec3 above;\n"
	"flat in vec4 kind;\n"
	"out vec4 finalColor;\n"
	"uniform sampler2D sunTable;\n"
	"uniform float smallest;\n"
	"const vec2 TILES = vec2(6.0, 8.0);\n"
	"float tile(vec2 t, vec2 p) {\n"
	"    vec2 q = clamp(p, vec2(0.5 / 48.0), vec2(1.0 - 0.5 / 48.0));\n"
	"    return texture(sunTable, (t + q) / TILES).r;\n"
	"}\n"
	"void main() {\n"
	"    vec2 at_ = vec2((degrees(kind.x) - 20.0) / 130.0 * 5.0, (kind.y - 0.12) / 0.88 * 7.0);\n"
	"    at_ = clamp(at_, vec2(0.0), vec2(4.999, 6.999));\n"
	"    vec2 f = fract(at_);\n"
	"    vec2 t = floor(at_);\n"
	"    vec2 p = local * 0.5 + 0.5;\n"
	"    float c = mix(mix(tile(t, p), tile(t + vec2(1.0, 0.0), p), f.x),\n"
	"                  mix(tile(t + vec2(0.0, 1.0), p), tile(t + vec2(1.0, 1.0), p), f.x), f.y);\n"
	"    float edge = max(abs(local.x), abs(local.y));\n"
	"    c = mix(c, 1.0, smoothstep(0.75, 1.0, edge));\n"
	"    c = mix(1.0, c, smoothstep(0.05, 0.15, kind.y) * smoothstep(0.5 * smallest, 1.5 * smallest, kind.w));\n"
	/* of all the light there only the sun's is bent like that */
	"    if (abs(c - 1.0) < 0.015) discard;\n"
	"    vec3 q = at - lightOrigin;\n"
	"    vec3 sun = lrg_to_linear(sunColor) * lrg_sun_shade(q, above) * max(dot(above, -sunDirection), 0.0);\n"
	"    vec3 all_ = max(sun + (lrg_env_active() ? lrg_env_diffuse(above) : lrg_to_linear(ambientColor)), vec3(1e-4));\n"
	"    vec3 m = vec3(1.0) + clamp(sun / all_, vec3(0.0), vec3(1.0)) * (c - 1.0);\n"
	"    finalColor = vec4(out_color(max(m, vec3(0.0))), 1.0);\n"
	"}\n";

static const gchar film_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"       /* and thickness, m */
	"layout(location = 1) in vec4 up;\n"          /* and how much of it is dew */
	"layout(location = 2) in vec4 more;\n"        /* stain, soaked, under drops, their size */
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform float high;\n"                       /* half the picture, pixels */
	"uniform float smallest;\n"
	"out vec3 at;\n"
	"out vec3 normal;\n"
	"out vec4 film;\n"                            /* thickness, dew, stain, soaked */
	"out float beads;\n"
	"void main() {\n"
	"    at = place.xyz + up.xyz * 5e-5;\n"
	"    normal = up.xyz;\n"
	"    film = vec4(place.w, up.w, more.x, more.y);\n"
	"    vec4 e = view * vec4(at, 1.0);\n"
	"    float px = more.w * projection[1][1] * high / (projection[3][3] > 0.5 ? 1.0 : max(-e.z, 1e-3));\n"
	"    beads = more.z * (1.0 - smoothstep(0.5 * smallest, 1.5 * smallest, px));\n"
	"    e.xyz *= projection[3][3] > 0.5 ? 1.0 : 0.9985;\n"
	"    gl_Position = projection * e;\n"
	"}\n";

static const gchar film_fs[] =
	"in vec3 at;\n"
	"in vec3 normal;\n"
	"in vec4 film;\n"
	"in float beads;\n"
	"out vec4 finalColor;\n"
	"uniform int adding;\n"
	"void main() {\n"
	"    vec3 n = normalize(normal);\n"
	"    vec3 v = way_to_eye(at);\n"
	/* from behind, through glass, it neither shines nor covers */
	"    float front = dot(n, v) < 0.0 ? 0.0 : 1.0;\n"
	"    float thick = max(film.x, 0.0);\n"
	"    float dew = clamp(film.y, 0.0, 1.0) * (1.0 - exp(-thick / 3e-5));\n"
	"    float wet = smoothstep(1e-6, 1.5e-5, thick) * (1.0 - clamp(film.y, 0.0, 1.0));\n"
	"    float white = 0.40 * dew;\n"
	"    if (adding == 0) {\n"
	/* the way in and out again; and what is soaked throws less back */
	"        vec3 lost = exp(-(absorb * thick + stainAbsorb * film.z) * 2.5);\n"
	"        lost *= mix(1.0, 0.42, clamp(film.w, 0.0, 1.0)) * (1.0 - white) * (1.0 - 0.03 * wet);\n"
	"        finalColor = vec4(out_color(lost), 1.0);\n"
	"        return;\n"
	"    }\n"
	"    if (front < 0.5) n = -n;\n"
	"    vec3 p = at - lightOrigin;\n"
	"    vec3 c = vec3(0.0);\n"
	"    wet *= front;\n"
	"    vec3 lost = exp(-(absorb * thick + stainAbsorb * film.z) * 2.5);\n"
	/* the colour of what takes most of the light */
	"    float dry = dot(stainAbsorb, vec3(1.0)) * film.z;\n"
	"    vec3 body = mix(deep, stainDeep, dry / (dry + dot(absorb, vec3(1.0)) * thick + 1e-6)) * (vec3(1.0) - lost) + vec3(0.8) * white;\n"
	"    float cover = max(max(wet, white), smoothstep(0.0, 0.004, max(body.r, max(body.g, body.b))));\n"
	"    float edge = 0.02 + 0.98 * pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 5.0);\n"
	/* what is dry does not mirror */
	/* threads stand out of what is thinner than they are: wet cloth has a sheen and
	 * is no mirror */
	"    float woven = 0.7 * clamp(film.w, 0.0, 1.0) * exp(-thick / 1.5e-3);\n"
	"    edge = 0.02 + (edge - 0.02) * (1.0 - woven);\n"
	"    if (cover > 0.0) c += water_light(p, n, n, v, body, mix(max(0.11, woven), 0.6, clamp(dew * 2.0 + 1.0 - max(wet, white), 0.0, 1.0)), edge * max(wet, white)) * cover * (1.0 - woven);\n"
	/* drops too small to see one by one: a glitter over all of it */
	"    if (beads * front > 0.01) c += water_light(p, n, n, v, vec3(0.0), 0.4, edge) * beads;\n"
	"    finalColor = vec4(out_color(c), 1.0);\n"
	"}\n";

typedef struct
{
	gfloat f[INSTANCE];
} Instance;

struct _LrgSurfaceDropsRenderer
{
	GObject    parent_instance;

	gfloat     smallest;
	guint      quality;
	gfloat     stain_absorb[3];
	gfloat     stain_deep[3];

	gconstpointer context;        /* the window all of the below is of */
	gboolean   tried;
	gboolean   ok;
	GrlShader *drop;
	GrlShader *sun;
	GrlShader *film;
	GrlShader *depth;
	LrgLightSet *known;        /* not a reference: only to tell it from another */
	guint      vaos[LEVELS + 1];
	guint      grids[LEVELS + 1];
	guint      corners_of[LEVELS + 1];
	gint       n_grid[LEVELS + 1];
	guint      instances;
	guint      room;
	guint      film_vao;
	guint      film_vbo;
	guint      film_room;
	guint      film_n;            /* corners in it */
	guint32    film_serial;       /* of what they were made */
	guint32    film_pose;
	guint      film_age;          /* pictures since */
	LrgSurfaceDrops *film_of;     /* weak: others may be made where these were */
	GrlShader *plain;             /* for drops of which none is large enough to see through */
	guint      table;
	SceneCopy  scene;

	GArray    *sorted[LEVELS];
	GArray    *corners;
	guint      n_drawn[LEVELS];
	gint       last_w;
	gint       last_h;
};

G_DEFINE_FINAL_TYPE (LrgSurfaceDropsRenderer, lrg_surface_drops_renderer, G_TYPE_OBJECT)

/* ==========================================================================
 * The sun through a drop
 * ========================================================================== */

/* Follows rays of the sun through a piece of a ball that covers a circle of
 * radius 1, down to what it lies on: how much light comes to each place, against
 * none in the way.  The sun is on the side of +x. */
static void
follow_sun (gdouble  angle,
            gdouble  sine,
            gfloat  *out)
{
	const guint   rays = 6;       /* a side, for each place */
	const gdouble cosine = sqrt (MAX (1.0 - sine * sine, 0.0));
	const gdouble d[3] = { -cosine, 0.0, -sine };
	const gdouble r = 1.0 / sin (angle);
	const gdouble c = -cos (angle) * r;      /* the middle of the ball */
	const gdouble side = 2.0 * SUN_REACH / SUN_TILE;
	const gint    n = SUN_TILE * (gint) rays;
	/* rays that end beyond the tile without the drop can end in it */
	const gint    more = n / 2;
	gint          x;
	gint          y;

	memset (out, 0, sizeof (gfloat) * SUN_TILE * SUN_TILE);
	for (y = 0; y < n; y++)
		for (x = -more; x < n + more; x++)
		{
			gdouble p[3] = { (x + 0.5) / rays * side - SUN_REACH, (y + 0.5) / rays * side - SUN_REACH, 0.0 };
			gdouble much = 1.0 / (rays * rays);
			/* where the way down to p goes into the ball: the highest place */
			const gdouble m[3] = { p[0], p[1], -c };
			const gdouble b = -(m[0] * d[0] + m[1] * d[1] + m[2] * d[2]);
			const gdouble q = m[0] * m[0] + m[1] * m[1] + m[2] * m[2] - r * r;
			const gdouble disc = b * b - q;
			gint          i;
			gint          j;

			if (disc > 0.0)
			{
				const gdouble t = b - sqrt (disc);       /* below 0: up the ray */
				const gdouble h[3] = { p[0] + t * d[0], p[1] + t * d[1], t * d[2] };

				if (h[2] > 1e-6)
				{
					const gdouble nrm[3] = { h[0] / r, h[1] / r, (h[2] - c) / r };
					const gdouble in = -(d[0] * nrm[0] + d[1] * nrm[1] + d[2] * nrm[2]);
					const gdouble eta = 1.0 / 1.333;
					const gdouble k = 1.0 - eta * eta * (1.0 - in * in);
					const gdouble w = eta * in - sqrt (k);
					const gdouble o[3] = { eta * d[0] + w * nrm[0], eta * d[1] + w * nrm[1], eta * d[2] + w * nrm[2] };

					if (in <= 0.0 || o[2] > -1e-3)
						continue;
					much *= 1.0 - (0.02 + 0.98 * pow (1.0 - in, 5.0));
					p[0] = h[0] - o[0] / o[2] * h[2];
					p[1] = h[1] - o[1] / o[2] * h[2];
				}
			}
			i = (gint) floor ((p[0] + SUN_REACH) / side);
			j = (gint) floor ((p[1] + SUN_REACH) / side);
			if (i >= 0 && j >= 0 && i < SUN_TILE && j < SUN_TILE)
				out[j * SUN_TILE + i] += (gfloat) much;
		}
}

/* A number that is not below 0, as half a float; what is too large is the largest. */
static guint16
to_half (gfloat f)
{
	gint     e;
	gdouble  m = frexp (f, &e);      /* 0.5 .. 1 */

	if (!(f > 6.2e-5f))
		return 0;
	if (f >= 65504.0f)
		return 0x7bff;
	return (guint16) (((guint) (e + 14) << 10) + (guint) ((2.0 * m - 1.0) * 1024.0));
}

static guint
make_table (void)
{
	static gsize   once = 0;
	static gfloat *all;

	if (g_once_init_enter (&once))
	{
		const guint w = SUN_ANGLES * SUN_TILE;
		gfloat      one[SUN_TILE * SUN_TILE];
		guint       a;
		guint       h;
		guint       y;

		all = g_new (gfloat, w * SUN_HEIGHTS * SUN_TILE);
		for (h = 0; h < SUN_HEIGHTS; h++)
			for (a = 0; a < SUN_ANGLES; a++)
			{
				follow_sun ((20.0 + 130.0 * a / (SUN_ANGLES - 1)) * G_PI / 180.0, 0.12 + 0.88 * h / (SUN_HEIGHTS - 1), one);
				for (y = 0; y < SUN_TILE; y++)
					memcpy (&all[(h * SUN_TILE + y) * w + a * SUN_TILE], &one[y * SUN_TILE], sizeof (gfloat) * SUN_TILE);
			}
		g_once_init_leave (&once, 1);
	}
	{
		const guint         w = SUN_ANGLES * SUN_TILE;
		const guint         n = w * SUN_HEIGHTS * SUN_TILE;
		g_autofree guint16 *halves = NULL;
		guint               t;
		guint               i;

		/* OpenGL ES mixes texels of half floats, but not of whole ones: a texture
		 * of those would be black there */
		if (lrg_glsl_is_es ())
		{
			halves = g_new (guint16, n);
			for (i = 0; i < n; i++)
				halves[i] = to_half (all[i]);
		}
		t = rlLoadTexture (halves != NULL ? (gconstpointer) halves : all, (gint) w, SUN_HEIGHTS * SUN_TILE,
		                   halves != NULL ? RL_PIXELFORMAT_UNCOMPRESSED_R16 : RL_PIXELFORMAT_UNCOMPRESSED_R32, 1);
		rlTextureParameters (t, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (t, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (t, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
		rlTextureParameters (t, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
		return t;
	}
}

/* ==========================================================================
 * On the card
 * ========================================================================== */

static GrlShader *
make_shader (const gchar *vertex,
             const gchar *fragment,
             guint        quality)
{
	g_autofree gchar *high = g_strdup_printf ("#define QUALITY %u\n", quality);
	g_autofree gchar *fs = g_strconcat (LRG_GLSL_HEADER, high, lrg_light_set_get_glsl_library (), scene_glsl, fragment, NULL);
	GrlShader        *s = grl_shader_new_from_memory (vertex, fs, NULL);

	if (s != NULL && ((Shader *) grl_shader_get_handle (s))->id == rlGetShaderIdDefault ())
		g_clear_object (&s);
	return s;
}

/* The tops of drops as triangles: rings from the top to the edge. */
static void
make_grid (LrgSurfaceDropsRenderer *self,
           guint                    level)
{
	static const guint rings[LEVELS] = { 2, 4, 8 };
	static const guint around[LEVELS] = { 8, 14, 28 };
	g_autoptr(GArray)  v = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  t = g_array_new (FALSE, FALSE, sizeof (guint16));
	guint              i;
	guint              j;

	if (level == LEVELS)
	{
		static const gfloat  quad[8] = { -1, -1, 1, -1, 1, 1, -1, 1 };
		static const guint16 two[6] = { 0, 1, 2, 0, 2, 3 };

		g_array_append_vals (v, quad, 8);
		g_array_append_vals (t, two, 6);
	}
	else
	{
		const guint n = around[level] + 1;

		for (i = 0; i <= rings[level]; i++)
			for (j = 0; j < n; j++)
			{
				const gfloat  p[2] = { (gfloat) i / (gfloat) rings[level], 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) around[level] };
				const guint16 k = (guint16) (i * n + j);
				const guint16 two[6] = { k, (guint16) (k + n), (guint16) (k + n + 1), k, (guint16) (k + n + 1), (guint16) (k + 1) };

				g_array_append_vals (v, p, 2);
				if (i < rings[level] && j + 1 < n)
					g_array_append_vals (t, two, 6);
			}
	}
	self->n_grid[level] = (gint) t->len;
	self->vaos[level] = rlLoadVertexArray ();
	rlEnableVertexArray (self->vaos[level]);
	self->grids[level] = rlLoadVertexBuffer (v->data, (gint) (v->len * sizeof (gfloat)), FALSE);
	rlSetVertexAttribute (0, 2, RL_FLOAT, FALSE, 0, 0);
	rlEnableVertexAttribute (0);
	self->corners_of[level] = rlLoadVertexBufferElement (t->data, (gint) (t->len * sizeof (guint16)), FALSE);
	rlDisableVertexArray ();
}

/* What it had in a window that was closed went with that.  The names are
 * forgotten, for in the next window they are others'. */
static void
forget (LrgSurfaceDropsRenderer *self)
{
	GrlShader ** const shaders[] = { &self->drop, &self->plain, &self->sun, &self->film, &self->depth };
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (shaders); i++)
	{
		if (*shaders[i] == NULL)
			continue;
		/* so it frees its memory, and no program */
		((Shader *) grl_shader_get_handle (*shaders[i]))->id = 0;
		g_clear_object (shaders[i]);
	}
	memset (self->vaos, 0, sizeof self->vaos);
	memset (self->grids, 0, sizeof self->grids);
	memset (self->corners_of, 0, sizeof self->corners_of);
	self->film_vao = self->film_vbo = self->instances = self->table = 0;
	self->scene.fbo = self->scene.color = self->scene.depth = 0;
	self->scene.w = self->scene.h = 0;
}

static gboolean
ensure (LrgSurfaceDropsRenderer *self)
{
	const gconstpointer now = _lrg_gpu_window_context ();
	guint               i;

	if (now == NULL)
		return FALSE;
	if (self->tried && self->context != now)
		lrg_surface_drops_renderer_release_gpu (self);
	if (self->tried)
		return self->ok;
	self->context = now;
	self->tried = TRUE;
	self->drop = make_shader (drop_vs, drop_fs, self->quality);
	self->plain = self->quality == 1 ? make_shader (drop_vs, drop_fs, 0) : NULL;
	self->sun = make_shader (sun_vs, sun_fs, self->quality);
	self->film = make_shader (film_vs, film_fs, self->quality);
	{
		g_autofree gchar *fs = g_strconcat (LRG_GLSL_HEADER, depth_fs, NULL);

		self->depth = grl_shader_new_from_memory (drop_vs, fs, NULL);
	}
	self->ok = self->depth != NULL && self->drop != NULL && (self->plain != NULL || self->quality != 1) && self->sun != NULL && self->film != NULL;
	if (!self->ok)
	{
		g_warning ("LrgSurfaceDropsRenderer: a shader did not compile");
		return FALSE;
	}
	for (i = 0; i <= LEVELS; i++)
		make_grid (self, i);
	self->film_vao = rlLoadVertexArray ();
	self->table = make_table ();
	return TRUE;
}

static void
set_floats (guint         program,
            const gchar  *name,
            const gfloat *v,
            gint          kind)
{
	const gint at = rlGetLocationUniform (program, name);

	if (at >= 0)
		rlSetUniform (at, v, kind, 1);
}

static void
set_int (guint        program,
         const gchar *name,
         gint         value)
{
	const gint at = rlGetLocationUniform (program, name);

	if (at >= 0)
		rlSetUniform (at, &value, RL_SHADER_UNIFORM_INT, 1);
}

static void
set_texture (guint        program,
             const gchar *name,
             guint        texture,
             gint         unit)
{
	rlActiveTextureSlot (unit);
	rlEnableTexture (texture);
	set_int (program, name, unit);
	rlActiveTextureSlot (0);
}

/* raylib draws what it has gathered when the blending changes, and leaves no
 * program bound. */
static void
blend (guint program,
       gint  source,
       gint  target)
{
	rlSetBlendFactors (source, target, GL_ADD_);
	rlSetBlendMode (RL_BLEND_CUSTOM);
	rlEnableShader (program);
}

typedef struct
{
	LrgLightSet     *lights;
	const LrgLiquid *liquid;
	Matrix           view;
	Matrix           projection;
	gfloat           eye[3];
	gfloat           to_eye[3];
	gfloat           sun[3];
	gint             w;
	gint             h;
} Frame;

/* Lights and camera for one of the programs; the first texture unit left. */
static gint
bind (LrgSurfaceDropsRenderer *self,
      GrlShader               *shader,
      const Frame             *f)
{
	const guint   id = ((Shader *) grl_shader_get_handle (shader))->id;
	const gfloat  optics[4] = { MAX (f->liquid->refraction, 1.01f), 0.0f, 0.0f, self->smallest };
	const gfloat  high = 0.5f * (gfloat) f->h;
	const gfloat  reach = SUN_REACH;
	gfloat        deep[3];
	gfloat        origin[3];
	gdouble       o[3];
	guint         k;

	lrg_light_set_bind_shader (self->known, shader);
	lrg_light_set_get_origin (f->lights, &o[0], &o[1], &o[2]);
	for (k = 0; k < 3; k++)
	{
		origin[k] = (gfloat) o[k];
		deep[k] = powf (MAX (f->liquid->color[k], 0.0f), 2.2f);
	}
	rlEnableShader (id);
	rlSetUniformMatrix (rlGetLocationUniform (id, "view"), f->view);
	rlSetUniformMatrix (rlGetLocationUniform (id, "projection"), f->projection);
	set_floats (id, "eye", f->eye, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "toEye", f->to_eye, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "toSun", f->sun, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "lightOrigin", origin, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "optics", optics, RL_SHADER_UNIFORM_VEC4);
	set_floats (id, "absorb", f->liquid->absorption, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "deep", deep, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "stainAbsorb", self->stain_absorb, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "stainDeep", self->stain_deep, RL_SHADER_UNIFORM_VEC3);
	set_floats (id, "high", &high, RL_SHADER_UNIFORM_FLOAT);
	set_floats (id, "smallest", &self->smallest, RL_SHADER_UNIFORM_FLOAT);
	set_floats (id, "reach", &reach, RL_SHADER_UNIFORM_FLOAT);
	return lrg_light_set_get_next_unit_private (f->lights);
}

/* The drops for the card, by how large they are on the picture. */
static void
sort_drops (LrgSurfaceDropsRenderer *self,
            LrgSurfaceDrops         *drops,
            const Frame             *f)
{
	const gboolean flat = f->projection.m15 > 0.5f;
	guint          round;
	guint          i;
	guint          k;

	for (i = 0; i < LEVELS; i++)
		g_array_set_size (self->sorted[i], 0);
	for (round = 0; round < 2; round++)
	{
		guint                 n;
		const LrgSurfaceDrop *d = round == 0 ? _lrg_surface_drops_get_shapes (drops, &n) : lrg_surface_drops_get_falling (drops, &n);

		for (i = 0; i < n; i++, d++)
		{
			const gfloat *p = d->position;
			const gfloat  z = -(f->view.m2 * p[0] + f->view.m6 * p[1] + f->view.m10 * p[2] + f->view.m14);
			const gfloat  x = f->view.m0 * p[0] + f->view.m4 * p[1] + f->view.m8 * p[2] + f->view.m12;
			const gfloat  y = f->view.m1 * p[0] + f->view.m5 * p[1] + f->view.m9 * p[2] + f->view.m13;
			const gfloat  size = d->radius * d->stretch * 1.5f;
			const gfloat  far = flat ? 1.0f : MAX (z, 1e-3f);
			const gfloat  px = d->radius * f->projection.m5 * 0.5f * (gfloat) f->h / far;
			Instance      o;

			/* not on the picture, or too small for it */
			if (z < -size || px < 0.5f * self->smallest || fabsf (x) * f->projection.m0 > far + size * f->projection.m0 + fabsf (f->projection.m8) * far ||
			    fabsf (y) * f->projection.m5 > far + size * f->projection.m5 + fabsf (f->projection.m9) * far)
				continue;
			for (k = 0; k < 3; k++)
			{
				o.f[k] = p[k];
				o.f[4 + k] = d->normal[k];
				o.f[8 + k] = d->direction[k];
			}
			o.f[3] = d->radius;
			o.f[7] = d->height;
			o.f[11] = d->stretch;
			o.f[12] = round == 1 ? (gfloat) G_PI : d->angle * (gfloat) G_PI / 180.0f;
			o.f[13] = d->lean;
			o.f[14] = d->stain;
			o.f[15] = px;
			{
				/* across the normal, exactly: they come from two triangles */
				const gfloat s = o.f[8] * o.f[4] + o.f[9] * o.f[5] + o.f[10] * o.f[6];
				gfloat       l;

				for (k = 0; k < 3; k++)
					o.f[8 + k] -= s * o.f[4 + k];
				l = sqrtf (o.f[8] * o.f[8] + o.f[9] * o.f[9] + o.f[10] * o.f[10]);
				if (l < 1e-4f)
				{
					const gboolean up = fabsf (o.f[5]) > 0.9f;

					o.f[8] = up ? 0.0f : o.f[6];
					o.f[9] = up ? o.f[6] : 0.0f;
					o.f[10] = up ? -o.f[5] : -o.f[4];
					l = MAX (sqrtf (o.f[8] * o.f[8] + o.f[9] * o.f[9] + o.f[10] * o.f[10]), 1e-6f);
				}
				for (k = 0; k < 3; k++)
					o.f[8 + k] /= l;
			}
			g_array_append_val (self->sorted[px < 3.0f ? 0 : px < 12.0f ? 1 : 2], o);
		}
	}
}

static guint
send_drops (LrgSurfaceDropsRenderer *self)
{
	const guint n = self->sorted[0]->len + self->sorted[1]->len + self->sorted[2]->len;
	guint       from = 0;
	guint       i;

	if (n > self->room)
	{
		if (self->instances != 0)
			rlUnloadVertexBuffer (self->instances);
		self->room = n + n / 2 + 64;
		self->instances = rlLoadVertexBuffer (NULL, (gint) (self->room * sizeof (Instance)), TRUE);
	}
	for (i = 0; i < LEVELS; i++)
	{
		const guint m = self->sorted[i]->len;

		self->n_drawn[i] = m;
		if (m > 0)
			rlUpdateVertexBuffer (self->instances, self->sorted[i]->data, (gint) (m * sizeof (Instance)), (gint) (from * sizeof (Instance)));
		from += m;
	}
	rlDisableVertexBuffer ();
	return n;
}

/* Draws the grid @level for @n drops from the one numbered @from on. */
static void
draw_grid (LrgSurfaceDropsRenderer *self,
           guint                    level,
           guint                    from,
           guint                    n)
{
	guint k;

	if (n == 0)
		return;
	rlEnableVertexArray (self->vaos[level]);
	rlEnableVertexBuffer (self->instances);
	for (k = 0; k < 4; k++)
	{
		rlSetVertexAttribute (1 + k, 4, RL_FLOAT, FALSE, sizeof (Instance), (gint) (from * sizeof (Instance) + k * 16));
		rlEnableVertexAttribute (1 + k);
		rlSetVertexAttributeDivisor (1 + k, 1);
	}
	rlDrawVertexArrayElementsInstanced (0, self->n_grid[level], NULL, (gint) n);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
}

static void
draw_film (LrgSurfaceDropsRenderer *self,
           const Frame             *f)
{
	const guint  id = ((Shader *) grl_shader_get_handle (self->film))->id;
	const guint  n = self->film_n;
	const gint   size = (gint) (self->corners->len * sizeof (FilmVertex));
	guint        k;

	if (n == 0)
		return;
	rlEnableVertexArray (self->film_vao);
	if (n > self->film_room)
	{
		if (self->film_vbo != 0)
			rlUnloadVertexBuffer (self->film_vbo);
		self->film_room = n + n / 2;
		self->film_vbo = rlLoadVertexBuffer (NULL, (gint) (self->film_room * sizeof (FilmVertex)), TRUE);
		for (k = 0; k < 3; k++)
		{
			rlSetVertexAttribute (k, 4, RL_FLOAT, FALSE, sizeof (FilmVertex), (gint) k * 16);
			rlEnableVertexAttribute (k);
		}
	}
	if (size > 0)
		rlUpdateVertexBuffer (self->film_vbo, self->corners->data, size, 0);
	(void) bind (self, self->film, f);
	blend (id, GL_ZERO_, GL_SRC_COLOR_);
	rlEnableVertexArray (self->film_vao);
	set_int (id, "adding", 0);
	rlDrawVertexArray (0, (gint) n);
	blend (id, GL_ONE_, GL_ONE_);
	rlEnableVertexArray (self->film_vao);
	set_int (id, "adding", 1);
	rlDrawVertexArray (0, (gint) n);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
}

/* The film changes slowly: while the thing stands still a new one every few pictures
 * does, the fewer the smaller it is there. */
static void
gather_film (LrgSurfaceDropsRenderer *self,
             LrgSurfaceDrops         *drops,
             const Frame             *f)
{
	const guint32 serial = _lrg_surface_drops_get_serial (drops);
	SurfacePoints points;
	guint         every = 1;

	_lrg_surface_drops_get_points (drops, &points);
	g_array_set_size (self->corners, 0);
	if (self->film_of == drops && self->film_pose == points.pose && self->film_serial == serial)
		return;
	if (self->film_of == drops && self->film_pose == points.pose && self->quality < LRG_SURFACE_DROPS_QUALITY_FULL)
	{
		gfloat lo[3];
		gfloat hi[3];
		gfloat d2 = 0.0f;
		gfloat px;
		guint  k;

		_lrg_surface_drops_get_extent (drops, lo, hi);
		for (k = 0; k < 3; k++)
		{
			const gfloat d = MAX (MAX (lo[k] - f->eye[k], f->eye[k] - hi[k]), 0.0f);

			d2 += d * d;
		}
		/* five millimetres of it, in pixels */
		px = 0.005f * f->projection.m5 * 0.5f * (gfloat) f->h / (f->projection.m15 > 0.5f ? 1.0f : MAX (sqrtf (d2), 0.01f));
		every = px > 8.0f ? 2 : px > 3.0f ? 4 : 12;
	}
	if (++self->film_age < every)
		return;
	(void) _lrg_surface_drops_collect_film (drops, self->corners);
	self->film_n = self->corners->len;
	g_set_weak_pointer (&self->film_of, drops);
	self->film_pose = points.pose;
	self->film_serial = serial;
	self->film_age = 0;
}

static void
draw_lenses (LrgSurfaceDropsRenderer *self,
             const Frame             *f,
             gboolean                 only_depth,
             gboolean                 see)
{
	GrlShader  *shader = only_depth ? self->depth : see || self->quality == 0 ? self->drop : self->plain;
	const guint id = ((Shader *) grl_shader_get_handle (shader))->id;
	const gint  unit = only_depth ? 0 : bind (self, shader, f);
	guint       from = 0;
	guint       i;

	if (only_depth)
	{
		rlEnableShader (id);
		rlSetUniformMatrix (rlGetLocationUniform (id, "view"), f->view);
		rlSetUniformMatrix (rlGetLocationUniform (id, "projection"), f->projection);
		set_floats (id, "smallest", &self->smallest, RL_SHADER_UNIFORM_FLOAT);
	}
	else
	{
		/* nothing is looked up in them at the lowest quality, but a sampler has to
		 * have something */
		set_texture (id, "sceneTex", see ? self->scene.color : self->table, unit);
		set_texture (id, "sceneDepth", see ? self->scene.depth : self->table, unit + 1);
	}
	rlEnableDepthMask ();
	for (i = 0; i < LEVELS; i++)
	{
		draw_grid (self, i, from, self->n_drawn[i]);
		from += self->n_drawn[i];
	}
	for (i = 0; i < 2 && !only_depth; i++)
	{
		rlActiveTextureSlot (unit + (gint) i);
		rlDisableTexture ();
	}
	rlActiveTextureSlot (0);
}

static void
find_frame (Frame                   *f,
            LrgSurfaceDrops         *drops,
            LrgLightSet             *lights)
{
	Matrix back;
	guint  k;

	memset (f, 0, sizeof *f);
	f->lights = lights;
	f->liquid = lrg_surface_drops_get_liquid (drops);
	f->view = rlGetMatrixModelview ();
	f->projection = rlGetMatrixProjection ();
	f->w = rlGetFramebufferWidth ();
	f->h = rlGetFramebufferHeight ();
	/* a camera turns and moves: turned back it is easily undone */
	back = f->view;
	f->eye[0] = -(back.m0 * back.m12 + back.m1 * back.m13 + back.m2 * back.m14);
	f->eye[1] = -(back.m4 * back.m12 + back.m5 * back.m13 + back.m6 * back.m14);
	f->eye[2] = -(back.m8 * back.m12 + back.m9 * back.m13 + back.m10 * back.m14);
	f->to_eye[0] = back.m2;
	f->to_eye[1] = back.m6;
	f->to_eye[2] = back.m10;
	f->sun[1] = -1.0f;
	(void) lrg_light_set_get_directional (lights, f->sun, NULL);
	for (k = 0; k < 3; k++)
		f->sun[k] = -f->sun[k];
}

guint
lrg_surface_drops_renderer_draw (LrgSurfaceDropsRenderer *self,
                                 LrgSurfaceDrops         *drops,
                                 LrgLightSet             *lights)
{
	Frame    f;
	gboolean see;
	guint    source;
	guint    n;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self), 0);
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (drops), 0);
	g_return_val_if_fail (LRG_IS_LIGHT_SET (lights), 0);
	memset (self->n_drawn, 0, sizeof self->n_drawn);
	if (!ensure (self))
		return 0;
	rlDrawRenderBatchActive ();
	find_frame (&f, drops, lights);
	self->known = lights;
	if (f.w <= 0 || f.h <= 0)
		return 0;
	sort_drops (self, drops, &f);
	gather_film (self, drops, &f);
	n = send_drops (self);
	if (n == 0 && self->film_n == 0)
		return 0;
	/* what is a few pixels wide mirrors, and nobody sees through it */
	see = self->quality > 1 || (self->quality == 1 && self->n_drawn[1] + self->n_drawn[2] > 0);
	source = rlGetActiveFramebuffer ();
	rlEnableColorBlend ();
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	draw_film (self, &f);
	if (n > 0)
	{
		const guint id = ((Shader *) grl_shader_get_handle (self->sun))->id;
		gfloat      sun[3];

		if (see && lrg_light_set_get_directional (lights, sun, NULL))
		{
			const gint unit = bind (self, self->sun, &f);

			set_texture (id, "sunTable", self->table, unit);
			blend (id, GL_ZERO_, GL_SRC_COLOR_);
			/* under those of a few pixels nobody sees it */
			draw_grid (self, LEVELS, self->quality > 1 ? 0 : self->n_drawn[0], self->quality > 1 ? n : n - self->n_drawn[0]);
			rlActiveTextureSlot (unit);
			rlDisableTexture ();
			rlActiveTextureSlot (0);
		}
		if (!see)
		{
			blend (((Shader *) grl_shader_get_handle (self->quality == 0 ? self->drop : self->plain))->id, GL_ONE_, GL_LESS_SRC_ALPHA_);
			draw_lenses (self, &f, FALSE, FALSE);
		}
		else if (_lrg_scene_copy_take (&self->scene, source, f.w, f.h))
		{
			rlEnableFramebuffer (source);
			rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
			rlSetBlendFactors (GL_SRC_ALPHA_, GL_LESS_SRC_ALPHA_, GL_ADD_);
			rlSetBlendMode (RL_BLEND_CUSTOM);
			draw_lenses (self, &f, FALSE, TRUE);
		}
		else
			n = 0;
		rlEnableFramebuffer (source);
		rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
	}
	rlDisableShader ();
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	self->last_w = f.w;
	self->last_h = f.h;
	return n;
}

/* The depth of what was drawn last, with the same camera. */
void
_lrg_surface_drops_renderer_draw_depth (LrgSurfaceDropsRenderer *self,
                                        LrgSurfaceDrops         *drops,
                                        LrgLightSet             *lights)
{
	Frame f;

	if (!self->ok || self->n_drawn[0] + self->n_drawn[1] + self->n_drawn[2] == 0)
		return;
	find_frame (&f, drops, lights);
	if (f.w != self->last_w || f.h != self->last_h)
		return;
	rlDrawRenderBatchActive ();
	self->known = lights;
	rlColorMask (FALSE, FALSE, FALSE, FALSE);
	rlEnableDepthTest ();
	rlDisableBackfaceCulling ();
	draw_lenses (self, &f, TRUE, FALSE);
	rlEnableBackfaceCulling ();
	rlColorMask (TRUE, TRUE, TRUE, TRUE);
	rlDisableShader ();
}

/* ==========================================================================
 * Object
 * ========================================================================== */

void
lrg_surface_drops_renderer_release_gpu (LrgSurfaceDropsRenderer *self)
{
	guint i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self));
	if (!self->tried)
		return;
	if (self->context != _lrg_gpu_window_context ())
		forget (self);
	g_clear_object (&self->drop);
	g_clear_object (&self->plain);
	g_clear_object (&self->sun);
	g_clear_object (&self->film);
	g_clear_object (&self->depth);
	for (i = 0; i <= LEVELS; i++)
	{
		if (self->vaos[i] != 0)
			rlUnloadVertexArray (self->vaos[i]);
		if (self->grids[i] != 0)
			rlUnloadVertexBuffer (self->grids[i]);
		if (self->corners_of[i] != 0)
			rlUnloadVertexBuffer (self->corners_of[i]);
		self->vaos[i] = self->grids[i] = self->corners_of[i] = 0;
	}
	if (self->film_vao != 0)
		rlUnloadVertexArray (self->film_vao);
	if (self->film_vbo != 0)
		rlUnloadVertexBuffer (self->film_vbo);
	if (self->instances != 0)
		rlUnloadVertexBuffer (self->instances);
	if (self->table != 0)
		rlUnloadTexture (self->table);
	_lrg_scene_copy_free (&self->scene);
	self->film_vao = self->film_vbo = self->instances = self->table = 0;
	self->room = self->film_room = self->film_n = 0;
	g_clear_weak_pointer (&self->film_of);
	self->tried = self->ok = FALSE;
	memset (self->n_drawn, 0, sizeof self->n_drawn);
}

static void
lrg_surface_drops_renderer_finalize (GObject *object)
{
	LrgSurfaceDropsRenderer *self = LRG_SURFACE_DROPS_RENDERER (object);
	guint                    i;

	lrg_surface_drops_renderer_release_gpu (self);
	g_clear_weak_pointer (&self->film_of);
	for (i = 0; i < LEVELS; i++)
		g_array_unref (self->sorted[i]);
	g_array_unref (self->corners);
	G_OBJECT_CLASS (lrg_surface_drops_renderer_parent_class)->finalize (object);
}

static void
lrg_surface_drops_renderer_class_init (LrgSurfaceDropsRendererClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_surface_drops_renderer_finalize;
}

static void
lrg_surface_drops_renderer_init (LrgSurfaceDropsRenderer *self)
{
	guint i;

	self->smallest = 2.0f;
	self->quality = LRG_SURFACE_DROPS_QUALITY_HIGH;
	for (i = 0; i < LEVELS; i++)
		self->sorted[i] = g_array_new (FALSE, FALSE, sizeof (Instance));
	self->corners = g_array_new (FALSE, FALSE, sizeof (FilmVertex));
	lrg_surface_drops_renderer_set_stain (self, NULL);
}

LrgSurfaceDropsRenderer *
lrg_surface_drops_renderer_new (void)
{
	return g_object_new (LRG_TYPE_SURFACE_DROPS_RENDERER, NULL);
}

void
lrg_surface_drops_renderer_set_smallest (LrgSurfaceDropsRenderer *self,
                                         gfloat                   pixels)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self));
	self->smallest = isfinite (pixels) ? CLAMP (pixels, 0.1f, 1000.0f) : 2.0f;
}

void
lrg_surface_drops_renderer_set_quality (LrgSurfaceDropsRenderer *self,
                                        LrgSurfaceDropsQuality   quality)
{
	g_return_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self));
	quality = CLAMP (quality, LRG_SURFACE_DROPS_QUALITY_LOW, LRG_SURFACE_DROPS_QUALITY_FULL);
	if (self->quality == (guint) quality)
		return;
	/* its programs are others */
	if (self->tried)
		lrg_surface_drops_renderer_release_gpu (self);
	self->quality = quality;
}

LrgSurfaceDropsQuality
lrg_surface_drops_renderer_get_quality (LrgSurfaceDropsRenderer *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self), LRG_SURFACE_DROPS_QUALITY_HIGH);
	return (LrgSurfaceDropsQuality) self->quality;
}

GType
lrg_surface_drops_quality_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SURFACE_DROPS_QUALITY_LOW, "LRG_SURFACE_DROPS_QUALITY_LOW", "low" },
			{ LRG_SURFACE_DROPS_QUALITY_HIGH, "LRG_SURFACE_DROPS_QUALITY_HIGH", "high" },
			{ LRG_SURFACE_DROPS_QUALITY_FULL, "LRG_SURFACE_DROPS_QUALITY_FULL", "full" },
			{ 0, NULL, NULL }
		};
		const GType t = g_enum_register_static ("LrgSurfaceDropsQuality", values);

		g_once_init_leave (&type, t);
	}
	return type;
}

void
lrg_surface_drops_renderer_set_stain (LrgSurfaceDropsRenderer *self,
                                      const LrgLiquidMatter   *matter)
{
	LrgLiquidMatter *mud = matter == NULL ? lrg_liquid_matter_new_preset ("mud") : NULL;
	guint            k;

	g_return_if_fail (LRG_IS_SURFACE_DROPS_RENDERER (self));
	if (matter == NULL)
		matter = mud;
	for (k = 0; k < 3; k++)
	{
		self->stain_absorb[k] = matter->absorption[k];
		self->stain_deep[k] = powf (MAX (matter->color[k], 0.0f), 2.2f);
	}
	if (mud != NULL)
		lrg_liquid_matter_free (mud);
}
