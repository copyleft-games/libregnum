/* lrg-air-smoke-draw.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drawing of LrgAirSmoke: rays through its box up to the surface behind, at
 * half the resolution, lit by the sun through the cascades of its shadows and
 * through the smoke itself, and by the sky from above; then blended over the
 * image with weights that keep to the edges of things.  Hot smoke glows.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-air-smoke-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-glsl-private.h"
#include "../lighting/lrg-environment.h"
#include "../lighting/lrg-shadow-renderer.h"
#include "../lighting/lrg-shadow-renderer-private.h"

#define DEPTH_UNIT 1
#define SMOKE_UNIT 2
#define TEXTURE_3D 0x806F
#define RGBA16F    0x881A
#define RGBA       0x1908
#define FLOAT      0x1406

typedef struct
{
	void (*GenTextures) (gint n, guint *ids);
	void (*DeleteTextures) (gint n, const guint *ids);
	void (*BindTexture) (guint target, guint id);
	void (*ActiveTexture) (guint unit);
	void (*TexParameteri) (guint target, guint name, gint value);
	void (*PixelStorei) (guint name, gint value);
	void (*TexImage3D) (guint target, gint level, gint internal, gint w, gint h, gint d, gint border, guint format, guint type,
	                    gconstpointer data);
} Gl;

typedef struct
{
	Gl                 gl;
	gboolean           ready;
	gboolean           broken;       /* the shaders do not compile here */
	Shader             march;
	Shader             blend;
	LrgShadowLocations shadow;
	guint              target;
	guint              fbo;
	gint               width;
	gint               height;
	guint              volume;       /* of the processor's picture */
	guint              version;
	guint              frame;
} Draw;

static const gchar *vertex_source =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"out vec2 fragUv;\n"
	"void main() {\n"
	"    fragUv = vertexPosition.xy;\n"
	"    gl_Position = vec4(vertexPosition.xy * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

#define COMMON \
	"uniform sampler2D depthMap;\n" \
	"uniform mat4 invViewProj;\n" \
	"uniform vec3 eye;\n" \
	"vec3 world(vec2 uv, float depth) {\n" \
	"    vec4 w = invViewProj * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n" \
	"    return w.xyz / w.w;\n" \
	"}\n" \
	LRG_GLSL_COARSE_DEPTH

static const gchar *march_head =
	LRG_GLSL_HEADER
	"in vec2 fragUv;\n"
	"out vec4 finalColor;\n"
	COMMON
	"uniform sampler3D smokeMap;\n"
	"uniform vec2 scatterSize;\n"
	"uniform vec3 boxMin;\n"
	"uniform vec3 boxSize;\n"
	"uniform vec3 sunDir;\n"
	"uniform vec3 sunColor;\n"
	"uniform vec3 ambient;\n"
	"uniform vec3 tint;\n"
	"uniform int steps;\n"
	"uniform float jitter;\n"
	"uniform float cell;\n"
	SMOKE_THREADS_GLSL;

/* The engine's lights leave the pi of a matt surface out: a cloud with the
 * same light gives pi times the phase function of it. */
static const gchar *march_body =
	"void main() {\n"
	"    vec3 end = world(fragUv, lrg_coarse_depth(depthMap, ivec2(gl_FragCoord.xy), ivec2(scatterSize)));\n"
	"    vec3 rd = end - eye;\n"
	"    float len = length(rd);\n"
	"    rd /= max(len, 1e-6);\n"
	"    vec3 inv = 1.0 / (rd + vec3(equal(rd, vec3(0.0))) * 1e-6);\n"
	"    vec3 a = (boxMin - eye) * inv;\n"
	"    vec3 b = (boxMin + boxSize - eye) * inv;\n"
	"    vec3 lo = min(a, b);\n"
	"    vec3 hi = max(a, b);\n"
	"    float from = max(max(lo.x, lo.y), max(lo.z, 0.0));\n"
	"    float to = min(min(hi.x, hi.y), min(hi.z, len));\n"
	"    finalColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
	"    if (to <= from) return;\n"
	"    float dt = max((to - from) / float(steps), 0.25 * cell);\n"
	"    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))) + jitter);\n"
	"    float c = dot(sunDir, rd);\n"
	"    float g = 0.6;\n"
	/* soot throws light forward, and what has met many grains comes from all
	 * sides */
	"    float ph = 0.25 * mix((1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5), 1.0, 0.5);\n"
	"    vec3 light = vec3(0.0);\n"
	"    float left = 1.0;\n"
	"    int threads = cut_threads(rd);\n"
	"    for (int i = 0; i < 160; i++) {\n"
	"        float t = from + (float(i) + noise) * dt;\n"
	"        if (t >= to || left < 0.004) break;\n"
	"        vec3 p = eye + rd * t;\n"
	"        vec3 uvw = (p - boxMin) / boxSize;\n"
	"        vec4 m = texture(smokeMap, uvw);\n"
	/* it ends softly at the sides of the box and at what stands in it */
	"        vec3 side = min(uvw, 1.0 - uvw) * boxSize;\n"
	"        float soft = clamp(min(side.x, min(side.y, side.z)) / (2.0 * cell), 0.0, 1.0) * clamp((len - t) / (1.5 * cell), 0.0, 1.0);\n"
	"        float sigma = m.r * soft;\n"
	"        if (threads > 0) sigma *= clear_thread(threads, rd, t, dt);\n"
	"        if (sigma < 1e-4) continue;\n"
	"        float st = exp(-sigma * dt);\n"
	"        float vis = m.b > 0.01 ? lrg_sun_shadow_f(p, vec3(0.0), 0) * m.b : 0.0;\n"
	"        vec3 l = tint * (sunColor * (ph * vis) + ambient * (0.35 + 0.65 * m.a));\n"
	/* a black body of m.g kelvin over 293, as far as eyes see it */
	"        float hot = clamp((m.g - 480.0) / 900.0, 0.0, 1.5);\n"
	"        l += vec3(4.0, 1.3, 0.25) * hot * hot * hot;\n"
	"        if (threads > 0) l *= shade_thread();\n"
	"        light += left * (1.0 - st) * l;\n"
	"        left *= st;\n"
	"    }\n"
	"    finalColor = vec4(light, left);\n"
	"}\n";

static const gchar *blend_source =
	LRG_GLSL_HEADER
	"in vec2 fragUv;\n"
	"out vec4 finalColor;\n"
	COMMON
	"uniform sampler2D scatterMap;\n"
	"uniform vec2 scatterSize;\n"
	"uniform int outputLinear;\n"
	"float dist(vec2 uv, float depth) { return length(world(uv, depth) - eye); }\n"
	"void main() {\n"
	"    ivec2 size = ivec2(scatterSize);\n"
	"    vec2 f = fragUv * scatterSize - 0.5;\n"
	"    vec2 b = floor(f);\n"
	"    vec4 near[16];\n"
	"    float there_is = 0.0;\n"
	"    for (int i = 0; i < 16; i++) {\n"
	"        near[i] = texelFetch(scatterMap, clamp(ivec2(b) + ivec2(i % 4 - 1, i / 4 - 1), ivec2(0), size - 1), 0);\n"
	"        there_is += near[i].r + near[i].g + near[i].b + 1.0 - near[i].a;\n"
	"    }\n"
	/* nothing in front of this one: how far all is need not be found out */
	"    if (there_is <= 0.0) discard;\n"
	"    float d0 = dist(fragUv, texture(depthMap, fragUv).r);\n"
	"    vec2 w = f - b;\n"
	"    vec4 sum = vec4(0.0);\n"
	"    float all = 0.0;\n"
	/* 4 x 4 about it take the grain of the steps away */
	"    for (int j = -1; j < 3; j++) {\n"
	"        for (int i = -1; i < 3; i++) {\n"
	"            ivec2 c = clamp(ivec2(b) + ivec2(i, j), ivec2(0), size - 1);\n"
	"            vec2 uv = (vec2(c) + 0.5) / scatterSize;\n"
	"            vec2 away = vec2(float(i), float(j)) - w;\n"
	"            float k = exp(-0.6 * dot(away, away)) / (1e-3 + abs(dist(uv, lrg_coarse_depth(depthMap, c, size)) - d0) / max(d0, 1e-3)) + 1e-5;\n"
	"            sum += near[(j + 1) * 4 + i + 1] * k;\n"
	"            all += k;\n"
	"        }\n"
	"    }\n"
	"    vec4 s = sum / all;\n"
	"    if (outputLinear == 0) {\n"
	/* an image for the screen: the colour of the smoke is what is encoded, and
	 * not its light times how much of it there is, or a breath of smoke would
	 * be brighter than a cloud */
	"        float there = 1.0 - s.a;\n"
	"        s.rgb = pow(max(s.rgb, vec3(0.0)) / max(there, 1e-4), vec3(1.0 / 2.2)) * there;\n"
	"    }\n"
	"    finalColor = vec4(max(s.rgb, vec3(0.0)), s.a);\n"
	"}\n";

static void
release (Draw *d)
{
	if (IsWindowReady ())
	{
		if (d->ready)
		{
			UnloadShader (d->march);
			UnloadShader (d->blend);
		}
		if (d->fbo != 0)
			rlUnloadFramebuffer (d->fbo);
		if (d->target != 0)
			rlUnloadTexture (d->target);
		if (d->volume != 0 && d->gl.DeleteTextures != NULL)
			d->gl.DeleteTextures (1, &d->volume);
	}
	else if (d->ready)
	{
		/* the card's side went with the window */
		MemFree (d->march.locs);
		MemFree (d->blend.locs);
	}
	g_free (d);
}

void
_lrg_air_smoke_draw_free (LrgAirSmoke *self)
{
	if (self->draw != NULL)
		release (self->draw);
	self->draw = NULL;
}

static gfloat
left_on_way (const LrgAirSmoke *self,
             const gfloat      *smoke,
             const gint        *c,
             const gfloat      *way)
{
	gfloat p[3] = { (gfloat) c[0] + 0.5f, (gfloat) c[1] + 0.5f, (gfloat) c[2] + 0.5f };
	gfloat sum = 0.0f;
	gfloat step = 1.0f;
	guint  j;
	guint  k;

	for (j = 0; j < 14; j++)
	{
		gint q[3];

		for (k = 0; k < 3; k++)
		{
			p[k] += way[k] * step;
			q[k] = (gint) floorf (p[k]);
			if (q[k] < 0 || q[k] >= self->n[k])
				return expf (-SMOKE_EXTINCT * self->h * sum);
		}
		sum += step * smoke[(gsize) q[0] + (gsize) self->n[0] * ((gsize) q[1] + (gsize) self->n[1] * (gsize) q[2])];
		step *= 1.15f;
	}
	return expf (-SMOKE_EXTINCT * self->h * sum);
}

gfloat *
_lrg_air_smoke_picture (LrgAirSmoke  *self,
                        const gfloat *to_sun)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat             *out = g_new0 (gfloat, 4u * self->total);
	g_autofree gfloat  *smoke = NULL;
	g_autofree gfloat  *all = NULL;
	gint                c[3];
	gsize               i;
	gboolean            any = FALSE;

	smoke = g_new (gfloat, self->total);
	if (self->backend == LRG_AIR_BACKEND_GPU)
	{
		all = g_new (gfloat, 5u * self->total);
		_lrg_air_smoke_gpu_read (self, TRUE, all);
	}
	for (i = 0; i < self->total; i++)
	{
		smoke[i] = all != NULL ? all[5u * i + 4u] : self->smoke[i];
		out[4u * i] = SMOKE_EXTINCT * smoke[i];
		out[4u * i + 1u] = all != NULL ? all[5u * i + 3u] : self->heat[i];
		out[4u * i + 2u] = out[4u * i + 3u] = 1.0f;
		any = any || out[4u * i] > 1e-3f;
	}
	if (!any)
		return out;
	for (i = 0, c[2] = 0; c[2] < self->n[2]; c[2]++)
		for (c[1] = 0; c[1] < self->n[1]; c[1]++)
			for (c[0] = 0; c[0] < self->n[0]; c[0]++, i++)
				if (out[4u * i] > 1e-3f)
				{
					out[4u * i + 2u] = left_on_way (self, smoke, c, to_sun);
					out[4u * i + 3u] = left_on_way (self, smoke, c, up);
				}
	return out;
}

static gboolean
prepare (Draw    *d,
         gint     width,
         gint     height,
         GError **error)
{
	if (d->broken)
	{
		/* nor will they in the next frame, and to try takes long */
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "The smoke shaders did not compile");
		return FALSE;
	}
	if (!d->ready)
	{
		g_autofree gchar *march = g_strconcat (march_head, LRG_SHADOW_GLSL, march_body, NULL);

		d->gl.GenTextures = (void (*) (gint, guint *)) rlGetProcAddress ("glGenTextures");
		d->gl.DeleteTextures = (void (*) (gint, const guint *)) rlGetProcAddress ("glDeleteTextures");
		d->gl.BindTexture = (void (*) (guint, guint)) rlGetProcAddress ("glBindTexture");
		d->gl.ActiveTexture = (void (*) (guint)) rlGetProcAddress ("glActiveTexture");
		d->gl.TexParameteri = (void (*) (guint, guint, gint)) rlGetProcAddress ("glTexParameteri");
		d->gl.PixelStorei = (void (*) (guint, gint)) rlGetProcAddress ("glPixelStorei");
		d->gl.TexImage3D = (void (*) (guint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer))
		                   rlGetProcAddress ("glTexImage3D");
		d->march = lrg_glsl_load_shader (vertex_source, march);
		d->blend = lrg_glsl_load_shader (vertex_source, blend_source);
		if (d->gl.TexImage3D == NULL || d->gl.BindTexture == NULL || d->march.id == 0 || d->march.id == rlGetShaderIdDefault ()
		    || d->blend.id == 0 || d->blend.id == rlGetShaderIdDefault ())
		{
			/* one of them may be there; raylib leaves its own alone */
			UnloadShader (d->march);
			UnloadShader (d->blend);
			d->broken = TRUE;
			g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "The smoke shaders did not compile");
			return FALSE;
		}
		lrg_shadow_locations (d->march, &d->shadow);
		d->ready = TRUE;
	}
	if (d->target != 0 && d->width == width && d->height == height)
		return TRUE;
	if (d->fbo != 0)
		rlUnloadFramebuffer (d->fbo);
	if (d->target != 0)
		rlUnloadTexture (d->target);
	d->target = rlLoadTexture (NULL, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
	d->fbo = rlLoadFramebuffer ();
	rlTextureParameters (d->target, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (d->target, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (d->target, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (d->target, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (d->fbo, d->target, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	d->width = width;
	d->height = height;
	return TRUE;
}

/* The picture in a texture, made anew when the smoke went on. */
static guint
make_volume (LrgAirSmoke  *self,
             Draw         *d,
             const gfloat *to_sun)
{
	g_autofree gfloat *picture = NULL;
	guint              id;

	if (self->backend == LRG_AIR_BACKEND_GPU)
		id = _lrg_air_smoke_gpu_texture (self, to_sun);
	else
	{
		if (d->volume == 0)
			d->gl.GenTextures (1, &d->volume);
		id = d->volume;
		if (d->version != self->version || self->version == 0)
		{
			picture = _lrg_air_smoke_picture (self, to_sun);
			d->gl.BindTexture (TEXTURE_3D, id);
			/* GL_UNPACK_ALIGNMENT, as raylib leaves it and counts on */
			d->gl.PixelStorei (0x0CF5, 1);
			d->gl.TexImage3D (TEXTURE_3D, 0, RGBA16F, self->n[0], self->n[1], self->n[2], 0, RGBA, FLOAT, picture);
			d->version = self->version;
		}
	}
	d->gl.BindTexture (TEXTURE_3D, id);
	d->gl.TexParameteri (TEXTURE_3D, 0x2801, 0x2601);     /* linear */
	d->gl.TexParameteri (TEXTURE_3D, 0x2800, 0x2601);
	d->gl.TexParameteri (TEXTURE_3D, 0x2802, 0x812F);     /* to the edge */
	d->gl.TexParameteri (TEXTURE_3D, 0x2803, 0x812F);
	d->gl.TexParameteri (TEXTURE_3D, 0x8072, 0x812F);
	d->gl.BindTexture (TEXTURE_3D, 0);
	return id;
}

static void
draw_quad (void)
{
	rlBegin (RL_QUADS);
	rlColor4ub (255, 255, 255, 255);
	rlVertex3f (0.0f, 0.0f, 0.0f);
	rlVertex3f (1.0f, 0.0f, 0.0f);
	rlVertex3f (1.0f, 1.0f, 0.0f);
	rlVertex3f (0.0f, 1.0f, 0.0f);
	rlEnd ();
	rlDrawRenderBatchActive ();
}

static void
set_vec (Shader        shader,
         const gchar  *name,
         const gfloat *v,
         gint          type)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), v, type);
}

static void
set_int (Shader       shader,
         const gchar *name,
         gint         v)
{
	SetShaderValue (shader, GetShaderLocation (shader, name), &v, SHADER_UNIFORM_INT);
}

gboolean
_lrg_air_smoke_find_part (const gfloat *vp,
                          const gfloat *lo,
                          const gfloat *hi,
                          gint          width,
                          gint          height,
                          gint          more,
                          gint         *part)
{
	gfloat low[2] = { 1e9f, 1e9f };
	gfloat high[2] = { -1e9f, -1e9f };
	gint   size[2] = { width, height };
	guint  i;
	guint  k;

	part[0] = part[1] = 0;
	part[2] = width;
	part[3] = height;
	for (i = 0; i < 8u; i++)
	{
		const gfloat x = i & 1u ? hi[0] : lo[0];
		const gfloat y = i & 2u ? hi[1] : lo[1];
		const gfloat z = i & 4u ? hi[2] : lo[2];
		const gfloat w = vp[3] * x + vp[7] * y + vp[11] * z + vp[15];

		/* a corner at the eye or behind it: where it would be says nothing */
		if (!(w > 1e-3f))
			return TRUE;
		for (k = 0; k < 2u; k++)
		{
			const gfloat at = (0.5f + 0.5f * (vp[k] * x + vp[k + 4u] * y + vp[k + 8u] * z + vp[k + 12u]) / w) * (gfloat) size[k];

			low[k] = MIN (low[k], at);
			high[k] = MAX (high[k], at);
		}
	}
	for (k = 0; k < 2u; k++)
	{
		const gint from = (gint) CLAMP (floorf (low[k]) - (gfloat) more, 0.0f, (gfloat) size[k]);
		const gint to = (gint) CLAMP (ceilf (high[k]) + (gfloat) more, 0.0f, (gfloat) size[k]);

		part[k] = from;
		part[k + 2u] = to - from;
	}
	return part[2] > 0 && part[3] > 0;
}

gboolean
lrg_air_smoke_render (LrgAirSmoke   *self,
                      guint          depth_texture,
                      gint           width,
                      gint           height,
                      const gfloat  *view,
                      const gfloat  *projection,
                      LrgLightSet   *lights,
                      const gfloat  *ambient,
                      GError       **error)
{
	LrgShadowRenderer *shadows = NULL;
	Draw              *d;
	Matrix             matrix;
	gfloat             vp[16];
	gfloat             inverse[16];
	gfloat             back[16];
	gfloat             lo[3];
	gfloat             hi[3];
	gfloat             size[3];
	gfloat             sun[3] = { 0.0f, -1.0f, 0.0f };
	gfloat             color[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             to_sun[3];
	gfloat             half[2];
	gint               rays[4];        /* the part that is looked through, */
	gint               over[4];        /* and that which is drawn over */
	gfloat             jitter;
	gfloat             shift[3] = { 0.0f, 0.0f, 0.0f };
	gfloat             length;
	guint              volume;
	guint              before;
	guint              k;

	g_return_val_if_fail (LRG_IS_AIR_SMOKE (self) && view != NULL && projection != NULL && ambient != NULL, FALSE);
	g_return_val_if_fail (lights == NULL || LRG_IS_LIGHT_SET (lights), FALSE);

	if (!IsWindowReady () || width <= 1 || height <= 1 || depth_texture == 0)
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_GPU, "Smoke needs a window and a depth texture");
		return FALSE;
	}
	rlDrawRenderBatchActive ();
	before = rlGetActiveFramebuffer ();
	if (self->draw == NULL)
		self->draw = g_new0 (Draw, 1);
	d = self->draw;
	if (!prepare (d, MAX (width / 2, 1), MAX (height / 2, 1), error))
		return FALSE;
	lrg_math3d_multiply (projection, view, vp);
	if (!lrg_math3d_invert (vp, inverse) || !lrg_math3d_invert (view, back))
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_FAILED, "The view cannot be inverted");
		return FALSE;
	}
	if (lights != NULL)
	{
		if (lrg_light_set_get_directional (lights, sun, color))
			for (k = 0; k < 3; k++)
				color[k] = powf (MAX (color[k], 0.0f), 2.2f);
		shadows = lrg_light_set_get_shadow_renderer (lights);
	}
	length = sqrtf (sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
	for (k = 0; k < 3; k++)
	{
		sun[k] = length > 0.0f ? sun[k] / length : 0.0f;
		to_sun[k] = -sun[k];
	}
	volume = make_volume (self, d, to_sun);
	lrg_air_smoke_get_box (self, lo, hi, NULL);
	if (lights != NULL)
	{
		gdouble o[3] = { 0.0, 0.0, 0.0 };

		lrg_light_set_get_origin (lights, &o[0], &o[1], &o[2]);
		for (k = 0; k < 3; k++)
		{
			shift[k] = -(gfloat) o[k];
			lo[k] -= (gfloat) o[k];
			hi[k] -= (gfloat) o[k];
		}
	}
	for (k = 0; k < 3; k++)
		size[k] = hi[k] - lo[k];
	d->frame++;
	/* Where the box is not there is nothing of it.  The second pass looks two pixels of the
	 * first round each of its own, so the first has to reach further. */
	if (!_lrg_air_smoke_find_part (vp, lo, hi, d->width, d->height, 6, rays) || !_lrg_air_smoke_find_part (vp, lo, hi, width, height, 6, over))
		return TRUE;
	jitter = (gfloat) (d->frame % 16u) * 0.618034f;
	matrix.m0 = inverse[0];   matrix.m1 = inverse[1];   matrix.m2 = inverse[2];   matrix.m3 = inverse[3];
	matrix.m4 = inverse[4];   matrix.m5 = inverse[5];   matrix.m6 = inverse[6];   matrix.m7 = inverse[7];
	matrix.m8 = inverse[8];   matrix.m9 = inverse[9];   matrix.m10 = inverse[10]; matrix.m11 = inverse[11];
	matrix.m12 = inverse[12]; matrix.m13 = inverse[13]; matrix.m14 = inverse[14]; matrix.m15 = inverse[15];

	/* 1: the rays */
	rlEnableFramebuffer (d->fbo);
	rlViewport (0, 0, d->width, d->height);
	rlEnableScissorTest ();
	rlScissor (rays[0], rays[1], rays[2], rays[3]);
	rlDisableDepthTest ();
	rlDisableBackfaceCulling ();
	rlDisableColorBlend ();
	BeginShaderMode (d->march);
	set_int (d->march, "depthMap", DEPTH_UNIT);
	set_int (d->march, "smokeMap", SMOKE_UNIT);
	SetShaderValueMatrix (d->march, GetShaderLocation (d->march, "invViewProj"), matrix);
	set_vec (d->march, "eye", back + 12, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "boxMin", lo, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "boxSize", size, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "sunDir", sun, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "sunColor", color, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "ambient", ambient, SHADER_UNIFORM_VEC3);
	set_vec (d->march, "tint", self->color, SHADER_UNIFORM_VEC3);
	set_int (d->march, "steps", (gint) self->steps);
	set_vec (d->march, "jitter", &jitter, SHADER_UNIFORM_FLOAT);
	set_vec (d->march, "cell", &self->h, SHADER_UNIFORM_FLOAT);
	_lrg_smoke_threads_upload (self->wakes, d->march, shift);
	half[0] = (gfloat) d->width;
	half[1] = (gfloat) d->height;
	set_vec (d->march, "scatterSize", half, SHADER_UNIFORM_VEC2);
	lrg_shadow_renderer_upload (shadows, d->march, &d->shadow);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlEnableTexture (depth_texture);
	d->gl.ActiveTexture (0x84C0 + SMOKE_UNIT);
	d->gl.BindTexture (TEXTURE_3D, volume);
	rlActiveTextureSlot (0);
	draw_quad ();
	EndShaderMode ();
	d->gl.ActiveTexture (0x84C0 + SMOKE_UNIT);
	d->gl.BindTexture (TEXTURE_3D, 0);
	rlActiveTextureSlot (0);

	/* 2: over the image */
	if (before != 0)
		rlEnableFramebuffer (before);
	else
		rlDisableFramebuffer ();
	rlViewport (0, 0, width, height);
	rlScissor (over[0], over[1], over[2], over[3]);
	rlEnableColorBlend ();
	rlSetBlendFactors (RL_ONE, RL_SRC_ALPHA, RL_FUNC_ADD);
	rlSetBlendMode (RL_BLEND_CUSTOM);
	BeginShaderMode (d->blend);
	set_int (d->blend, "depthMap", DEPTH_UNIT);
	set_int (d->blend, "scatterMap", SMOKE_UNIT);
	set_int (d->blend, "outputLinear", lights != NULL && lrg_light_set_get_output_linear (lights));
	SetShaderValueMatrix (d->blend, GetShaderLocation (d->blend, "invViewProj"), matrix);
	set_vec (d->blend, "eye", back + 12, SHADER_UNIFORM_VEC3);
	set_vec (d->blend, "scatterSize", half, SHADER_UNIFORM_VEC2);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlEnableTexture (depth_texture);
	rlActiveTextureSlot (SMOKE_UNIT);
	rlEnableTexture (d->target);
	rlActiveTextureSlot (0);
	draw_quad ();
	EndShaderMode ();
	rlDisableScissorTest ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlActiveTextureSlot (DEPTH_UNIT);
	rlDisableTexture ();
	rlActiveTextureSlot (SMOKE_UNIT);
	rlDisableTexture ();
	rlActiveTextureSlot (0);
	rlEnableDepthTest ();
	rlEnableBackfaceCulling ();
	return TRUE;
}
