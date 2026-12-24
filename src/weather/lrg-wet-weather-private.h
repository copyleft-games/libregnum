/* lrg-wet-weather-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drawing an #LrgWetWeather: the maps it needs, what the lit shader does
 * with them (LRG_WET_GLSL), and the rain itself.  #LrgWorld3DRenderer owns
 * one LrgWetDraw and calls, in this order:
 *
 *   _lrg_wet_draw_begin()       the ripples of this moment
 *   _lrg_wet_draw_cover_*()     what stands above what, seen along the rain
 *   (the colour passes, whose light set got _lrg_wet_draw_get_surface())
 *   _lrg_wet_draw_rain()        drops and splashes
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include <glib-object.h>
#include "lrg-wet-weather.h"
#include "../graphics/lrg-light-set.h"

G_BEGIN_DECLS

typedef enum
{
	LRG_WET_RAIN,
	LRG_WET_WETNESS,
	LRG_WET_PUDDLES,
	LRG_WET_WIND_X,
	LRG_WET_WIND_Z,
	LRG_WET_DROP_SPEED,
	LRG_WET_DROP_WIDTH,
	LRG_WET_EXPOSURE_TIME,
	LRG_WET_DROPS,
	LRG_WET_AREA,
	LRG_WET_SPLASHES,
	LRG_WET_PUDDLE_SIZE,
	LRG_WET_SOAK_TIME,
	LRG_WET_FILL_TIME,
	LRG_WET_DRY_TIME,
	LRG_WET_N_VALUES
} LrgWetValue;

G_GNUC_INTERNAL
gfloat _lrg_wet_weather_get (LrgWetWeather *self,
                             LrgWetValue    which);

/* bits of `lrgWetOn` */
#define LRG_WET_SURFACES (1)
#define LRG_WET_RIPPLES  (2)
#define LRG_WET_COVER    (4)
#define LRG_WET_BEADS    (8)

/* What the lit shader reads.  Textures of 0 switch their part off. */
typedef struct
{
	guint  noise_texture;
	guint  ripple_texture;
	guint  cover_texture;
	guint  parts;              /* LRG_WET_* bits */
	gfloat state[4];           /* wetness, puddles, rain, seconds */
	gfloat scale[4];           /* 1 / puddle size, 1 / ripple tile, depth of the cover map, 1 / its texels */
	gfloat cover_matrix[16];   /* world -> clip space of the cover map, column-major */
	gfloat fall[3];            /* the way the rain falls */
} LrgWetSurface;

/*
 * LRG_WET_GLSL, after LRG_SCREEN_GLSL of the lit library:
 *
 * lrgWetTake = the material's (porosity, puddles, rain drops, 1 when any of
 * them is there);
 * lrgWetLocal = world -> the thing drawn, for the drops that ride on it.
 *
 * - vec2 lrg_wet_open (p): how much of the rain that falls now reaches @p,
 *   and how wet its place has got (things that pass over it do not keep it
 *   dry: only cover a man's height above counts);
 * - void lrg_wet_surface (p, ng, height, s, coat): a surface in the rain.
 *   Water in the pores swallows light and fills the roughness (after
 *   Lagarde, "Water drop 3b"); puddles stand where the ground is low, flat
 *   and rippled; drops sit and run on @coat, the normal of the varnish.
 */
#define LRG_WET_GLSL \
	"uniform int lrgWetOn;\n" \
	"uniform sampler2D lrgWetNoise;\n" \
	"uniform sampler2D lrgWetRipple;\n" \
	"uniform sampler2D lrgWetCover;\n" \
	"uniform vec4 lrgWetState;\n" \
	"uniform vec4 lrgWetScale;\n" \
	"uniform mat4 lrgWetCoverMatrix;\n" \
	"uniform vec3 lrgWetFall;\n" \
	"uniform vec4 lrgWetTake;\n" \
	"uniform mat4 lrgWetLocal;\n" \
	/* for a program that does not want the drops */ \
	"bool gLrgWetPlain = false;\n" \
	"vec3 lrg_wet_hash(vec2 p) {\n" \
	"    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));\n" \
	"    q += dot(q, q.yxz + 33.33);\n" \
	"    return fract((q.xxy + q.yzz) * q.zyx);\n" \
	"}\n" \
	"vec2 lrg_wet_open(vec3 p) {\n" \
	"    if ((lrgWetOn & 4) == 0) return vec2(1.0);\n" \
	"    vec4 c = lrgWetCoverMatrix * vec4(p, 1.0);\n" \
	"    vec3 s = c.xyz * 0.5 + 0.5;\n" \
	"    if (s.x < 0.01 || s.y < 0.01 || s.x > 0.99 || s.y > 0.99 || s.z <= 0.0 || s.z >= 1.0) return vec2(1.0);\n" \
	"    vec2 at = s.xy / lrgWetScale.w - 0.5;\n" \
	"    vec2 f = fract(at);\n" \
	"    at = (floor(at) + 0.5) * lrgWetScale.w;\n" \
	"    vec4 gap = vec4(textureLod(lrgWetCover, at, 0.0).r, textureLod(lrgWetCover, at + vec2(lrgWetScale.w, 0.0), 0.0).r,\n" \
	"                    textureLod(lrgWetCover, at + vec2(0.0, lrgWetScale.w), 0.0).r, textureLod(lrgWetCover, at + vec2(lrgWetScale.w), 0.0).r);\n" \
	"    gap = (s.z - gap) * lrgWetScale.z;\n" \
	"    vec4 w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);\n" \
	"    return vec2(1.0 - dot(w, smoothstep(0.05, 0.16, gap)), 1.0 - dot(w, smoothstep(1.7, 2.2, gap)));\n" \
	"}\n" \
	/* a bead: @d from its middle in radii -> slope of its surface */ \
	"vec3 lrg_wet_bead(vec2 d) {\n" \
	"    float l = dot(d, d);\n" \
	"    if (l >= 1.0) return vec3(0.0);\n" \
	"    return vec3(d * (0.75 / sqrt(1.12 - l)), 1.0);\n" \
	"}\n" \
	"vec3 lrg_wet_resting(vec2 uv, float cell, float share, float t) {\n" \
	"    vec2 g = uv / cell;\n" \
	"    vec2 id = floor(g);\n" \
	"    vec3 h = lrg_wet_hash(id + 17.0 * cell);\n" \
	"    if (h.z > share) return vec3(0.0);\n" \
	"    float age = fract(h.x * 7.3 + t * (0.03 + 0.04 * h.y));\n" \
	"    float r = (0.12 + 0.23 * h.y * h.y) * smoothstep(0.0, 0.03, age) * (1.0 - 0.35 * age);\n" \
	"    vec2 m = 0.5 + (fract(h.zx * vec2(9.1, 5.7)) - 0.5) * (0.96 - 2.0 * r);\n" \
	"    return lrg_wet_bead((g - id - m) / r);\n" \
	"}\n" \
	"vec3 lrg_wet_running(vec2 uv, float share, float t) {\n" \
	"    float col = floor(uv.x / 0.055);\n" \
	"    vec3 h = lrg_wet_hash(vec2(col, 3.0));\n" \
	"    float at = uv.y / 0.7 + h.x * 5.0;\n" \
	/* it hangs, then lets go */ \
	"    float go = t * (0.10 + 0.22 * h.y) + h.z;\n" \
	"    go += 0.11 * sin(6.2831853 * go) + 0.05 * sin(12.5663706 * go + 1.7);\n" \
	"    float row = floor(at + go);\n" \
	"    vec3 k = lrg_wet_hash(vec2(col, row));\n" \
	"    if (k.z > share) return vec3(0.0);\n" \
	"    float up = fract(at + go) * 0.7 - 0.08;\n" \
	"    float wave = 0.006 * sin(uv.y * 41.0 + 6.28 * h.z) + 0.004 * sin(uv.y * 97.0 + 6.28 * k.x);\n" \
	"    float x = uv.x - (col + 0.5 + 0.35 * (k.y - 0.5)) * 0.055 - wave;\n" \
	"    float r = 0.0042 + 0.0030 * k.x;\n" \
	"    vec3 head = lrg_wet_bead(vec2(x / r, up / (r * (up > 0.0 ? 1.9 : 1.1))));\n" \
	"    if (head.z > 0.0) return head;\n" \
	/* the way it came is wet for a while */ \
	"    float w = r * 0.55 * (1.0 - smoothstep(0.05, 0.40, up));\n" \
	"    if (up <= 0.0 || abs(x) >= w) return vec3(0.0);\n" \
	"    return vec3(x / w * 0.5, 0.0, 0.6);\n" \
	"}\n" \
	"float lrg_wet_beads(vec3 p, inout vec3 n, float rain) {\n" \
	"    vec3 q = (lrgWetLocal * vec4(p, 1.0)).xyz;\n" \
	"    vec3 m = normalize(mat3(lrgWetLocal) * n);\n" \
	"    vec3 pu = dFdx(q);\n" \
	"    vec3 pv = dFdy(q);\n" \
	"    float px = max(length(pu), length(pv));\n" \
	"    float near = 1.0 - smoothstep(0.0035, 0.010, px);\n" \
	"    if (near <= 0.0 || m.y < -0.3) return 0.0;\n" \
	"    vec3 U = abs(m.x) > abs(m.z) && m.y < 0.85 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);\n" \
	"    vec3 V = m.y < 0.85 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);\n" \
	"    vec2 uv = vec2(dot(q, U), dot(q, V));\n" \
	"    float t = lrgWetState.w;\n" \
	"    vec3 d = vec3(0.0);\n" \
	"    if (m.y < 0.85) d = lrg_wet_running(uv, 0.25 + 0.6 * rain, t);\n" \
	"    if (d.z <= 0.0) d = lrg_wet_resting(uv, 0.024, 0.45 + 0.40 * rain, t);\n" \
	"    if (d.z <= 0.0 && px < 0.0045) {\n" \
	"        d = lrg_wet_resting(uv + 3.7, 0.011, 0.45 + 0.35 * rain, t);\n" \
	"        near *= 1.0 - smoothstep(0.0025, 0.0045, px);\n" \
	"    }\n" \
	"    if (d.z <= 0.0) return 0.0;\n" \
	"    gLrgCrooked = true;\n" \
	"    vec3 slope = U * d.x + V * d.y;\n" \
	"    slope -= m * dot(slope, m);\n" \
	"    n = normalize(transpose(mat3(lrgWetLocal)) * (m + slope * near));\n" \
	"    return d.z * near;\n" \
	"}\n" \
	/* the normal of water the rain falls into */ \
	"vec3 lrg_wet_ripples(vec3 p, float open) {\n" \
	"    vec2 r = texture(lrgWetRipple, p.xz * lrgWetScale.y).rg\n" \
	"           + texture(lrgWetRipple, p.zx * (lrgWetScale.y * 0.73) + 0.41).gr;\n" \
	/* rings finer than a few pixels would only sparkle */ \
	"    vec2 wide = fwidth(p.xz);\n" \
	"    r *= open * (1.0 - smoothstep(0.025, 0.08, sqrt(wide.x * wide.y)));\n" \
	"    return normalize(vec3(-r.x, 1.0, -r.y));\n" \
	"}\n" \
	"void lrg_wet_surface(vec3 p, float height, inout LrgSurface s, inout vec3 coat) {\n" \
	"    vec2 open = lrg_wet_open(p + coat * 0.03);\n" \
	"    float up = coat.y;\n" \
	"    float soak = 0.0;\n" \
	"    if (lrgWetTake.x > 0.0) {\n" \
	/* patches where water stays or runs off */ \
	"        vec2 wall = abs(coat.x) > abs(coat.z) ? vec2(p.z, p.y * 0.35) : vec2(p.x, p.y * 0.35);\n" \
	"        vec4 grain = texture(lrgWetNoise, (up > 0.7 ? p.xz : wall) * 0.21);\n" \
	/* what looks into the rain gets it all, what looks away stays dry */ \
	"        float faces = smoothstep(-0.05, 0.35, -dot(coat, lrgWetFall));\n" \
	"        float wet = lrgWetState.x * open.y * faces;\n" \
	"        wet = clamp(wet * 1.5 - 0.5 * grain.g * (1.0 - 0.6 * lrgWetState.x), 0.0, 1.0);\n" \
	"        soak = wet * lrgWetTake.x;\n" \
	"        s.albedo.rgb *= mix(1.0, 0.42, soak * (1.0 - s.metallic));\n" \
	"        s.roughness = mix(s.roughness, min(s.roughness, 0.36 + 0.25 * grain.g), min(soak * 1.6, 1.0));\n" \
	"    }\n" \
	"    if (lrgWetTake.y > 0.0 && up > 0.9 && lrgWetState.y > 0.0) {\n" \
	"        vec2 at = p.xz * lrgWetScale.x * 0.25;\n" \
	"        float ground = 0.68 * texture(lrgWetNoise, at).r + 0.32 * texture(lrgWetNoise, at.yx * 2.63 + 0.37).r;\n" \
	"        float depth = lrgWetState.y * lrgWetTake.y * 0.92 - ground - 0.10 * (height - 0.5) + 0.05;\n" \
	"        depth *= smoothstep(0.0, 0.5, open.y);\n" \
	"        float pool = smoothstep(0.0, 0.035, depth);\n" \
	"        float damp = smoothstep(-0.14, 0.0, depth) * lrgWetTake.x;\n" \
	"        s.albedo.rgb *= mix(1.0, 0.62, damp * (1.0 - soak));\n" \
	"        s.roughness = mix(s.roughness, min(s.roughness, 0.3), damp);\n" \
	"        if (pool > 0.0) {\n" \
	"            vec3 flat_n = vec3(0.0, 1.0, 0.0);\n" \
	"            if ((lrgWetOn & 2) != 0) flat_n = lrg_wet_ripples(p, open.x);\n" \
	"            s.normal = normalize(mix(s.normal, flat_n, pool));\n" \
	"            coat = normalize(mix(coat, flat_n, pool));\n" \
	"            s.roughness = mix(s.roughness, 0.03, pool);\n" \
	"            s.metallic *= 1.0 - pool;\n" \
	"            s.occlusion = mix(s.occlusion, 1.0, pool);\n" \
	"            s.albedo.rgb *= mix(1.0, 0.75, pool * smoothstep(0.0, 0.3, depth));\n" \
	"        }\n" \
	"    }\n" \
	"    if ((lrgWetOn & 8) != 0 && lrgWetTake.z > 0.0 && !gLrgWetPlain) {\n" \
	"        float bead = lrg_wet_beads(p, coat, lrgWetState.z) * lrgWetTake.z * step(0.5, open.x);\n" \
	"        if (bead > 0.0) {\n" \
	"            s.normal = coat;\n" \
	"            s.roughness = mix(s.roughness, min(s.roughness, 0.04), bead);\n" \
	"        }\n" \
	"    }\n" \
	"}\n"

typedef struct _LrgWetDraw LrgWetDraw;

G_GNUC_INTERNAL
LrgWetDraw * _lrg_wet_draw_new (void);

/* @gl: the context lives. */
G_GNUC_INTERNAL
void _lrg_wet_draw_free (LrgWetDraw *self,
                         gboolean    gl);

/* What of @weather this frame draws: LRG_WET_* bits the quality allows.  Makes
 * the ripples of this moment.  Changes the bound framebuffer. */
G_GNUC_INTERNAL
void _lrg_wet_draw_begin (LrgWetDraw    *self,
                          LrgWetWeather *weather,
                          guint          allowed);

/* Whether the cover map is due: it is drawn every @interval frames and when
 * the camera has gone some way.  TRUE: the framebuffer is bound and cleared;
 * draw what stops rain with @out_view and @out_proj, then _cover_end(). */
G_GNUC_INTERNAL
gboolean _lrg_wet_draw_cover_begin (LrgWetDraw   *self,
                                    const gfloat *eye,
                                    guint         resolution,
                                    guint         interval,
                                    gfloat       *out_view,
                                    gfloat       *out_proj);
G_GNUC_INTERNAL
void _lrg_wet_draw_cover_end (LrgWetDraw *self);

/* For the lit shader; NULL when nothing is wet. */
G_GNUC_INTERNAL
const LrgWetSurface * _lrg_wet_draw_get_surface (LrgWetDraw *self);

/* Drops and splashes into the bound framebuffer, @share of them. @light: the
 * light of the sky on a drop, linear; @lights: whose lamps shine on them. */
G_GNUC_INTERNAL
void _lrg_wet_draw_rain (LrgWetDraw   *self,
                         const gfloat *view,
                         const gfloat *proj,
                         const gfloat *eye,
                         gint          height,
                         gfloat        share,
                         const gfloat *light,
                         LrgLightSet  *lights);

/*
 * lrg_light_set_set_wet_private:
 * Hands @wet (borrowed until replaced; NULL for dry) to the light set's
 * programs from the next lrg_light_set_apply() on.
 */
G_GNUC_INTERNAL
void lrg_light_set_set_wet_private (LrgLightSet         *self,
                                    const LrgWetSurface *wet);

/* The binder of the lit shader's hook, see lrg_ssao_bind_private(). */
G_GNUC_INTERNAL
void _lrg_wet_surface_bind (const LrgWetSurface *surface,
                            guint                shader_id,
                            gint                *texture_unit);

G_END_DECLS
