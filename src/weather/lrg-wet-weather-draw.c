/* lrg-wet-weather-draw.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The GPU side of #LrgWetWeather.
 *
 * Maps: a picture of noise made once on the CPU (where the ground is low),
 * the rings of falling drops drawn anew every frame into a small tile that
 * repeats, and the depth of the scene seen along the falling rain, which
 * says what stands under a roof.
 *
 * Rain: every drop and every splash is a quad whose place follows from its
 * number and the time alone, worked out in the vertex shader; nothing is
 * simulated, stored or uploaded.  A drop that would be under a roof is
 * thrown away there, a splash takes its height from the same map.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "weather/lrg-wet-weather-private.h"
#include "graphics/lrg-light-set-private.h"
#include "graphics/lrg-glsl-private.h"
#include "core/lrg-math3d.h"

#define NOISE_SIZE  (256)
#define RIPPLE_SIZE (256)
/* metres one tile of rings covers */
#define RIPPLE_TILE (1.6f)
/* how far above and below the camera the cover map sees */
#define COVER_REACH (60.0f)

#define GL_TEXTURE_2D_NAME (0x0DE1)

typedef void (*BindTextureFn) (guint target, guint texture);
typedef void (*GenerateMipmapFn) (guint target);

struct _LrgWetDraw
{
	LrgWetWeather  *weather;         /* ref: of this frame */
	LrgWetSurface   surface;
	gboolean        on;

	guint           noise;
	guint           ripple;
	guint           ripple_fbo;
	Shader          ripple_shader;
	gdouble         ripple_time;     /* the moment in the tile */

	guint           cover;           /* depth texture */
	guint           cover_color;
	guint           cover_fbo;
	guint           cover_size;
	guint           cover_age;       /* frames since it was drawn */
	gboolean        cover_ready;
	gfloat          cover_eye[3];
	gfloat          cover_fall[3];
	gfloat          cover_area;

	Shader          rain_shader;
	LrgLightSetSampleLocations lamps;
	gboolean        tried;
	guint           vao;
};

/* ==========================================================================
 * Shaders
 * ========================================================================== */

static const gchar wet_screen_vs[] =
	LRG_GLSL_HEADER
	"out vec2 uv;\n"
	"void main() {\n"
	"    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
	"    uv = p;\n"
	"    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

/* The slope of a water surface under rain, over a tile that repeats: rings
 * that widen and fade, one drop at a time in every cell of three grids. */
static const gchar wet_ripple_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"out vec4 finalColor;\n"
	"uniform vec2 weather;\n"      /* seconds, rain */
	"vec3 hash(vec3 p) {\n"
	"    vec3 q = fract(p * vec3(0.1031, 0.1030, 0.0973));\n"
	"    q += dot(q, q.yxz + 33.33);\n"
	"    return fract((q.xxy + q.yzz) * q.zyx);\n"
	"}\n"
	"void main() {\n"
	"    vec2 slope = vec2(0.0);\n"
	"    for (int layer = 0; layer < 3; layer++) {\n"
	"        float grid = 7.0 + 2.0 * float(layer);\n"
	"        vec2 g = uv * grid;\n"
	"        vec2 id = floor(g);\n"
	"        for (int y = -1; y <= 1; y++)\n"
	"        for (int x = -1; x <= 1; x++) {\n"
	"            vec2 c = id + vec2(float(x), float(y));\n"
	"            vec2 w = mod(c, grid);\n"
	"            vec3 h = hash(vec3(w, float(layer) * 7.0 + 1.0));\n"
	"            float turn = weather.x * (1.1 + 0.5 * h.z) + h.x * 9.0;\n"
	/* somewhere else in the cell every time */
	"            vec3 k = hash(vec3(w, floor(turn) + 11.0 * float(layer)));\n"
	"            if (k.z > weather.y) continue;\n"
	"            float age = fract(turn);\n"
	"            vec2 d = g - c - 0.2 - 0.6 * k.xy;\n"
	"            float l = max(length(d), 1e-4);\n"
	"            float q = (l - age * 0.95) * 34.0;\n"
	"            float ring = sin(q) * exp(-0.045 * q * q) * (1.0 - age) * (1.0 - age);\n"
	"            slope += d / l * ring * (1.0 - smoothstep(0.8, 1.2, l));\n"
	"        }\n"
	"    }\n"
	"    finalColor = vec4(slope * 0.42, 0.0, 1.0);\n"
	"}\n";

/*
 * Drops: gl_VertexID / 6 numbers them; the first @counts.x are streaks, the
 * rest splashes.  Everything repeats in a box that goes with the eye.
 */
static const gchar wet_rain_vs[] =
	LRG_GLSL_HEADER
	"uniform mat4 viewProj;\n"
	"uniform vec4 eye;\n"          /* and pixels per unit at distance 1 */
	"uniform vec4 fall;\n"         /* direction, speed */
	"uniform vec4 box;\n"          /* side, height, width of a drop, exposure time */
	"uniform vec2 counts;\n"       /* streaks, seconds */
	"uniform vec3 sky;\n"
	"uniform int coverOn;\n"
	"uniform sampler2D cover;\n"
	"uniform mat4 coverMatrix;\n"
	"uniform float coverRange;\n"
	LRG_LIGHT_SAMPLE_GLSL
	"out vec2 at;\n"
	"out vec4 tint;\n"
	"out vec4 seed;\n"             /* age, kind, random */
	"vec3 hash(vec3 p) {\n"
	"    vec3 q = fract(p * vec3(0.1031, 0.1030, 0.0973));\n"
	"    q += dot(q, q.yxz + 33.33);\n"
	"    return fract((q.xxy + q.yzz) * q.zyx);\n"
	"}\n"
	/* a drop scatters some of a lamp's light; before the lamp it is bright, but
	 * no lamp itself */
	"vec3 lamps(vec3 p) {\n"
	"    vec3 l = pow(max(lrg_light_sample(p), vec3(0.0)), vec3(2.2));\n"
	"    return l * (1.2 / (1.0 + 0.8 * max(l.r, max(l.g, l.b))));\n"
	"}\n"
	/* how far below the first thing in the way @p is, along the rain */
	"float below(vec3 p) {\n"
	"    if (coverOn == 0) return -1000.0;\n"
	"    vec3 s = (coverMatrix * vec4(p, 1.0)).xyz * 0.5 + 0.5;\n"
	"    if (s.x < 0.0 || s.y < 0.0 || s.x > 1.0 || s.y > 1.0) return -1000.0;\n"
	"    return (s.z - textureLod(cover, s.xy, 0.0).r) * coverRange;\n"
	"}\n"
	"void main() {\n"
	"    int which = gl_VertexID / 6;\n"
	"    int c = gl_VertexID - which * 6;\n"
	"    vec2 corner = c == 0 ? vec2(-1.0, 0.0) : c == 1 || c == 3 ? vec2(1.0, 0.0) : c == 2 || c == 4 ? vec2(1.0, 1.0) : vec2(-1.0, 1.0);\n"
	"    if (c == 3) corner = vec2(-1.0, 0.0);\n"
	"    if (c == 1) corner = vec2(1.0, 0.0);\n"
	"    vec2 id = vec2(float(which - (which / 311) * 311), float(which / 311));\n"
	"    vec3 h = hash(vec3(id, 1.0));\n"
	"    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);\n"
	"    at = corner;\n"
	"    tint = vec4(0.0);\n"
	"    seed = vec4(0.0);\n"
	"    if (float(which) < counts.x) {\n"
	"        float turn = h.y + counts.y * fall.w * (0.85 + 0.3 * h.z) / box.y;\n"
	"        vec3 k = hash(vec3(id, 5.0 + mod(floor(turn), 1024.0)));\n"
	/* more of them near the eye, where they show */
	"        vec2 way = k.xy - 0.5;\n"
	"        vec3 p;\n"
	"        p.xz = way * box.x;\n"
	"        p.xz = eye.xz + mod(p.xz - eye.xz + 0.5 * box.x, box.x) - 0.5 * box.x;\n"
	"        float down = fract(turn) * box.y;\n"
	"        float top = eye.y + 0.5 * box.y;\n"
	"        p.y = top - down;\n"
	"        p.xz += fall.xz / max(-fall.y, 0.1) * (down - 0.5 * box.y);\n"
	"        if (below(p) > 0.0) return;\n"
	"        vec3 tail = p - fall.xyz * (fall.w * (0.85 + 0.3 * h.z) * box.w);\n"
	"        vec3 q = mix(p, tail, corner.y);\n"
	"        vec3 to = q - eye.xyz;\n"
	"        float dist = length(to);\n"
	"        if (dist < 0.25) return;\n"
	"        float width = box.z * (0.7 + 0.8 * h.x);\n"
	"        float px = width * eye.w / dist;\n"
	/* never thinner than a pixel, but then as faint as it is thin */
	"        float grown = max(px, 1.15);\n"
	"        vec3 side = normalize(cross(to, fall.xyz));\n"
	"        q += side * (corner.x * 0.5 * width * grown / px);\n"
	"        gl_Position = viewProj * vec4(q, 1.0);\n"
	"        float far = (1.0 - smoothstep(0.3 * box.x, 0.5 * box.x, length(p.xz - eye.xz)));\n"
	"        tint = vec4(sky + lamps(p), 0.62 * min(px / grown * 2.6, 1.0) * far);\n"
	"        seed = vec4(0.0, 0.0, 0.0, 0.0);\n"
	"        return;\n"
	"    }\n"
	"    float turn = h.x + counts.y * 3.2;\n"
	"    vec3 k = hash(vec3(id, 9.0 + mod(floor(turn), 1024.0)));\n"
	"    float age = fract(turn);\n"
	"    float reach = min(0.8 * box.x, 26.0);\n"
	"    vec3 p;\n"
	"    p.xz = eye.xz + (mod((k.xy - 0.5) * reach - eye.xz + 0.5 * reach, reach) - 0.5 * reach);\n"
	"    p.y = eye.y + 20.0;\n"
	"    if (coverOn == 0) return;\n"
	"    float gap = below(p);\n"
	"    if (gap < -900.0) return;\n"
	"    p -= fall.xyz * gap;\n"
	"    if (p.y > eye.y + 6.0) return;\n"
	"    vec3 to = p - eye.xyz;\n"
	"    float dist = length(to);\n"
	"    float size = 0.030 + 0.045 * k.z * k.z;\n"
	"    if (dist < 0.3 || size * eye.w / dist < 2.0) return;\n"
	"    vec3 side = normalize(cross(to, vec3(0.0, 1.0, 0.0)));\n"
	"    vec3 rise = normalize(cross(side, to));\n"
	"    p += side * (corner.x * size) + rise * ((corner.y * 2.0 - 0.35) * size);\n"
	"    gl_Position = viewProj * vec4(p, 1.0);\n"
	"    tint = vec4(sky + lamps(p), 0.75 * (1.0 - smoothstep(0.35 * reach, 0.5 * reach, length(p.xz - eye.xz))));\n"
	"    seed = vec4(age, 1.0, k.x, size * eye.w / dist);\n"
	"}\n";

static const gchar wet_rain_fs[] =
	LRG_GLSL_HEADER
	"in vec2 at;\n"
	"in vec4 tint;\n"
	"in vec4 seed;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    float a;\n"
	"    if (seed.y < 0.5) {\n"
	/* round across, thinning out toward both ends */
	"        a = (1.0 - at.x * at.x) * smoothstep(0.0, 0.12, at.y) * (1.0 - smoothstep(0.35, 1.0, at.y));\n"
	"    } else {\n"
	/* a crown: a few droplets thrown up, and the foot of it */
	"        vec2 p = vec2(at.x, at.y * 2.0 - 0.35);\n"
	"        float t = seed.x;\n"
	"        float soft = 1.6 / seed.w;\n"
	"        a = 0.0;\n"
	"        for (int i = 0; i < 5; i++) {\n"
	"            vec3 r = fract(seed.z * vec3(17.31, 43.17, 91.7) + float(i) * vec3(0.618, 0.377, 0.271));\n"
	"            vec2 v = vec2((r.x * 2.0 - 1.0) * 1.1, 1.6 + 2.8 * r.y);\n"
	"            vec2 q = vec2(v.x * (0.06 + t), v.y * t - 4.2 * t * t);\n"
	/* a droplet is drawn out along its way */
	"            vec2 w = normalize(vec2(v.x, v.y - 8.4 * t));\n"
	"            vec2 d = p - q;\n"
	"            d = vec2(dot(d, w) * 0.6, dot(d, vec2(-w.y, w.x)));\n"
	"            float s = (0.012 + 0.022 * r.z * r.z) * seed.w;\n"
	/* in pixels: smaller than one it gets fainter, not wider */
	"            float shown = max(s, 0.6);\n"
	"            a = max(a, (1.0 - smoothstep(shown * 0.6, shown + 0.7, length(d) * seed.w)) * min(1.0, s / 0.6));\n"
	"        }\n"
	/* the sheet that stands up for a moment */
	"        float w = 0.12 + 0.5 * t;\n"
	"        float edge = (0.42 * sin(3.14159 * min(t * 2.2, 1.0))) * (0.7 + 0.3 * cos(at.x * 19.0 + seed.z * 40.0));\n"
	"        float sheet = (1.0 - smoothstep(w * 0.75, w, abs(p.x))) * (1.0 - smoothstep(edge - 0.12 - soft, edge, p.y)) * smoothstep(-0.1, 0.0, p.y);\n"
	"        a = max(a, 0.13 * sheet * (1.0 - t) * step(0.01, edge));\n"
	"        a *= (1.0 - t * t);\n"
	"    }\n"
	"    if (a * tint.a <= 0.002) discard;\n"
	"    finalColor = vec4(pow(max(tint.rgb, vec3(0.0)), vec3(1.0 / 2.2)), a * tint.a);\n"
	"}\n";

/* ==========================================================================
 * Lifecycle
 * ========================================================================== */

LrgWetDraw *
_lrg_wet_draw_new (void)
{
	return g_new0 (LrgWetDraw, 1);
}

static void
free_cover (LrgWetDraw *self)
{
	if (self->cover_fbo != 0)
		rlUnloadFramebuffer (self->cover_fbo);
	if (self->cover_color != 0)
		rlUnloadTexture (self->cover_color);
	/* rlUnloadFramebuffer() takes its depth attachment with it */
	self->cover = self->cover_color = self->cover_fbo = self->cover_size = 0;
	self->cover_ready = FALSE;
}

void
_lrg_wet_draw_free (LrgWetDraw *self,
                    gboolean    gl)
{
	if (gl && IsWindowReady ())
	{
		free_cover (self);
		if (self->noise != 0)
			rlUnloadTexture (self->noise);
		if (self->ripple_fbo != 0)
			rlUnloadFramebuffer (self->ripple_fbo);
		if (self->ripple != 0)
			rlUnloadTexture (self->ripple);
		if (self->ripple_shader.id != 0)
			UnloadShader (self->ripple_shader);
		if (self->rain_shader.id != 0)
			UnloadShader (self->rain_shader);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
	}
	g_clear_object (&self->weather);
	g_free (self);
}

/* ==========================================================================
 * Maps
 * ========================================================================== */

static gfloat
lattice (gint  x,
         gint  y,
         gint  period,
         guint seed)
{
	guint32 n;

	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	n = (guint32) x * 374761393u + (guint32) y * 668265263u + seed * 2147483647u;
	n = (n ^ (n >> 13)) * 1274126177u;
	n ^= n >> 16;
	return (gfloat) (n & 0xffffffu) / 16777215.0f;
}

/* Value noise that repeats after 1, five octaves from @period on. */
static gfloat
repeating (gfloat x,
           gfloat y,
           gint   period,
           guint  seed)
{
	gfloat sum = 0.0f, weight = 0.5f;
	guint  o;

	for (o = 0; o < 5; o++, period *= 2, weight *= 0.5f)
	{
		gfloat fx = x * (gfloat) period, fy = y * (gfloat) period;
		gint   ix = (gint) floorf (fx), iy = (gint) floorf (fy);
		gfloat a, b;

		fx -= (gfloat) ix;
		fy -= (gfloat) iy;
		fx = fx * fx * (3.0f - 2.0f * fx);
		fy = fy * fy * (3.0f - 2.0f * fy);
		a = lattice (ix, iy, period, seed + o) * (1.0f - fx) + lattice (ix + 1, iy, period, seed + o) * fx;
		b = lattice (ix, iy + 1, period, seed + o) * (1.0f - fx) + lattice (ix + 1, iy + 1, period, seed + o) * fx;
		sum += weight * (a * (1.0f - fy) + b * fy);
	}
	return sum;
}

static gint
compare_floats (gconstpointer a,
                gconstpointer b)
{
	gfloat x = *(const gfloat *) a, y = *(const gfloat *) b;

	return x < y ? -1 : x > y ? 1 : 0;
}

/* Red: the height of the ground, as the share of it that lies lower, so a
 * puddle level of a half covers half of it.  Green: finer patches. */
static guint
make_noise (void)
{
	const gsize        n = NOISE_SIZE * NOISE_SIZE;
	g_autofree gfloat *ground = g_new (gfloat, n);
	g_autofree gfloat *sorted = NULL;
	g_autofree guint8 *px = g_new0 (guint8, n * 4);
	guint              id;
	gint               x, y;
	gsize              i;

	for (y = 0; y < NOISE_SIZE; y++)
		for (x = 0; x < NOISE_SIZE; x++)
			ground[y * NOISE_SIZE + x] = repeating ((gfloat) x / NOISE_SIZE, (gfloat) y / NOISE_SIZE, 4, 3);
	sorted = g_memdup2 (ground, n * sizeof (gfloat));
	qsort (sorted, n, sizeof (gfloat), compare_floats);
	for (i = 0; i < n; i++)
	{
		gsize  lo = 0, hi = n;
		gfloat fine = repeating ((gfloat) (i % NOISE_SIZE) / NOISE_SIZE, (gfloat) (i / NOISE_SIZE) / NOISE_SIZE, 8, 41);

		while (lo < hi)
		{
			gsize mid = (lo + hi) / 2;

			if (sorted[mid] < ground[i])
				lo = mid + 1;
			else
				hi = mid;
		}
		px[i * 4] = (guint8) (lo * 255 / n);
		px[i * 4 + 1] = (guint8) CLAMP ((fine - 0.2f) * 1.6f * 255.0f, 0.0f, 255.0f);
		px[i * 4 + 3] = 255;
	}
	id = rlLoadTexture (px, NOISE_SIZE, NOISE_SIZE, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
	if (id != 0)
	{
		gint levels = 1;

		rlGenTextureMipmaps (id, NOISE_SIZE, NOISE_SIZE, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, &levels);
		rlTextureParameters (id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_MIP_LINEAR);
		rlTextureParameters (id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_REPEAT);
		rlTextureParameters (id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_REPEAT);
	}
	return id;
}

static gboolean
shader_ok (Shader *shader)
{
	if (shader->id != 0 && shader->id != rlGetShaderIdDefault ())
		return TRUE;
	memset (shader, 0, sizeof *shader);
	return FALSE;
}

static void
ensure (LrgWetDraw *self)
{
	if (self->tried)
		return;
	self->tried = TRUE;
	self->noise = make_noise ();
	self->ripple_shader = lrg_glsl_load_shader (wet_screen_vs, wet_ripple_fs);
	if (shader_ok (&self->ripple_shader))
	{
		self->ripple_fbo = rlLoadFramebuffer ();
		self->ripple = rlLoadTexture (NULL, RIPPLE_SIZE, RIPPLE_SIZE, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
		rlFramebufferAttach (self->ripple_fbo, self->ripple, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
		if (!rlFramebufferComplete (self->ripple_fbo))
		{
			rlUnloadFramebuffer (self->ripple_fbo);
			rlUnloadTexture (self->ripple);
			self->ripple_fbo = self->ripple = 0;
		}
		else
		{
			rlTextureParameters (self->ripple, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_MIP_LINEAR);
			rlTextureParameters (self->ripple, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
			rlTextureParameters (self->ripple, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_REPEAT);
			rlTextureParameters (self->ripple, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_REPEAT);
		}
		self->ripple_time = -1.0;
	}
	self->rain_shader = lrg_glsl_load_shader (wet_rain_vs, wet_rain_fs);
	if (shader_ok (&self->rain_shader))
		lrg_light_set_sample_locations (self->rain_shader, &self->lamps);
	self->vao = rlLoadVertexArray ();
}

/* seconds as a float that keeps its fractions */
static gfloat
short_time (LrgWetWeather *weather)
{
	return (gfloat) fmod (lrg_wet_weather_get_time (weather), 3600.0);
}

static void
draw_ripples (LrgWetDraw *self)
{
	static BindTextureFn    bind_texture = NULL;
	static GenerateMipmapFn generate_mipmap = NULL;
	gfloat                  weather[2];

	if (bind_texture == NULL)
	{
		bind_texture = (BindTextureFn) rlGetProcAddress ("glBindTexture");
		generate_mipmap = (GenerateMipmapFn) rlGetProcAddress ("glGenerateMipmap");
	}
	if (self->ripple == 0 || self->ripple_time == lrg_wet_weather_get_time (self->weather) || bind_texture == NULL ||
	    generate_mipmap == NULL)
		return;
	self->ripple_time = lrg_wet_weather_get_time (self->weather);
	weather[0] = short_time (self->weather);
	weather[1] = 0.15f + 0.85f * _lrg_wet_weather_get (self->weather, LRG_WET_RAIN);
	rlEnableFramebuffer (self->ripple_fbo);
	rlViewport (0, 0, RIPPLE_SIZE, RIPPLE_SIZE);
	rlDisableColorBlend ();
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	rlEnableShader (self->ripple_shader.id);
	rlSetUniform (rlGetLocationUniform (self->ripple_shader.id, "weather"), weather, RL_SHADER_UNIFORM_VEC2, 1);
	rlEnableVertexArray (self->vao);
	rlDrawVertexArray (0, 3);
	rlDisableVertexArray ();
	rlDisableShader ();
	rlActiveTextureSlot (0);
	bind_texture (GL_TEXTURE_2D_NAME, self->ripple);
	generate_mipmap (GL_TEXTURE_2D_NAME);
	bind_texture (GL_TEXTURE_2D_NAME, 0);
	rlEnableColorBlend ();
	rlEnableDepthTest ();
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
	rlDisableFramebuffer ();
}

void
_lrg_wet_draw_begin (LrgWetDraw    *self,
                     LrgWetWeather *weather,
                     guint          allowed)
{
	LrgWetSurface *s = &self->surface;
	gfloat         rain;

	g_set_object (&self->weather, weather);
	self->on = FALSE;
	s->parts = 0;
	if (weather == NULL)
		return;
	/* before the first drop falls, or the game would stop for a moment then */
	ensure (self);
	rain = _lrg_wet_weather_get (weather, LRG_WET_RAIN);
	s->state[0] = _lrg_wet_weather_get (weather, LRG_WET_WETNESS);
	s->state[1] = _lrg_wet_weather_get (weather, LRG_WET_PUDDLES);
	s->state[2] = rain;
	s->state[3] = short_time (weather);
	if (rain <= 0.0f && s->state[0] <= 0.0f && s->state[1] <= 0.0f)
		return;
	self->on = TRUE;
	s->scale[0] = 1.0f / _lrg_wet_weather_get (weather, LRG_WET_PUDDLE_SIZE);
	s->scale[1] = 1.0f / RIPPLE_TILE;
	lrg_wet_weather_get_direction (weather, s->fall);
	s->noise_texture = self->noise;
	if ((allowed & LRG_WET_SURFACES) == 0 || self->noise == 0)
		return;
	s->parts = LRG_WET_SURFACES;
	/* beads stay for a while after the rain */
	if ((allowed & LRG_WET_BEADS) != 0 && s->state[0] > 0.2f)
		s->parts |= LRG_WET_BEADS;
	if ((allowed & LRG_WET_RIPPLES) != 0 && rain > 0.0f && s->state[1] > 0.0f && self->ripple != 0)
	{
		draw_ripples (self);
		s->ripple_texture = self->ripple;
		s->parts |= LRG_WET_RIPPLES;
	}
}

static gboolean
ensure_cover (LrgWetDraw *self,
              guint       size)
{
	if (self->cover_size == size)
		return self->cover != 0;
	free_cover (self);
	self->cover_size = size;
	self->cover_fbo = rlLoadFramebuffer ();
	self->cover_color = rlLoadTexture (NULL, (gint) size, (gint) size, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
	self->cover = rlLoadTextureDepth ((gint) size, (gint) size, FALSE);
	rlTextureParameters (self->cover, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (self->cover, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (self->cover, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (self->cover, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (self->cover_fbo, self->cover_color, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	rlFramebufferAttach (self->cover_fbo, self->cover, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
	if (rlFramebufferComplete (self->cover_fbo))
	{
		rlDisableFramebuffer ();
		return TRUE;
	}
	rlDisableFramebuffer ();
	free_cover (self);
	self->cover_size = size;
	return FALSE;
}

gboolean
_lrg_wet_draw_cover_begin (LrgWetDraw   *self,
                           const gfloat *eye,
                           guint         resolution,
                           guint         interval,
                           gfloat       *out_view,
                           gfloat       *out_proj)
{
	LrgWetSurface *s = &self->surface;
	gfloat         area, texel, at[3], from[3], to[3], way = 0.0f, turned = 0.0f;
	const gfloat   up[3] = { 0.0f, 0.0f, 1.0f };
	guint          k;

	if (!self->on)
		return FALSE;
	if (resolution < 16 || !ensure_cover (self, resolution))
	{
		/* one drawn before says nothing about this frame */
		self->cover_ready = FALSE;
		return FALSE;
	}
	area = _lrg_wet_weather_get (self->weather, LRG_WET_AREA) * 1.5f;
	for (k = 0; k < 3; k++)
	{
		way = MAX (way, fabsf (eye[k] - self->cover_eye[k]));
		turned = MAX (turned, fabsf (s->fall[k] - self->cover_fall[k]));
	}
	s->cover_texture = self->cover;
	s->scale[2] = 2.0f * COVER_REACH;
	s->scale[3] = 1.0f / (gfloat) resolution;
	self->cover_age++;
	if (self->cover_ready && self->cover_age < MAX (interval, 1) && way < area * 0.15f && turned < 0.02f &&
	    area == self->cover_area)
	{
		s->parts |= s->parts != 0 ? LRG_WET_COVER : 0;
		return FALSE;
	}
	self->cover_age = 0;
	self->cover_area = area;
	memcpy (self->cover_eye, eye, sizeof self->cover_eye);
	memcpy (self->cover_fall, s->fall, sizeof self->cover_fall);

	/* whole texels, or the edges of roofs would crawl along with the eye */
	texel = area / (gfloat) resolution;
	at[0] = floorf (eye[0] / texel) * texel;
	at[1] = floorf (eye[1]);
	at[2] = floorf (eye[2] / texel) * texel;
	for (k = 0; k < 3; k++)
	{
		from[k] = at[k] - s->fall[k] * COVER_REACH;
		to[k] = at[k];
	}
	lrg_math3d_look_at (from, to, up, out_view);
	lrg_math3d_ortho (-0.5f * area, 0.5f * area, -0.5f * area, 0.5f * area, 0.0f, 2.0f * COVER_REACH, out_proj);
	lrg_math3d_multiply (out_proj, out_view, s->cover_matrix);

	rlDrawRenderBatchActive ();
	rlEnableFramebuffer (self->cover_fbo);
	rlViewport (0, 0, (gint) resolution, (gint) resolution);
	rlEnableDepthTest ();
	rlEnableDepthMask ();
	rlClearScreenBuffers ();
	return TRUE;
}

void
_lrg_wet_draw_cover_end (LrgWetDraw *self)
{
	rlDrawRenderBatchActive ();
	rlDisableFramebuffer ();
	self->cover_ready = TRUE;
	if (self->surface.parts != 0)
		self->surface.parts |= LRG_WET_COVER;
}

const LrgWetSurface *
_lrg_wet_draw_get_surface (LrgWetDraw *self)
{
	return self->on && self->surface.parts != 0 ? &self->surface : NULL;
}

/* ==========================================================================
 * Rain
 * ========================================================================== */

static Matrix
matrix (const gfloat *m)
{
	Matrix out;

	out.m0 = m[0];   out.m1 = m[1];   out.m2 = m[2];   out.m3 = m[3];
	out.m4 = m[4];   out.m5 = m[5];   out.m6 = m[6];   out.m7 = m[7];
	out.m8 = m[8];   out.m9 = m[9];   out.m10 = m[10]; out.m11 = m[11];
	out.m12 = m[12]; out.m13 = m[13]; out.m14 = m[14]; out.m15 = m[15];
	return out;
}

void
_lrg_wet_draw_rain (LrgWetDraw   *self,
                    const gfloat *view,
                    const gfloat *proj,
                    const gfloat *eye,
                    gint          height,
                    gfloat        share,
                    const gfloat *light,
                    LrgLightSet  *lights)
{
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	const guint  id = self->rain_shader.id;
	gfloat       m[16], v[4], rain;
	gint         streaks, splashes, unit = 0, on;

	if (!self->on || id == 0 || self->vao == 0)
		return;
	rain = _lrg_wet_weather_get (self->weather, LRG_WET_RAIN) * share;
	streaks = (gint) (_lrg_wet_weather_get (self->weather, LRG_WET_DROPS) * rain);
	splashes = self->cover_ready ? (gint) (_lrg_wet_weather_get (self->weather, LRG_WET_SPLASHES) * rain) : 0;
	if (streaks + splashes <= 0)
		return;
	rlDrawRenderBatchActive ();
	rlEnableShader (id);
	lrg_light_set_upload_sample (lights, self->rain_shader, &self->lamps);
	/* the sky is counted by itself, and the sun hardly shows in the rain */
	rlEnableShader (id);
	rlSetUniform (self->lamps.ambient, none, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniform (self->lamps.sun_color, none, RL_SHADER_UNIFORM_VEC3, 1);

#define LOC(name) rlGetLocationUniform (id, name)
	lrg_math3d_multiply (proj, view, m);
	rlSetUniformMatrix (LOC ("viewProj"), matrix (m));
	memcpy (v, eye, 3 * sizeof (gfloat));
	v[3] = proj[5] * 0.5f * (gfloat) height;
	rlSetUniform (LOC ("eye"), v, RL_SHADER_UNIFORM_VEC4, 1);
	memcpy (v, self->surface.fall, 3 * sizeof (gfloat));
	v[3] = _lrg_wet_weather_get (self->weather, LRG_WET_DROP_SPEED);
	rlSetUniform (LOC ("fall"), v, RL_SHADER_UNIFORM_VEC4, 1);
	v[0] = _lrg_wet_weather_get (self->weather, LRG_WET_AREA);
	v[1] = MIN (v[0] * 0.5f, 30.0f);
	v[2] = _lrg_wet_weather_get (self->weather, LRG_WET_DROP_WIDTH);
	v[3] = _lrg_wet_weather_get (self->weather, LRG_WET_EXPOSURE_TIME);
	rlSetUniform (LOC ("box"), v, RL_SHADER_UNIFORM_VEC4, 1);
	v[0] = (gfloat) streaks;
	v[1] = short_time (self->weather);
	rlSetUniform (LOC ("counts"), v, RL_SHADER_UNIFORM_VEC2, 1);
	rlSetUniform (LOC ("sky"), light, RL_SHADER_UNIFORM_VEC3, 1);
	on = self->cover_ready ? 1 : 0;
	rlSetUniform (LOC ("coverOn"), &on, RL_SHADER_UNIFORM_INT, 1);
	rlSetUniform (LOC ("cover"), &unit, RL_SHADER_UNIFORM_INT, 1);
	if (on)
	{
		rlSetUniformMatrix (LOC ("coverMatrix"), matrix (self->surface.cover_matrix));
		rlSetUniform (LOC ("coverRange"), &self->surface.scale[2], RL_SHADER_UNIFORM_FLOAT, 1);
	}
#undef LOC
	rlActiveTextureSlot (0);
	rlEnableTexture (on ? self->cover : rlGetTextureIdDefault ());
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlEnableVertexArray (self->vao);
	rlDrawVertexArray (0, (streaks + splashes) * 6);
	rlDisableVertexArray ();
	rlDisableTexture ();
	rlDisableShader ();
	rlEnableBackfaceCulling ();
}

/* ==========================================================================
 * The hook of the lit shader
 * ========================================================================== */

typedef struct
{
	gint on;
	gint noise;
	gint ripple;
	gint cover;
	gint state;
	gint scale;
	gint matrix;
	gint fall;
} Locations;

static const Locations *
locations (guint shader_id)
{
	static GHashTable *cache = NULL;
	Locations         *l;
	gint               on = rlGetLocationUniform (shader_id, "lrgWetOn");

	if (cache == NULL)
		cache = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	l = g_hash_table_lookup (cache, GUINT_TO_POINTER (shader_id));
	/* a program id may be reused by another program */
	if (l != NULL && l->on == on && l->noise == rlGetLocationUniform (shader_id, "lrgWetNoise"))
		return l;
	l = g_new0 (Locations, 1);
	l->on = on;
	l->noise = rlGetLocationUniform (shader_id, "lrgWetNoise");
	l->ripple = rlGetLocationUniform (shader_id, "lrgWetRipple");
	l->cover = rlGetLocationUniform (shader_id, "lrgWetCover");
	l->state = rlGetLocationUniform (shader_id, "lrgWetState");
	l->scale = rlGetLocationUniform (shader_id, "lrgWetScale");
	l->matrix = rlGetLocationUniform (shader_id, "lrgWetCoverMatrix");
	l->fall = rlGetLocationUniform (shader_id, "lrgWetFall");
	g_hash_table_replace (cache, GUINT_TO_POINTER (shader_id), l);
	return l;
}

/* A sampler on the next hook unit; FALSE (and unit 0) without one. */
static gboolean
sampler (gint   loc,
         guint  texture,
         gint  *next)
{
	gint unit = 0;

	if (loc < 0)
		return FALSE;
	if (texture != 0 && lrg_light_set_hook_unit_usable (*next))
	{
		unit = (*next)++;
		rlActiveTextureSlot (unit);
		rlEnableTexture (texture);
		rlActiveTextureSlot (0);
	}
	rlSetUniform (loc, &unit, RL_SHADER_UNIFORM_INT, 1);
	return unit != 0;
}

void
_lrg_wet_surface_bind (const LrgWetSurface *surface,
                       guint                shader_id,
                       gint                *texture_unit)
{
	const Locations *l = locations (shader_id);
	gint             parts = surface != NULL ? (gint) surface->parts : 0;

	if (l->on < 0)
		return;
	rlEnableShader (shader_id);
	if (!sampler (l->noise, parts != 0 ? surface->noise_texture : 0, texture_unit))
		parts = 0;
	if (!sampler (l->ripple, (parts & LRG_WET_RIPPLES) ? surface->ripple_texture : 0, texture_unit))
		parts &= ~LRG_WET_RIPPLES;
	if (!sampler (l->cover, (parts & LRG_WET_COVER) ? surface->cover_texture : 0, texture_unit))
		parts &= ~LRG_WET_COVER;
	rlSetUniform (l->on, &parts, RL_SHADER_UNIFORM_INT, 1);
	if (parts == 0)
		return;
	rlSetUniform (l->state, surface->state, RL_SHADER_UNIFORM_VEC4, 1);
	rlSetUniform (l->scale, surface->scale, RL_SHADER_UNIFORM_VEC4, 1);
	rlSetUniform (l->fall, surface->fall, RL_SHADER_UNIFORM_VEC3, 1);
	if (parts & LRG_WET_COVER)
		rlSetUniformMatrix (l->matrix, matrix (surface->cover_matrix));
}
