/* lrg-realtime.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lrg-realtime-private.h.  Everything draws one triangle over a
 * half-float target with rlgl's state restored afterwards; the caller binds
 * its own target again.  The shaders are in lrg-realtime-glsl-private.h and
 * start with LRG_GLSL_HEADER; `make test-shaders' finds them by that word.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-realtime-private.h"
#include "lrg-realtime-glsl-private.h"
#include "lrg-realtime-rays-glsl-private.h"
#include "../graphics/lrg-depth-prepass-private.h"
#include "../graphics/lrg-ray-glsl-private.h"
#include "../core/lrg-math3d.h"
#include "../postprocess/lrg-post-effect.h"
#include "../postprocess/effects/lrg-bloom.h"
#include "../postprocess/effects/lrg-depth-of-field.h"
#include "../postprocess/effects/lrg-fxaa.h"
#include "../postprocess/effects/lrg-sharpen.h"
#include "../postprocess/effects/lrg-tonemap.h"
#include "../photomode/lrg-photo-dof.h"
#include "../graphics/lrg-raylib-free-private.h"

#define RT_LOG_DOMAIN "Libregnum-World3D-Render"

/* gl.h's names; the functions come from rlGetProcAddress() */
#define RT_GL_TEXTURE_2D        (0x0DE1)
#define RT_GL_COLOR_BUFFER_BIT  (0x4000)
#define RT_GL_COPY_READ_BUFFER  (0x8F36)
#define RT_GL_COPY_WRITE_BUFFER (0x8F37)

typedef void (*BindTextureFn) (guint target, guint id);
typedef void (*GenerateMipmapFn) (guint target);
typedef void (*BindBufferFn) (guint target, guint id);
typedef void (*CopyBufferFn) (guint from, guint to, gsize from_offset, gsize to_offset, gsize size);

typedef enum
{
	PASS_CAMERA,
	PASS_MOVING,
	PASS_CONTACT,
	PASS_INDIRECT,
	PASS_GATHER,
	PASS_SMOOTH,
	PASS_COPY,
	PASS_CHANGED,
	PASS_TEMPORAL,
	PASS_TILE,
	PASS_AROUND,
	PASS_MOTION,
	PASS_METER,
	PASS_EXPOSE,
	PASS_RESOLVE,
	PASS_SHOW,
	N_PASSES
} PassId;

#define MAX_LOCS (32)

typedef struct
{
	Shader       shader;
	gboolean     tried;
	guint        n_locs;
	const gchar *names[MAX_LOCS];
	gint         locs[MAX_LOCS];
} Pass;

typedef struct
{
	guint fbo;
	guint tex;
	gint  w;
	gint  h;
} Target;

/* where a mesh was a frame ago */
typedef struct
{
	guint64 key;
	gfloat  m[16];
	guint   next;    /* index + 1 of the next record with this key */
	guint   last;    /* in the first record of a key: index + 1 of its last */
	guint   used;
} Place;

typedef struct
{
	GArray     *places;   /* Place */
	GHashTable *heads;    /* key -> index + 1 */
} Places;

/* the vertices of a deforming mesh a frame ago */
typedef struct
{
	guint vbo;            /* a frame ago */
	guint now;            /* posed positions, uploaded */
	gint  count;
	guint frame;
} Pose;

/* the history of one view */
typedef struct
{
	Target   velocity[2];
	Target   picture[2];      /* before lens and exposure, with mipmaps */
	Target   gathered[2];
	Target   exposure[2];
	Target   changed[2];      /* by see-through things that move */
	Target   mirrored[2];     /* what smooth surfaces reflect */
	guint    frame;
	guint    phase;           /* frames since the last cut: the same after every cut */
	guint    now;             /* index written this frame */
	gboolean cut;             /* asked to start over */
	gfloat   switched;        /* above 0: an eye this far from the last one is a cut */
	guint    seen;            /* when it was planned last, see forget_views() */
	gconstpointer camera;     /* identity only */
	gboolean has_camera;      /* view and proj are those of the frame before */
	gboolean has_picture;
	gboolean has_average;     /* the picture is an average TAA may go on with */
	gboolean has_velocity;
	gboolean has_gathered;
	gboolean has_exposure;
	gboolean has_changed[2];
	gboolean has_mirrored;
	gfloat   jitter[2];       /* a frame ago, uv */
	gfloat   jitter_now[2];
	gfloat   view[16];        /* a frame ago */
	gfloat   proj[16];        /* without the shift */
	gfloat   shown_scale;
	Places   places[2];
	GHashTable *poses;        /* key -> Pose */
	LrgResolutionControl control;
} View;

struct _LrgRealtime
{
	Pass              passes[N_PASSES];
	guint             vao;
	guint             mesh_vao;
	gint              supported;       /* -1 unknown */
	const gchar      *unsupported_why;
	BindTextureFn     bind_texture;
	GenerateMipmapFn  generate_mipmap;
	BindBufferFn      bind_buffer;
	CopyBufferFn      copy_buffer;

	GHashTable       *views;           /* id -> View */
	View             *view;
	View             *meter;           /* whose exposure is used: a still's is the game's */
	guint             plans;           /* counts _lrg_realtime_plan() */

	/* targets that hold nothing between frames, shared by the views */
	Target            aux;
	Target            fresh;
	Target            smooth[2];
	Target            tiles[2];
	Target            solid;           /* the scene before what moves without a velocity */
	Target            behind;          /* the scene behind the glass drawn next */
	gboolean          has_solid;

	/* reflections with rays */
	GrlShader        *surface_shader;
	Pass              trace;           /* its shader is @trace_shader's */
	GrlShader        *trace_shader;
	gboolean          rays_tried;
	Target            surface;         /* full floats, with a depth texture */
	guint             surface_depth;
	guint             surface_format;  /* of surface_depth, 0: the driver's choice */
	Target            rays[2];         /* colours, the ways of the images beside them; those of rough surfaces */
	guint             rays_way[2];
	gboolean          has_rays;        /* of this frame */
	guint             rays_parts;      /* 2: rough surfaces had their own */
	LrgLightSet      *rays_lights;     /* knows the two programs (weak) */
	gboolean          still;

	/* this frame */
	LrgRealtimeFrame  f;
	LrgRenderQuality *quality;         /* borrowed */
	gboolean          priming;
	gfloat            frame_time;
	gfloat            cur_view[16];
	gfloat            cur_proj[16];    /* shifted */
	gfloat            true_proj[16];
	gfloat            jitter[2];       /* uv */
	gfloat            view_proj[16];
	gfloat            true_view_proj[16];
	gfloat            prev_view_proj[16];
	guint             depth_texture;   /* while velocity is drawn */

	/* the chain after the average */
	LrgPostProcessor *chain;
	LrgDepthOfField  *dof;
	LrgPostEffect    *motion;
	LrgPostEffect    *expose;
	LrgBloom         *bloom;
	LrgTonemap       *tonemap;
	LrgSharpen       *sharpen;
	LrgFxaa          *fxaa;
};

/* ==========================================================================
 * Matrices, in double: positions are found again from depth and matrices
 * ========================================================================== */

static void
to_double (const gfloat *m,
           gdouble      *out)
{
	gint i;

	for (i = 0; i < 16; i++)
		out[i] = m[i];
}

/* out = a * b, column-major (b first) */
static void
multiply (const gdouble *a,
          const gdouble *b,
          gdouble       *out)
{
	gint c, r;

	for (c = 0; c < 4; c++)
		for (r = 0; r < 4; r++)
			out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
}

/* The inverse of a perspective projection with a shifted centre. */
static void
invert_projection (const gfloat *p,
                   gdouble      *out)
{
	memset (out, 0, 16 * sizeof (gdouble));
	/* clip = (p0 x + p8 z, p5 y + p9 z, p10 z + p14, -z) */
	out[0] = 1.0 / (gdouble) p[0];
	out[5] = 1.0 / (gdouble) p[5];
	out[12] = (gdouble) p[8] / (gdouble) p[0];
	out[13] = (gdouble) p[9] / (gdouble) p[5];
	out[14] = -1.0;
	out[11] = 1.0 / (gdouble) p[14];
	out[15] = (gdouble) p[10] / (gdouble) p[14];
}

/* The inverse of a view matrix: a rotation and a translation. */
static void
invert_view (const gfloat *v,
             gdouble      *out)
{
	gint r, c;

	memset (out, 0, 16 * sizeof (gdouble));
	for (c = 0; c < 3; c++)
		for (r = 0; r < 3; r++)
			out[c * 4 + r] = v[r * 4 + c];
	for (r = 0; r < 3; r++)
		out[12 + r] = -((gdouble) v[r * 4] * v[12] + (gdouble) v[r * 4 + 1] * v[13] + (gdouble) v[r * 4 + 2] * v[14]);
	out[15] = 1.0;
}

static Matrix
matrix_from_double (const gdouble *m)
{
	Matrix out;

	out.m0 = (gfloat) m[0];   out.m1 = (gfloat) m[1];   out.m2 = (gfloat) m[2];   out.m3 = (gfloat) m[3];
	out.m4 = (gfloat) m[4];   out.m5 = (gfloat) m[5];   out.m6 = (gfloat) m[6];   out.m7 = (gfloat) m[7];
	out.m8 = (gfloat) m[8];   out.m9 = (gfloat) m[9];   out.m10 = (gfloat) m[10]; out.m11 = (gfloat) m[11];
	out.m12 = (gfloat) m[12]; out.m13 = (gfloat) m[13]; out.m14 = (gfloat) m[14]; out.m15 = (gfloat) m[15];
	return out;
}

static Matrix
matrix_from_float (const gfloat *m)
{
	gdouble d[16];

	to_double (m, d);
	return matrix_from_double (d);
}

static void
matrix_to_float (Matrix  m,
                 gfloat *out)
{
	out[0] = m.m0;   out[1] = m.m1;   out[2] = m.m2;   out[3] = m.m3;
	out[4] = m.m4;   out[5] = m.m5;   out[6] = m.m6;   out[7] = m.m7;
	out[8] = m.m8;   out[9] = m.m9;   out[10] = m.m10; out[11] = m.m11;
	out[12] = m.m12; out[13] = m.m13; out[14] = m.m14; out[15] = m.m15;
}

/* ==========================================================================
 * GPU objects
 * ========================================================================== */

static void
target_free (Target *t)
{
	if (t->fbo != 0 && IsWindowReady ())
		rlUnloadFramebuffer (t->fbo);
	if (t->tex != 0 && IsWindowReady ())
		rlUnloadTexture (t->tex);
	memset (t, 0, sizeof *t);
}

/* A half-float RGBA target; what it held is lost when the size changes. */
static gboolean
target_ensure (Target  *t,
               gint     w,
               gint     h,
               gboolean linear,
               gboolean mipmaps)
{
	gint filter = linear ? RL_TEXTURE_FILTER_LINEAR : RL_TEXTURE_FILTER_NEAREST;

	if (t->fbo != 0 && t->w == w && t->h == h)
		return TRUE;
	target_free (t);
	t->fbo = rlLoadFramebuffer ();
	t->tex = rlLoadTexture (NULL, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
	if (t->fbo == 0 || t->tex == 0)
	{
		target_free (t);
		return FALSE;
	}
	rlTextureParameters (t->tex, RL_TEXTURE_MIN_FILTER, mipmaps ? RL_TEXTURE_FILTER_MIP_LINEAR : filter);
	rlTextureParameters (t->tex, RL_TEXTURE_MAG_FILTER, filter);
	rlTextureParameters (t->tex, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (t->tex, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (t->fbo, t->tex, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	if (!rlFramebufferComplete (t->fbo))
	{
		rlDisableFramebuffer ();
		target_free (t);
		return FALSE;
	}
	rlDisableFramebuffer ();
	t->w = w;
	t->h = h;
	return TRUE;
}

static void
target_mipmaps (LrgRealtime *self,
                Target      *t)
{
	rlActiveTextureSlot (0);
	self->bind_texture (RT_GL_TEXTURE_2D, t->tex);
	self->generate_mipmap (RT_GL_TEXTURE_2D);
	self->bind_texture (RT_GL_TEXTURE_2D, 0);
}

static Pass *
get_pass (LrgRealtime *self,
          PassId       id)
{
	static const gchar *const fragments[N_PASSES] = {
		rt_camera_fs, rt_moving_fs, rt_contact_fs, rt_indirect_fs, rt_gather_fs, rt_smooth_fs, rt_copy_fs, rt_changed_fs,
		rt_temporal_fs, rt_tile_fs, rt_around_fs, rt_motion_fs, rt_meter_fs, rt_expose_fs, rays_resolve_fs, rays_show_fs
	};
	Pass *p = &self->passes[id];

	if (p->tried)
		return p->shader.id != 0 ? p : NULL;
	p->tried = TRUE;
	p->shader = lrg_glsl_load_shader (id == PASS_MOVING ? rt_moving_vs : rt_screen_vs, fragments[id]);
	if (p->shader.id == 0 || p->shader.id == rlGetShaderIdDefault ())
	{
		g_log (RT_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "Real-time pass %u does not compile", (guint) id);
		memset (&p->shader, 0, sizeof p->shader);
		return NULL;
	}
	return p;
}

/* The location of a uniform; @name is a literal. */
static gint
loc (Pass        *p,
     const gchar *name)
{
	guint i;

	for (i = 0; i < p->n_locs; i++)
		if (p->names[i] == name || strcmp (p->names[i], name) == 0)
			return p->locs[i];
	i = rlGetLocationUniform (p->shader.id, name);
	if (p->n_locs < MAX_LOCS)
	{
		p->names[p->n_locs] = name;
		p->locs[p->n_locs++] = (gint) i;
	}
	return (gint) i;
}

static void
set_vec4 (Pass        *p,
          const gchar *name,
          gfloat       x,
          gfloat       y,
          gfloat       z,
          gfloat       w)
{
	const gfloat v[4] = { x, y, z, w };

	rlSetUniform (loc (p, name), v, RL_SHADER_UNIFORM_VEC4, 1);
}

static void
set_vec2 (Pass        *p,
          const gchar *name,
          gfloat       x,
          gfloat       y)
{
	const gfloat v[2] = { x, y };

	rlSetUniform (loc (p, name), v, RL_SHADER_UNIFORM_VEC2, 1);
}

static void
set_texture (Pass        *p,
             const gchar *name,
             gint         unit,
             guint        texture)
{
	rlActiveTextureSlot (unit);
	rlEnableTexture (texture);
	rlSetUniform (loc (p, name), &unit, RL_SHADER_UNIFORM_INT, 1);
}

/* Starts a pass into @t (NULL: the bound target). */
static Pass *
pass_begin (LrgRealtime *self,
            PassId       id,
            Target      *t)
{
	Pass *p = get_pass (self, id);

	if (p == NULL)
		return NULL;
	rlDrawRenderBatchActive ();
	if (t != NULL)
	{
		rlEnableFramebuffer (t->fbo);
		rlViewport (0, 0, t->w, t->h);
	}
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlDisableColorBlend ();
	rlDisableBackfaceCulling ();
	rlEnableShader (p->shader.id);
	return p;
}

static void
state_restore (void)
{
	gint i;

	rlDisableShader ();
	for (i = 7; i >= 0; i--)
	{
		rlActiveTextureSlot (i);
		rlDisableTexture ();
	}
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
	rlEnableColorBlend ();
}

static void
pass_draw (LrgRealtime *self)
{
	rlEnableVertexArray (self->vao);
	rlDrawVertexArray (0, 3);
	rlDisableVertexArray ();
	state_restore ();
}

/* Whether the driver can do it, tried once. */
static gboolean
supported (LrgRealtime *self)
{
	Target probe = { 0, 0, 0, 0 };

	if (self->supported >= 0)
		return self->supported == 1;
	self->supported = 0;
	self->bind_texture = (BindTextureFn) rlGetProcAddress ("glBindTexture");
	self->generate_mipmap = (GenerateMipmapFn) rlGetProcAddress ("glGenerateMipmap");
	self->bind_buffer = (BindBufferFn) rlGetProcAddress ("glBindBuffer");
	self->copy_buffer = (CopyBufferFn) rlGetProcAddress ("glCopyBufferSubData");
	if (self->bind_texture == NULL || self->generate_mipmap == NULL)
	{
		self->unsupported_why = "the driver cannot make mipmaps";
		return FALSE;
	}
	if (!target_ensure (&probe, 4, 4, FALSE, FALSE))
	{
		self->unsupported_why = "the driver cannot draw into half-float textures";
		return FALSE;
	}
	target_free (&probe);
	self->vao = rlLoadVertexArray ();
	self->mesh_vao = rlLoadVertexArray ();
	if (self->vao == 0 || get_pass (self, PASS_COPY) == NULL || get_pass (self, PASS_EXPOSE) == NULL)
	{
		self->unsupported_why = "the shaders do not compile on this driver";
		return FALSE;
	}
	self->supported = 1;
	return TRUE;
}

static const gchar rays_broken[] = "the shaders do not compile on this driver";

/* The programs of the rays go with the context, their targets too. */
static void
release_rays (LrgRealtime *self,
              gboolean     gl)
{
	GrlShader **programs[2] = { &self->surface_shader, &self->trace_shader };
	guint       i;

	for (i = 0; i < 2; i++)
	{
		if (*programs[i] == NULL)
			continue;
		if (self->rays_lights != NULL)
			lrg_light_set_forget_shader (self->rays_lights, *programs[i]);
		if (gl)
			g_clear_object (programs[i]);
		else
			*programs[i] = NULL;   /* leaked with the dead context */
	}
	g_clear_weak_pointer (&self->rays_lights);
	memset (&self->trace, 0, sizeof self->trace);
	self->rays_tried = FALSE;
	target_free (&self->surface);
	target_free (&self->rays[0]);
	target_free (&self->rays[1]);
	if (self->surface_depth != 0 && gl)
		rlUnloadTexture (self->surface_depth);
	if (self->rays_way[0] != 0 && gl)
		rlUnloadTexture (self->rays_way[0]);
	if (self->rays_way[1] != 0 && gl)
		rlUnloadTexture (self->rays_way[1]);
	self->surface_depth = self->rays_way[0] = self->rays_way[1] = 0;
	self->has_rays = FALSE;
}

/* ==========================================================================
 * Views
 * ========================================================================== */

static void
pose_free (gpointer data)
{
	Pose *pose = (Pose *) data;

	if (IsWindowReady ())
	{
		if (pose->vbo != 0)
			rlUnloadVertexBuffer (pose->vbo);
		if (pose->now != 0)
			rlUnloadVertexBuffer (pose->now);
	}
	g_free (pose);
}

static void
view_free (gpointer data)
{
	View *v = (View *) data;
	guint i;

	for (i = 0; i < 2; i++)
	{
		target_free (&v->velocity[i]);
		target_free (&v->picture[i]);
		target_free (&v->gathered[i]);
		target_free (&v->exposure[i]);
		target_free (&v->changed[i]);
		target_free (&v->mirrored[i]);
		g_array_unref (v->places[i].places);
		g_hash_table_unref (v->places[i].heads);
	}
	g_hash_table_unref (v->poses);
	g_free (v);
}

void
_lrg_realtime_set_view (LrgRealtime *self,
                        guint        id)
{
	View *v = (View *) g_hash_table_lookup (self->views, GUINT_TO_POINTER (id));
	guint i;

	if (v == NULL)
	{
		v = g_new0 (View, 1);
		for (i = 0; i < 2; i++)
		{
			v->places[i].places = g_array_new (FALSE, FALSE, sizeof (Place));
			v->places[i].heads = g_hash_table_new (g_direct_hash, g_direct_equal);
		}
		v->poses = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, pose_free);
		g_hash_table_insert (self->views, GUINT_TO_POINTER (id), v);
	}
	self->view = v;
}

LrgRealtime *
_lrg_realtime_new (void)
{
	LrgRealtime *self = g_new0 (LrgRealtime, 1);

	self->supported = -1;
	self->views = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, view_free);
	_lrg_realtime_set_view (self, 0);
	self->meter = self->view;
	return self;
}

void
_lrg_realtime_release (LrgRealtime *self,
                       gboolean     gl)
{
	guint i;

	if (gl)
	{
		for (i = 0; i < N_PASSES; i++)
			if (self->passes[i].shader.id != 0)
				UnloadShader (self->passes[i].shader);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
		if (self->mesh_vao != 0)
			rlUnloadVertexArray (self->mesh_vao);
		if (self->chain != NULL)
			lrg_post_processor_release (self->chain);
	}
	else
	{
		/* the window went first; the arrays raylib made are still ours */
		for (i = 0; i < N_PASSES; i++)
			if (self->passes[i].shader.id != 0)
				lrg_shader_free_cpu (&self->passes[i].shader);
	}
	memset (self->passes, 0, sizeof self->passes);
	self->vao = 0;
	self->mesh_vao = 0;
	self->supported = -1;
	self->quality = NULL;
	release_rays (self, gl);
	target_free (&self->aux);
	target_free (&self->fresh);
	target_free (&self->solid);
	target_free (&self->behind);
	self->has_solid = FALSE;
	for (i = 0; i < 2; i++)
	{
		target_free (&self->smooth[i]);
		target_free (&self->tiles[i]);
	}
	g_hash_table_remove_all (self->views);
	self->view = NULL;
	_lrg_realtime_set_view (self, 0);
	self->meter = self->view;
}

void
_lrg_realtime_free (LrgRealtime *self)
{
	if (self == NULL)
		return;
	_lrg_realtime_release (self, IsWindowReady ());
	g_hash_table_unref (self->views);
	g_clear_object (&self->chain);
	g_free (self);
}

void
_lrg_realtime_reset (LrgRealtime *self)
{
	self->view->cut = TRUE;
}

void
_lrg_realtime_switched (LrgRealtime *self,
                        gfloat       distance)
{
	GHashTableIter iter;
	gpointer       v;

	g_hash_table_iter_init (&iter, self->views);
	while (g_hash_table_iter_next (&iter, NULL, &v))
		((View *) v)->switched = distance;
}

/* Frees the textures of pictures nothing drew for a long time: a film, a
 * mirror that was broken, the second player who left. */
static void
forget_views (LrgRealtime *self)
{
	GHashTableIter iter;
	gpointer       v;

	if (self->plans % 256 != 0)
		return;
	g_hash_table_iter_init (&iter, self->views);
	while (g_hash_table_iter_next (&iter, NULL, &v))
		if (v != self->view && v != self->meter && self->plans - ((View *) v)->seen > 1024)
			g_hash_table_iter_remove (&iter);
}

/* ==========================================================================
 * Dynamic resolution
 * ========================================================================== */

#define CONTROL_STEP (0.0625f)

gfloat
_lrg_resolution_control (LrgResolutionControl *c,
                         gfloat                ms,
                         gfloat                target,
                         gfloat                low,
                         gfloat                high)
{
	if (c->scale <= 0.0f)
	{
		c->scale = high;
		c->wait = 120;
	}
	c->since_up++;
	if (isfinite (ms) && ms > 0.0f)
	{
		if (ms > target * 1.08f)
		{
			c->good = 0;
			if (++c->slow >= 4)
			{
				/* the pixels are most of the cost: their number falls with
				 * the square of the scale */
				gfloat want = c->scale * sqrtf (CLAMP (target / ms, 0.5f, 1.0f));

				c->scale = MIN (want, c->scale - CONTROL_STEP);
				c->slow = 0;
				/* the last step up was one too many: leave it for longer */
				if (c->since_up < 90)
					c->wait = MIN (c->wait * 2, 7200);
				c->since_up = G_MAXUINT / 2;
			}
		}
		else
		{
			c->slow = 0;
			/* behind a display's sync a fast frame takes as long as one just
			 * in time, so more pixels are tried, not computed */
			if (++c->good >= c->wait || ms < target * 0.6f)
			{
				if (c->scale < high && (c->good >= c->wait || c->good >= 30))
				{
					c->scale += CONTROL_STEP;
					c->since_up = 0;
					c->good = 0;
				}
			}
		}
	}
	/* in steps, so that targets are not made again every frame */
	c->scale = CLAMP (c->scale, MIN (low, high), high);
	return CLAMP (ceilf (c->scale / CONTROL_STEP - 0.01f) * CONTROL_STEP, MIN (low, high), high);
}

/* ==========================================================================
 * The plan
 * ========================================================================== */

/* Whether a chain has a switched-on effect of @type. */
static gboolean
chain_has (LrgPostProcessor *post,
           GType             type)
{
	GList *l;

	if (post == NULL || !lrg_post_processor_is_enabled (post))
		return FALSE;
	for (l = lrg_post_processor_get_effects (post); l != NULL; l = l->next)
		if (g_type_is_a (G_OBJECT_TYPE (l->data), type) && lrg_post_effect_is_enabled (LRG_POST_EFFECT (l->data)))
			return TRUE;
	return FALSE;
}

#define Q(value) (_lrg_render_quality_get (self->quality, LRG_QUALITY_##value))

void
_lrg_realtime_plan (LrgRealtime            *self,
                    const LrgRealtimeInput *in,
                    LrgRealtimeFrame       *f)
{
	const gchar *geometry = NULL;   /* why passes over the depth cannot run */
	const gchar *target = NULL;     /* why nothing beyond the plain frame can */
	const gchar *screen;            /* why the lit shader cannot read the screen */
	const gchar *image;             /* why nothing can be done with the picture */
	const gchar *off = "not asked for";
	gfloat       scale;
	guint        i;

	self->meter = self->view;
	if (in->still)
	{
		/* on its own: neither uses nor disturbs what the game sees */
		_lrg_realtime_set_view (self, G_MAXUINT);
		if (!in->primed)
			self->view->cut = TRUE;
	}
	else if (in->replay)
	{
		_lrg_realtime_set_view (self, G_MAXUINT - 1);
		if (!in->primed)
			self->view->cut = TRUE;
	}
	else if (in->camera != NULL)
	{
		if (self->view->camera != NULL && self->view->camera != in->camera)
			self->view->cut = TRUE;
		self->view->camera = in->camera;
	}
	self->view->seen = ++self->plans;
	forget_views (self);
	self->quality = in->quality;
	self->priming = in->priming;
	self->still = in->still;
	self->has_rays = FALSE;
	self->frame_time = in->frame_time;
	memset (f, 0, sizeof *f);
	f->out_width = f->width = in->width;
	f->out_height = f->height = in->height;
	for (i = 0; i < LRG_RENDER_FEATURE_COUNT; i++)
		f->why[i] = off;
	if (_lrg_render_quality_is_off (in->quality) && in->shot == NULL)
	{
		/* what is remembered gets old: start over when it is wanted again */
		self->view->cut = TRUE;
		self->f = *f;
		return;
	}
	if (!in->lit)
		target = "not a lit view";
	else if (in->gpu && !supported (self))
		target = self->unsupported_why;
	if (target != NULL)
		geometry = target;
	else if (!in->perspective)
		geometry = "an orthographic view";
	screen = geometry != NULL ? geometry : in->units ? NULL : "the driver has too few texture units";

#define WANT(feature, asked, reason) \
	(f->why[LRG_RENDER_FEATURE_##feature] = !(asked) ? off : (reason))

	/* what reads the finished picture needs an image of our own */
	image = in->plain ? "the view is drawn for its depth" : target;

	/* the lit shader's own: nothing the driver could refuse */
	WANT (HDR_LIGHTING, Q (HDR_LIGHTING) != 0.0, in->lit ? NULL : target);
	WANT (LAYERED_MATERIALS, Q (LAYERED_MATERIALS) != 0.0, in->lit ? NULL : target);
	WANT (SOFT_SHADOWS, Q (SUN_ANGLE) > 0.0 && Q (SHADOWS) != 0.0, in->lit ? NULL : target);

	WANT (AMBIENT_OCCLUSION, Q (AMBIENT_OCCLUSION) != 0.0,
	      Q (AMBIENT_OCCLUSION) == LRG_AMBIENT_OCCLUSION_GROUND_TRUTH ? screen : geometry);
	WANT (CONTACT_SHADOWS, Q (CONTACT_SHADOWS) != 0.0 && Q (SHADOWS) != 0.0, screen);
	WANT (INDIRECT_LIGHT, Q (INDIRECT_LIGHT) > 0.0,
	      Q (AMBIENT_OCCLUSION) != LRG_AMBIENT_OCCLUSION_GROUND_TRUTH ? "it needs ground truth ambient occlusion" :
	      in->plain ? image : screen);
	WANT (REFLECTIONS, Q (REFLECTIONS) > 0.0, in->plain ? image : screen);
	WANT (RAY_TRACING, Q (RAY_TRACING) != 0.0,
	      Q (REFLECTIONS) <= 0.0 ? "it needs reflections" : in->plain ? image : screen != NULL ? screen :
	      in->no_rays != NULL ? in->no_rays :
	      self->rays_tried && (self->surface_shader == NULL || self->trace_shader == NULL) ? rays_broken : NULL);
	WANT (TEMPORAL_ANTIALIASING, Q (TEMPORAL_ANTIALIASING) != 0.0,
	      in->still ? "a still averages its own samples" : in->plain ? image : geometry);

	/* the camera */
	f->shutter = in->shot != NULL ? CLAMP (in->shot->shutter_angle, 0.0f, 360.0f) / 360.0f : 0.0f;
	WANT (MOTION_BLUR, f->shutter > 0.0f,
	      Q (MOTION_BLUR) == 0.0 ? "the quality switches it off" : in->still ? "a still has no movement" : in->plain ? image : geometry);
	WANT (DEPTH_OF_FIELD, in->shot != NULL && in->shot->f_number > 0.0f,
	      Q (DEPTH_OF_FIELD) == 0.0 ? "the quality switches it off" :
	      in->still ? "a still brings its own lens" : in->plain ? image : target);
	if (f->why[LRG_RENDER_FEATURE_DEPTH_OF_FIELD] == NULL)
	{
		f->shot = *in->shot;
		f->lens = TRUE;
	}
	f->exposure = (gfloat) Q (EXPOSURE_COMPENSATION) + (in->shot != NULL && !in->still ? in->shot->exposure : 0.0f);
	WANT (AUTO_EXPOSURE, Q (AUTO_EXPOSURE) != 0.0,
	      in->still || in->replay ? "a still keeps the last exposure" : image);
	WANT (BLOOM, Q (BLOOM) > 0.0, chain_has (in->post, LRG_TYPE_BLOOM) ? "the post stack has a bloom" : image);
	WANT (TONE_MAP, Q (TONE_MAP) != 0.0, chain_has (in->post, LRG_TYPE_TONEMAP) ? "the post stack has a tone map" : image);

	/* the size */
	scale = (gfloat) Q (RENDER_SCALE);
	if (Q (DYNAMIC_RESOLUTION) != 0.0 && !in->priming && !in->still && !in->replay)
		scale = _lrg_resolution_control (&self->view->control, in->frame_time * 1000.0f, (gfloat) Q (TARGET_FRAME_TIME),
		                                 (gfloat) Q (MIN_RENDER_SCALE), scale);
	else if (Q (DYNAMIC_RESOLUTION) != 0.0 && self->view->control.scale > 0.0f)
		scale = self->view->shown_scale;
	WANT (UPSCALING, scale < 1.0f, in->still ? "a still is drawn at its size" : image);
	if (f->why[LRG_RENDER_FEATURE_UPSCALING] == NULL)
	{
		f->width = MAX ((gint) roundf ((gfloat) in->width * scale), 1);
		f->height = MAX ((gint) roundf ((gfloat) in->height * scale), 1);
	}
	else
		scale = 1.0f;
	self->view->shown_scale = scale;
	WANT (GLASS, Q (GLASS) != 0.0, in->plain ? image : screen);
	WANT (WET_SURFACES, Q (WET_SURFACES) != 0.0,
	      target != NULL ? target : in->units ? NULL : "the driver has too few texture units");
#undef WANT

	f->history = f->why[LRG_RENDER_FEATURE_INDIRECT_LIGHT] == NULL || f->why[LRG_RENDER_FEATURE_REFLECTIONS] == NULL;
	f->velocity = f->history || f->why[LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING] == NULL ||
	              f->why[LRG_RENDER_FEATURE_MOTION_BLUR] == NULL ||
	              f->why[LRG_RENDER_FEATURE_CONTACT_SHADOWS] == NULL ||
	              (f->why[LRG_RENDER_FEATURE_AMBIENT_OCCLUSION] == NULL &&
	               Q (AMBIENT_OCCLUSION) == LRG_AMBIENT_OCCLUSION_GROUND_TRUTH);
	f->prepass = f->velocity;
	for (i = 0; i < LRG_RENDER_FEATURE_COUNT; i++)
		f->active = f->active || f->why[i] == NULL;
	f->image = image == NULL;
	/* on a driver without half-float targets the lit shader's own remain */
	f->active = in->lit && (f->active || (f->image && (f->exposure != 0.0f || Q (SHARPEN) > 0.0 || Q (FXAA) != 0.0)));
	if (!f->active)
		self->view->cut = TRUE;
	self->f = *f;
}

#define ON(feature) (self->f.why[LRG_RENDER_FEATURE_##feature] == NULL)

/* Pixels a ray stands for, each way.  A single view has no other frames to
 * fill in the rest from. */
static gint
rays_each (LrgRealtime *self)
{
	return ON (TEMPORAL_ANTIALIASING) ? CLAMP ((gint) roundf (1.0f / (gfloat) Q (RAY_RESOLUTION)), 1, 4) : 1;
}

/* The same for surfaces whose mirror is not sharp.  With a ray for each pixel
 * of a mirror these still do with one for four: their neighbours and the
 * frames before fill the rest. */
static gint
rough_rays_each (LrgRealtime *self)
{
	const gint each = rays_each (self);

	return each == 1 && ON (TEMPORAL_ANTIALIASING) ? 2 : each;
}

/* ==========================================================================
 * Matrices of the frame
 * ========================================================================== */

/* A camera that turned by more than 40 degrees or changed its lens by half
 * between two frames did not move: it was cut.  So was one that was
 * exchanged for another in a different place. */
static gboolean
is_cut (const View   *v,
        const gfloat *view,
        const gfloat *proj)
{
	gdouble dot, zoom;

	if (v->cut || !v->has_camera)
		return TRUE;
	/* a perspective one for a parallel one, or a lens for another */
	zoom = fabs ((gdouble) proj[5] / (gdouble) v->proj[5]);
	if (proj[11] != v->proj[11] || !(zoom > 0.66 && zoom < 1.5))
		return TRUE;
	if (v->switched > 0.0f)
	{
		gdouble a[16], b[16];

		invert_view (v->view, a);
		invert_view (view, b);
		a[12] -= b[12];
		a[13] -= b[13];
		a[14] -= b[14];
		if (sqrt (a[12] * a[12] + a[13] * a[13] + a[14] * a[14]) > (gdouble) v->switched)
			return TRUE;
	}
	dot = (gdouble) v->view[2] * view[2] + (gdouble) v->view[6] * view[6] + (gdouble) v->view[10] * view[10];
	return dot < 0.766;
}

gboolean
_lrg_realtime_needs_priming (LrgRealtime            *self,
                             const LrgRealtimeFrame *frame,
                             const gfloat           *view,
                             const gfloat           *proj)
{
	return frame->active && frame->history && (!self->view->has_picture || is_cut (self->view, view, proj));
}

static gfloat
halton (guint index,
        guint base)
{
	gfloat f = 1.0f, r = 0.0f;

	for (; index > 0; index /= base)
	{
		f /= (gfloat) base;
		r += f * (gfloat) (index % base);
	}
	return r;
}

void
_lrg_realtime_matrices (LrgRealtime            *self,
                        const LrgRealtimeFrame *frame,
                        const gfloat           *view,
                        gfloat                 *proj)
{
	View *v = self->view;
	gint  k;

	self->f = *frame;
	if (is_cut (v, view, proj))
	{
		v->phase = 0;
		v->has_camera = v->has_picture = v->has_average = v->has_velocity = v->has_gathered = v->has_exposure = FALSE;
		v->has_mirrored = FALSE;
	}
	v->cut = FALSE;
	v->switched = 0.0f;
	if (!v->has_velocity)
	{
		/* the frame before did not note where things were: what is there is
		 * from long ago */
		v->has_gathered = FALSE;
		g_array_set_size (v->places[0].places, 0);
		g_array_set_size (v->places[1].places, 0);
		g_hash_table_remove_all (v->places[0].heads);
		g_hash_table_remove_all (v->places[1].heads);
	}
	v->frame++;
	v->phase++;
	v->now = 1 - v->now;
	memcpy (self->cur_view, view, sizeof self->cur_view);
	memcpy (self->true_proj, proj, sizeof self->true_proj);
	if (!v->has_camera)
	{
		/* nothing before: the camera stood where it is */
		memcpy (v->view, view, sizeof v->view);
		memcpy (v->proj, proj, sizeof v->proj);
	}

	v->jitter[0] = v->jitter_now[0];
	v->jitter[1] = v->jitter_now[1];
	self->jitter[0] = self->jitter[1] = 0.0f;
	if (ON (TEMPORAL_ANTIALIASING) && !self->priming)
	{
		gfloat up = (gfloat) frame->out_width / (gfloat) MAX (frame->width, 1);
		guint  phases = (guint) CLAMP (8.0f * up * up, 8.0f, 32.0f);
		guint  phase = v->phase % phases + 1;

		self->jitter[0] = (halton (phase, 2) - 0.5f) / (gfloat) frame->width;
		self->jitter[1] = (halton (phase, 3) - 0.5f) / (gfloat) frame->height;
		for (k = 0; k < 4; k++)
		{
			proj[k * 4 + 0] += 2.0f * self->jitter[0] * proj[k * 4 + 3];
			proj[k * 4 + 1] += 2.0f * self->jitter[1] * proj[k * 4 + 3];
		}
	}
	v->jitter_now[0] = self->jitter[0];
	v->jitter_now[1] = self->jitter[1];
	memcpy (self->cur_proj, proj, sizeof self->cur_proj);
	lrg_math3d_multiply (proj, view, self->view_proj);
	lrg_math3d_multiply (self->true_proj, view, self->true_view_proj);
	lrg_math3d_multiply (v->proj, v->view, self->prev_view_proj);
}

guint
_lrg_realtime_noise_frame (LrgRealtime *self)
{
	return ON (TEMPORAL_ANTIALIASING) && !self->priming ? self->view->phase % 64 : 0;
}

/* ==========================================================================
 * Velocity
 * ========================================================================== */

gboolean
_lrg_realtime_velocity_begin (LrgRealtime     *self,
                              LrgDepthPrepass *prepass)
{
	View   *v = self->view;
	Target *t = &v->velocity[v->now];
	Places *places = &v->places[v->now];
	Pass   *p;
	gdouble inv_proj[16], inv_view[16], old_view[16], old_proj[16], a[16], b[16], c[16];

	self->depth_texture = lrg_depth_prepass_get_depth_texture_id (prepass);
	if (self->depth_texture == 0 || !target_ensure (t, self->f.width, self->f.height, FALSE, FALSE))
		return FALSE;

	/* where a pixel's surface was on the screen a frame ago */
	invert_projection (self->cur_proj, inv_proj);
	invert_view (self->cur_view, inv_view);
	to_double (v->view, old_view);
	to_double (v->proj, old_proj);
	multiply (old_view, inv_view, a);
	multiply (a, inv_proj, b);
	multiply (old_proj, b, c);

	p = pass_begin (self, PASS_CAMERA, t);
	if (p == NULL)
		return FALSE;
	rlSetUniformMatrix (loc (p, "again"), matrix_from_double (c));
	/* the sky turns but does not come nearer */
	a[12] = a[13] = a[14] = 0.0;
	memset (b, 0, sizeof b);
	multiply (a, inv_proj, b);
	b[3] = b[7] = b[11] = b[15] = 0.0;
	multiply (old_proj, b, c);
	rlSetUniformMatrix (loc (p, "againSky"), matrix_from_double (c));
	set_vec4 (p, "range", self->cur_proj[10], self->cur_proj[14], self->jitter[0], self->jitter[1]);
	set_texture (p, "depthMap", 0, self->depth_texture);
	pass_draw (self);

	g_array_set_size (places->places, 0);
	g_hash_table_remove_all (places->heads);

	/* the items that moved go over it */
	p = pass_begin (self, PASS_MOVING, t);
	if (p == NULL)
		return FALSE;
	set_texture (p, "depthMap", 0, self->depth_texture);
	return TRUE;
}

/* how many things of one key are looked at to find the nearest */
#define MOST_ALIKE (512)

/* The nearest place @key was at a frame ago (things without an identity of
 * their own share a key), each used once; NULL when it was not there. They
 * are kept in the order they were drawn in, so the first that is left is
 * nearly always the one. */
static const gfloat *
find_place (View         *v,
            guint64       key,
            const gfloat *m)
{
	Places *old = &v->places[1 - v->now];
	guint   at = GPOINTER_TO_UINT (g_hash_table_lookup (old->heads, (gpointer) (gsize) key));
	Place  *first, *best = NULL;
	gfloat  near = G_MAXFLOAT;
	guint   looked = 0;

	if (at == 0)
		return NULL;
	/* skip the used ones in front for good */
	first = &g_array_index (old->places, Place, at - 1);
	while (first->used && first->next != 0)
	{
		guint last = first->last;

		at = first->next;
		first = &g_array_index (old->places, Place, at - 1);
		first->last = last;
		g_hash_table_insert (old->heads, (gpointer) (gsize) key, GUINT_TO_POINTER (at));
	}
	while (at != 0 && looked < MOST_ALIKE)
	{
		Place *p = &g_array_index (old->places, Place, at - 1);

		if (p->key == key && !p->used)
		{
			looked++;
			if (memcmp (p->m, m, sizeof p->m) == 0)
			{
				best = p;
				break;
			}
		}
		if (p->key == key && !p->used)
		{
			gfloat dx = p->m[12] - m[12], dy = p->m[13] - m[13], dz = p->m[14] - m[14];
			gfloat d = dx * dx + dy * dy + dz * dz;

			if (d < near)
			{
				near = d;
				best = p;
			}
		}
		at = p->next;
	}
	if (best == NULL)
		return NULL;
	best->used = TRUE;
	return best->m;
}

static void
add_place (View         *v,
           guint64       key,
           const gfloat *m)
{
	Places *now = &v->places[v->now];
	guint   head = GPOINTER_TO_UINT (g_hash_table_lookup (now->heads, (gpointer) (gsize) key));
	guint   mine = now->places->len + 1;
	Place   p;

	p.key = key;
	memcpy (p.m, m, sizeof p.m);
	p.next = 0;
	p.last = mine;
	p.used = FALSE;
	g_array_append_val (now->places, p);
	if (head == 0)
	{
		g_hash_table_insert (now->heads, (gpointer) (gsize) key, GUINT_TO_POINTER (mine));
		return;
	}
	g_array_index (now->places, Place, g_array_index (now->places, Place, head - 1).last - 1).next = mine;
	g_array_index (now->places, Place, head - 1).last = mine;
}

/* Draws a mesh whose vertices are in @vbo now and were in @before. */
static void
draw_moving (LrgRealtime  *self,
             const Mesh   *mesh,
             guint         vbo,
             guint         before,
             const gfloat *now,
             const gfloat *then)
{
	Pass  *p = get_pass (self, PASS_MOVING);
	gfloat m[16];

	/* posing a model may have used other programs */
	rlEnableShader (p->shader.id);
	lrg_math3d_multiply (self->view_proj, now, m);
	rlSetUniformMatrix (loc (p, "mvp"), matrix_from_float (m));
	lrg_math3d_multiply (self->true_view_proj, now, m);
	rlSetUniformMatrix (loc (p, "nowMvp"), matrix_from_float (m));
	lrg_math3d_multiply (self->prev_view_proj, then, m);
	rlSetUniformMatrix (loc (p, "beforeMvp"), matrix_from_float (m));

	rlEnableVertexArray (self->mesh_vao);
	rlEnableVertexBuffer (vbo);
	rlSetVertexAttribute (0, 3, RL_FLOAT, FALSE, 0, 0);
	rlEnableVertexAttribute (0);
	rlEnableVertexBuffer (before);
	rlSetVertexAttribute (1, 3, RL_FLOAT, FALSE, 0, 0);
	rlEnableVertexAttribute (1);
	if (mesh->indices != NULL && mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_INDICES] != 0)
	{
		rlEnableVertexBufferElement (mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_INDICES]);
		rlDrawVertexArrayElements (0, mesh->triangleCount * 3, 0);
	}
	else
		rlDrawVertexArray (0, mesh->vertexCount);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	rlDisableVertexBufferElement ();
}

/* The pose of a mesh a frame ago; made on first sight. */
static Pose *
get_pose (View       *v,
          guint64     key,
          const Mesh *mesh)
{
	Pose *pose = (Pose *) g_hash_table_lookup (v->poses, &key);

	if (pose == NULL)
	{
		pose = g_new0 (Pose, 1);
		g_hash_table_insert (v->poses, g_memdup2 (&key, sizeof key), pose);
	}
	if (pose->count != mesh->vertexCount)
	{
		if (pose->vbo != 0)
			rlUnloadVertexBuffer (pose->vbo);
		if (pose->now != 0)
			rlUnloadVertexBuffer (pose->now);
		pose->now = 0;
		pose->vbo = rlLoadVertexBuffer (NULL, mesh->vertexCount * 3 * (gint) sizeof (gfloat), TRUE);
		pose->count = mesh->vertexCount;
		pose->frame = 0;
	}
	return pose;
}

/* The shared part: @vbo holds the vertices as they are now. */
static gboolean
moving_mesh (LrgRealtime *self,
             guint64      key,
             const Mesh  *mesh,
             guint        vbo,
             Pose        *pose,
             Matrix       world)
{
	View         *v = self->view;
	const gfloat *then;
	gfloat        now[16];
	gboolean      drawn = FALSE;
	guint         before = vbo;

	matrix_to_float (world, now);
	then = find_place (v, key, now);
	if (pose != NULL && pose->frame + 1 == v->frame && pose->frame != 0)
		before = pose->vbo;
	if (then != NULL && (before != vbo || memcmp (then, now, sizeof now) != 0))
	{
		draw_moving (self, mesh, vbo, before, now, then);
		drawn = TRUE;
	}
	add_place (v, key, now);
	if (pose != NULL)
	{
		/* today's pose is tomorrow's before */
		self->bind_buffer (RT_GL_COPY_READ_BUFFER, vbo);
		self->bind_buffer (RT_GL_COPY_WRITE_BUFFER, pose->vbo);
		self->copy_buffer (RT_GL_COPY_READ_BUFFER, RT_GL_COPY_WRITE_BUFFER, 0, 0,
		                   (gsize) mesh->vertexCount * 3 * sizeof (gfloat));
		self->bind_buffer (RT_GL_COPY_READ_BUFFER, 0);
		self->bind_buffer (RT_GL_COPY_WRITE_BUFFER, 0);
		pose->frame = v->frame;
	}
	return drawn;
}

static gboolean
mesh_is_drawable (const Mesh *mesh)
{
	return mesh != NULL && mesh->vboId != NULL && mesh->vertexCount > 0 &&
	       mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION] != 0;
}

gboolean
_lrg_realtime_velocity_mesh (LrgRealtime *self,
                             guint64      key,
                             const Mesh  *mesh,
                             Matrix       world,
                             gboolean     deforms)
{
	Pose *pose = NULL;

	if (!mesh_is_drawable (mesh))
		return FALSE;
	if (deforms && self->copy_buffer != NULL && self->bind_buffer != NULL)
		pose = get_pose (self->view, key, mesh);
	return moving_mesh (self, key, mesh, mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION], pose, world);
}

gboolean
_lrg_realtime_velocity_posed (LrgRealtime  *self,
                              guint64       key,
                              const Mesh   *mesh,
                              const gfloat *positions,
                              Matrix        world)
{
	Pose *pose;
	gint  bytes;

	if (!mesh_is_drawable (mesh) || positions == NULL || self->copy_buffer == NULL || self->bind_buffer == NULL)
		return FALSE;
	pose = get_pose (self->view, key, mesh);
	bytes = mesh->vertexCount * 3 * (gint) sizeof (gfloat);
	if (pose->now == 0)
		pose->now = rlLoadVertexBuffer (positions, bytes, TRUE);
	else
		rlUpdateVertexBuffer (pose->now, positions, bytes, 0);
	rlDisableVertexBuffer ();
	return moving_mesh (self, key, mesh, pose->now, pose, world);
}

/* Forgets poses nothing drew for a while. */
static gboolean
pose_is_old (gpointer key,
             gpointer value,
             gpointer user_data)
{
	(void) key;
	return ((Pose *) value)->frame + 60 < GPOINTER_TO_UINT (user_data);
}

void
_lrg_realtime_velocity_end (LrgRealtime *self)
{
	View *v = self->view;

	state_restore ();
	rlDisableFramebuffer ();
	if (v->frame % 64 == 0)
		g_hash_table_foreach_remove (v->poses, pose_is_old, GUINT_TO_POINTER (v->frame));
	if (!v->has_velocity)
	{
		/* the frame before knows no distances: let nothing be compared */
		target_ensure (&v->velocity[1 - v->now], self->f.width, self->f.height, FALSE, FALSE);
	}
}

/* ==========================================================================
 * Light from the screen
 * ========================================================================== */

/* tan of half the field of view, sideways and up */
static void
set_lens (LrgRealtime *self,
          Pass        *p)
{
	set_vec2 (p, "lens", 1.0f / self->true_proj[0], 1.0f / self->true_proj[5]);
}

guint
_lrg_realtime_screen (LrgRealtime     *self,
                      LrgDepthPrepass *prepass,
                      const gfloat    *sun,
                      LrgScreenLight  *out)
{
	View     *v = self->view;
	guint     velocity = v->velocity[v->now].tex;
	guint     normals = lrg_depth_prepass_get_normal_texture_id (prepass);
	guint     noise = _lrg_realtime_noise_frame (self);
	gboolean  contact = ON (CONTACT_SHADOWS) && sun != NULL;
	gboolean  reflect = ON (REFLECTIONS) && v->has_picture && !self->priming;
	gboolean  occlude = ON (AMBIENT_OCCLUSION) &&
	                    (gint) Q (AMBIENT_OCCLUSION) == LRG_AMBIENT_OCCLUSION_GROUND_TRUTH;
	gboolean  bounce = ON (INDIRECT_LIGHT) && v->has_picture && !self->priming;
	gboolean  had_gathered = v->has_gathered;
	guint     passes = 0;
	Pass     *p;
	gint      w = self->f.width, h = self->f.height;

	memset (out, 0, sizeof *out);
	v->has_gathered = FALSE;
	if (!ON (RAY_TRACING))
		v->has_mirrored = FALSE;
	if (velocity == 0 || (!contact && !reflect && !occlude))
		return 0;

	/* contact shadows and the distance in one */
	if (!target_ensure (&self->aux, w, h, FALSE, FALSE) || (p = pass_begin (self, PASS_CONTACT, &self->aux)) == NULL)
		return 0;
	set_lens (self, p);
	if (contact)
	{
		/* toward the sun, in view space */
		const gfloat *m = self->cur_view;

		set_vec4 (p, "sun",
		          -(m[0] * sun[0] + m[4] * sun[1] + m[8] * sun[2]),
		          -(m[1] * sun[0] + m[5] * sun[1] + m[9] * sun[2]),
		          -(m[2] * sun[0] + m[6] * sun[1] + m[10] * sun[2]), (gfloat) Q (CONTACT_LENGTH));
	}
	else
		set_vec4 (p, "sun", 0.0f, 0.0f, 0.0f, 0.0f);
	set_vec2 (p, "taps", 12.0f, (gfloat) noise);
	set_texture (p, "velocityMap", 0, velocity);
	set_texture (p, "normalMap", 1, normals);
	pass_draw (self);
	passes++;
	out->aux_texture = self->aux.tex;
	out->parts = contact ? LRG_SCREEN_LIGHT_CONTACT : 0;

	if (occlude)
	{
		gboolean half = Q (INDIRECT_HALF_RESOLUTION) != 0.0;
		gint     gw = half ? MAX (w / 2, 1) : w, gh = half ? MAX (h / 2, 1) : h;
		Target  *source = &self->fresh;

		if (!target_ensure (&self->fresh, gw, gh, TRUE, FALSE) ||
		    !target_ensure (&self->smooth[0], gw, gh, TRUE, FALSE) ||
		    !target_ensure (&self->smooth[1], w, h, FALSE, FALSE) ||
		    (p = pass_begin (self, PASS_INDIRECT, &self->fresh)) == NULL)
			goto done;
		set_lens (self, p);
		set_vec4 (p, "search", (gfloat) Q (OCCLUSION_RADIUS), (gfloat) Q (OCCLUSION_RADIUS) * 0.5f,
		          bounce ? (gfloat) Q (INDIRECT_LIGHT) : 0.0f, (gfloat) Q (OCCLUSION_INTENSITY));
		set_vec4 (p, "counts", (gfloat) Q (INDIRECT_SAMPLES), 8.0f, (gfloat) noise, (gfloat) gh);
		set_vec2 (p, "own", (gfloat) gw, (gfloat) gh);
		set_texture (p, "velocityMap", 0, velocity);
		set_texture (p, "normalMap", 1, normals);
		set_texture (p, "colorMap", 2, bounce ? v->picture[1 - v->now].tex : rlGetTextureIdDefault ());
		pass_draw (self);
		passes++;

		/* over the frames: only where there are frames to average, a
		 * single view stays as it is */
		if (ON (TEMPORAL_ANTIALIASING) && !self->priming &&
		    target_ensure (&v->gathered[v->now], gw, gh, TRUE, FALSE) &&
		    (p = pass_begin (self, PASS_GATHER, &v->gathered[v->now])) != NULL)
		{
			Target *old = &v->gathered[1 - v->now];

			set_vec4 (p, "size", (gfloat) gw, (gfloat) gh, 1.0f / (gfloat) gw, 1.0f / (gfloat) gh);
			set_vec2 (p, "blend", 0.08f, had_gathered && old->tex != 0 ? 0.0f : 1.0f);
			set_texture (p, "freshMap", 0, self->fresh.tex);
			set_texture (p, "beforeMap", 1, old->tex != 0 ? old->tex : self->fresh.tex);
			set_texture (p, "velocityMap", 2, velocity);
			set_texture (p, "oldVelocityMap", 3, v->velocity[1 - v->now].tex);
			pass_draw (self);
			passes++;
			source = &v->gathered[v->now];
			v->has_gathered = TRUE;
		}
		if ((p = pass_begin (self, PASS_SMOOTH, &self->smooth[0])) == NULL)
			goto done;
		set_lens (self, p);
		{
			const gfloat spread[3] = { 1.0f / (gfloat) gw, 1.0f / (gfloat) gh, 1.0f };

			rlSetUniform (loc (p, "spread"), spread, RL_SHADER_UNIFORM_VEC3, 1);
		}
		set_vec2 (p, "own", (gfloat) gw, (gfloat) gh);
		set_texture (p, "sourceMap", 0, source->tex);
		set_texture (p, "velocityMap", 1, velocity);
		set_texture (p, "normalMap", 2, normals);
		pass_draw (self);
		if ((p = pass_begin (self, PASS_SMOOTH, &self->smooth[1])) == NULL)
			goto done;
		set_lens (self, p);
		{
			const gfloat spread[3] = { 1.0f / (gfloat) gw, 1.0f / (gfloat) gh, 2.0f };

			rlSetUniform (loc (p, "spread"), spread, RL_SHADER_UNIFORM_VEC3, 1);
		}
		set_vec2 (p, "own", (gfloat) w, (gfloat) h);
		set_texture (p, "sourceMap", 0, self->smooth[0].tex);
		set_texture (p, "velocityMap", 1, velocity);
		set_texture (p, "normalMap", 2, normals);
		pass_draw (self);
		passes += 2;
		out->indirect_texture = self->smooth[1].tex;
		out->parts |= LRG_SCREEN_LIGHT_INDIRECT;
	}

	if (reflect)
	{
		const Target *before = &v->picture[1 - v->now];

		out->color_texture = before->tex;
		out->parts |= LRG_SCREEN_LIGHT_REFLECTIONS;
		out->trace[0] = (gfloat) Q (REFLECTION_DISTANCE);
		out->trace[1] = (gfloat) Q (REFLECTION_THICKNESS);
		out->trace[2] = (gfloat) Q (REFLECTION_STEPS);
		out->trace[3] = 16.0f;
		out->rough[0] = (gfloat) Q (REFLECTION_ROUGHNESS) * 0.6f;
		out->rough[1] = MAX ((gfloat) Q (REFLECTION_ROUGHNESS), 1e-3f);
		out->rough[2] = MAX (floorf (log2f ((gfloat) MAX (MAX (before->w, before->h), 1))) - 3.0f, 0.0f);
		out->rough[3] = (gfloat) Q (REFLECTIONS);
	}

done:
	rlDisableFramebuffer ();
	memcpy (out->view_proj, self->view_proj, sizeof out->view_proj);
	memcpy (out->prev_view_proj, self->prev_view_proj, sizeof out->prev_view_proj);
	out->view[0] = (gfloat) w;
	out->view[1] = (gfloat) h;
	out->view[2] = self->true_proj[5] * 0.5f * (gfloat) v->picture[1 - v->now].h;
	out->view[3] = (gfloat) noise;
	return passes;
}

/* ==========================================================================
 * Reflections with rays
 * ========================================================================== */

static GrlShader *
lit_program (const gchar *vertex,
             const gchar *head,
             const gchar *more,
             const gchar *main_code)
{
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *fs = g_strconcat (head, lrg_light_set_get_glsl_library (), more, main_code, NULL);
	g_autoptr(GrlShader) shader = lrg_glsl_shader_new_from_memory (vertex, fs, &error);
	Shader              *handle = shader != NULL ? (Shader *) grl_shader_get_handle (shader) : NULL;

	if (handle == NULL || handle->id == 0 || handle->id == rlGetShaderIdDefault ())
	{
		g_log (RT_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "A program of the ray traced reflections does not compile%s%s",
		       error != NULL ? ": " : "", error != NULL ? error->message : "");
		return NULL;
	}
	return (GrlShader *) g_steal_pointer (&shader);
}

/* Where the rays of @which go: one for @each pixels both ways. */
static gboolean
ensure_ray_target (LrgRealtime *self,
                   guint        which,
                   gint         each)
{
	const gint  w = (self->f.width + each - 1) / each, h = (self->f.height + each - 1) / each;
	Target     *t = &self->rays[which];
	guint      *way = &self->rays_way[which];

	if (t->fbo != 0 && t->w == w && t->h == h)
		return TRUE;
	target_free (t);
	if (*way != 0)
		rlUnloadTexture (*way);
	*way = 0;
	if (!target_ensure (t, w, h, FALSE, FALSE))
		return FALSE;
	*way = rlLoadTexture (NULL, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
	rlTextureParameters (*way, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (*way, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlFramebufferAttach (t->fbo, *way, RL_ATTACHMENT_COLOR_CHANNEL1, RL_ATTACHMENT_TEXTURE2D, 0);
	rlEnableFramebuffer (t->fbo);
	rlActiveDrawBuffers (2);
	rlDisableFramebuffer ();
	return TRUE;
}

/* The two programs made of the lit library, and the targets. */
static gboolean
ensure_rays (LrgRealtime     *self,
             LrgDepthPrepass *prepass,
             LrgLightSet     *lights)
{
	const gint  w = self->f.width, h = self->f.height;
	const guint format = _lrg_depth_prepass_get_format (prepass);

	if (!self->rays_tried)
	{
		self->rays_tried = TRUE;
		self->surface_shader = lit_program (lrg_light_set_get_vertex_source (), rays_surface_head, "", rays_surface_main);
		self->trace_shader = lit_program (rt_screen_vs, rays_trace_head, LRG_RAY_GLSL LRG_RAY_LIGHT_GLSL, rays_trace_main);
		if (self->trace_shader != NULL)
			self->trace.shader = *(Shader *) grl_shader_get_handle (self->trace_shader);
		g_set_weak_pointer (&self->rays_lights, lights);
	}
	if (self->surface_shader == NULL || self->trace_shader == NULL || get_pass (self, PASS_RESOLVE) == NULL)
		return FALSE;
	if (self->surface.fbo == 0 || self->surface.w != w || self->surface.h != h || self->surface_format != format)
	{
		target_free (&self->surface);
		if (self->surface_depth != 0)
			rlUnloadTexture (self->surface_depth);
		self->surface.fbo = rlLoadFramebuffer ();
		self->surface.tex = rlLoadTexture (NULL, w, h, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
		/* like the prepass's, which is copied into it */
		self->surface_depth = _lrg_depth_texture_new (format, w, h);
		self->surface_format = format;
		rlFramebufferAttach (self->surface.fbo, self->surface.tex, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
		rlFramebufferAttach (self->surface.fbo, self->surface_depth, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
		if (!rlFramebufferComplete (self->surface.fbo))
		{
			rlDisableFramebuffer ();
			target_free (&self->surface);
			/* went with the framebuffer: the id may be another's by now */
			self->surface_depth = 0;
			return FALSE;
		}
		rlDisableFramebuffer ();
		self->surface.w = w;
		self->surface.h = h;
	}
	if (!ensure_ray_target (self, 0, rays_each (self)))
		return FALSE;
	if (rough_rays_each (self) != rays_each (self) && !ensure_ray_target (self, 1, rough_rays_each (self)))
		return FALSE;
	return TRUE;
}

GrlShader *
_lrg_realtime_rays_begin (LrgRealtime     *self,
                          LrgDepthPrepass *prepass,
                          LrgLightSet     *lights)
{
	if (!ON (RAY_TRACING) || self->priming)
		return NULL;
	if (!ensure_rays (self, prepass, lights))
	{
		self->f.why[LRG_RENDER_FEATURE_RAY_TRACING] = self->surface_shader == NULL || self->trace_shader == NULL ? rays_broken :
		                                              "the driver has no room for the images";
		return NULL;
	}
	rlDrawRenderBatchActive ();
	rlEnableFramebuffer (self->surface.fbo);
	rlViewport (0, 0, self->surface.w, self->surface.h);
	rlClearColor (0, 0, 0, 0);
	rlClearScreenBuffers ();
	/* what hides a smooth thing hides it here too */
	(void) _lrg_depth_prepass_copy_depth (prepass, self->surface.fbo, self->surface.w, self->surface.h);
	rlEnableFramebuffer (self->surface.fbo);
	if (!lrg_light_set_bind_shader (lights, self->surface_shader))
		return NULL;
	return self->surface_shader;
}

/* Through a pixel: one unit deep, in the world. */
static void
set_ways (Pass         *p,
          const gchar  *x_name,
          const gchar  *y_name,
          const gchar  *z_name,
          const gfloat *view,
          const gfloat *proj)
{
	gfloat x[3], y[3], z[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		x[k] = view[k * 4] / proj[0];
		y[k] = view[k * 4 + 1] / proj[5];
		z[k] = x[k] * proj[8] + y[k] * proj[9] - view[k * 4 + 2];
	}
	rlSetUniform (loc (p, x_name), x, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniform (loc (p, y_name), y, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniform (loc (p, z_name), z, RL_SHADER_UNIFORM_VEC3, 1);
}

/* @which: 0 the rays of all or of sharp surfaces, 1 those of rough ones. */
static void
set_grid (LrgRealtime *self,
          Pass        *p,
          const gchar *name,
          guint        which)
{
	const guint each = (guint) (which == 0 ? rays_each (self) : rough_rays_each (self));
	/* another pixel of the square each frame, far from the last one */
	const guint at = ON (TEMPORAL_ANTIALIASING) ? self->view->phase * (each * each > 4 ? 7 : 3) % (each * each) : 0;
	const gint  grid[4] = { (gint) each, (gint) (at % each), (gint) (at / each),
	                        rough_rays_each (self) == rays_each (self) ? 0 : (gint) which + 1 };

	rlSetUniform (loc (p, name), grid, RL_SHADER_UNIFORM_IVEC4, 1);
	set_vec4 (p, "size", (gfloat) self->surface.w, (gfloat) self->surface.h,
	          1.0f / (gfloat) self->surface.w, 1.0f / (gfloat) self->surface.h);
}

guint
_lrg_realtime_rays_end (LrgRealtime    *self,
                        LrgRayScene    *scene,
                        LrgLightSet    *lights,
                        LrgScreenLight *out)
{
	enum { RAY_UNIT = 4 };
	View         *v = self->view;
	Pass         *p = &self->trace;
	Target       *t = &v->mirrored[v->now], *old = &v->mirrored[1 - v->now];
	const Target *picture = &v->picture[1 - v->now];
	const gfloat  end = MAX ((gfloat) Q (REFLECTION_ROUGHNESS), 1e-3f);
	const gboolean average = ON (TEMPORAL_ANTIALIASING);
	/* a still looks many times: each time elsewhere */
	const guint   noise = self->still ? self->plans % 64 : _lrg_realtime_noise_frame (self);
	const guint   parts = rough_rays_each (self) == rays_each (self) ? 1 : 2;
	gdouble       inverse[16];
	gfloat        eye[3];
	guint         k;

	state_restore ();
	if (!target_ensure (t, self->f.width, self->f.height, TRUE, FALSE) || !lrg_light_set_bind_shader (lights, self->trace_shader))
		return 0;
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlDisableColorBlend ();
	rlDisableBackfaceCulling ();
	rlEnableShader (p->shader.id);
	set_ways (p, "wayX", "wayY", "wayZ", self->cur_view, self->cur_proj);
	set_ways (p, "oldWayX", "oldWayY", "oldWayZ", v->view, v->proj);
	invert_view (v->view, inverse);
	for (k = 0; k < 3; k++)
		eye[k] = (gfloat) inverse[12 + k];
	rlSetUniform (loc (p, "oldEye"), eye, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniformMatrix (loc (p, "viewProj"), matrix_from_float (self->view_proj));
	rlSetUniformMatrix (loc (p, "trueViewProj"), matrix_from_float (self->true_view_proj));
	rlSetUniformMatrix (loc (p, "prevViewProj"), matrix_from_float (self->prev_view_proj));
	set_vec4 (p, "jitter", self->jitter[0], self->jitter[1], v->jitter[0], v->jitter[1]);
	set_vec4 (p, "march", (gfloat) Q (REFLECTION_DISTANCE), (gfloat) Q (REFLECTION_THICKNESS), (gfloat) Q (REFLECTION_STEPS),
	          Q (RAY_SCREEN) != 0.0 ? 1.0f : 0.0f);
	set_vec4 (p, "limits", MIN ((gfloat) Q (RAY_ROUGHNESS), end), end, (gfloat) Q (RAY_DISTANCE), (gfloat) Q (RAY_BOUNCES));
	set_vec4 (p, "look", 16.0f, MAX (floorf (log2f ((gfloat) MAX (MAX (picture->w, picture->h), 1))) - 3.0f, 0.0f),
	          self->true_proj[5] * 0.5f * (gfloat) self->f.height, (gfloat) noise);
	{
		const gfloat has = v->has_picture ? 1.0f : 0.0f;

		rlSetUniform (loc (p, "hasPicture"), &has, RL_SHADER_UNIFORM_FLOAT, 1);
	}
	set_texture (p, "surfaceMap", 0, self->surface.tex);
	set_texture (p, "velocityMap", 1, v->velocity[v->now].tex);
	set_texture (p, "oldVelocityMap", 2, v->velocity[1 - v->now].tex != 0 ? v->velocity[1 - v->now].tex : v->velocity[v->now].tex);
	set_texture (p, "pictureMap", 3, v->has_picture ? picture->tex : rlGetTextureIdDefault ());
	_lrg_ray_scene_bind (scene, p->shader.id, RAY_UNIT);
	for (k = 0; k < parts; k++)
	{
		rlEnableFramebuffer (self->rays[k].fbo);
		rlViewport (0, 0, self->rays[k].w, self->rays[k].h);
		set_grid (self, p, "grid", k);
		pass_draw (self);
	}
	_lrg_ray_scene_unbind (scene, RAY_UNIT);

	p = pass_begin (self, PASS_RESOLVE, t);
	set_grid (self, p, "grid", 0);
	set_grid (self, p, "grid2", parts - 1);
	set_ways (p, "wayX", "wayY", "wayZ", self->cur_view, self->cur_proj);
	set_vec4 (p, "blend", end, average && v->has_mirrored && old->tex != 0 ? 0.0f : 1.0f, 0.0f, 0.0f);
	set_texture (p, "surfaceMap", 0, self->surface.tex);
	set_texture (p, "colorMap", 1, self->rays[0].tex);
	set_texture (p, "wayMap", 2, self->rays_way[0]);
	set_texture (p, "beforeMap", 3, old->tex != 0 ? old->tex : self->rays[0].tex);
	set_texture (p, "colorMap2", 5, self->rays[parts - 1].tex);
	set_texture (p, "wayMap2", 6, self->rays_way[parts - 1]);
	set_texture (p, "velocityMap", 4, v->velocity[v->now].tex);
	pass_draw (self);
	rlDisableFramebuffer ();
	v->has_mirrored = average;
	self->has_rays = TRUE;
	self->rays_parts = parts;
	if (out->parts & LRG_SCREEN_LIGHT_REFLECTIONS)
	{
		out->color_texture = t->tex;
		out->parts |= LRG_SCREEN_LIGHT_RAYS;
	}
	return 3;
}

void
_lrg_realtime_rays_show (LrgRealtime *self)
{
	Pass *p = pass_begin (self, PASS_SHOW, NULL);

	if (p == NULL)
		return;
	if (!self->has_rays)
	{
		state_restore ();
		rlClearColor (0, 0, 0, 255);
		rlClearScreenBuffers ();
		return;
	}
	set_texture (p, "colorMap", 0, self->rays[0].tex);
	set_texture (p, "wayMap", 1, self->rays_way[0]);
	set_texture (p, "colorMap2", 2, self->rays[self->rays_parts - 1].tex);
	set_texture (p, "wayMap2", 3, self->rays_way[self->rays_parts - 1]);
	pass_draw (self);
}

/* ==========================================================================
 * The effects of the chain
 * ========================================================================== */

typedef void (*StageFunc) (LrgRealtime *rt,
                           guint        source,
                           guint        width,
                           guint        height);

#define LRG_TYPE_REALTIME_STAGE (lrg_realtime_stage_get_type ())
G_DECLARE_FINAL_TYPE (LrgRealtimeStage, lrg_realtime_stage, LRG, REALTIME_STAGE, LrgPostEffect)

/* An effect that is one of our passes. */
struct _LrgRealtimeStage
{
	LrgPostEffect parent_instance;

	LrgRealtime  *rt;
	StageFunc     func;
	const gchar  *name;
};

G_DEFINE_FINAL_TYPE (LrgRealtimeStage, lrg_realtime_stage, LRG_TYPE_POST_EFFECT)

static void
lrg_realtime_stage_apply (LrgPostEffect *effect,
                          guint          source,
                          guint          target,
                          guint          width,
                          guint          height,
                          gfloat         delta)
{
	LrgRealtimeStage *self = LRG_REALTIME_STAGE (effect);
	guint             fbo = rlGetActiveFramebuffer ();

	(void) target;
	(void) delta;
	self->func (self->rt, source, width, height);
	lrg_post_effect_bind_framebuffer (fbo, width, height);
	rlDisableColorBlend ();
}

static const gchar *
lrg_realtime_stage_get_name (LrgPostEffect *effect)
{
	return LRG_REALTIME_STAGE (effect)->name;
}

static void
lrg_realtime_stage_class_init (LrgRealtimeStageClass *klass)
{
	LRG_POST_EFFECT_CLASS (klass)->apply = lrg_realtime_stage_apply;
	LRG_POST_EFFECT_CLASS (klass)->get_name = lrg_realtime_stage_get_name;
}

static void
lrg_realtime_stage_init (LrgRealtimeStage *self)
{
	(void) self;
}

static LrgPostEffect *
stage_new (LrgRealtime *rt,
           StageFunc    func,
           const gchar *name)
{
	LrgRealtimeStage *self = (LrgRealtimeStage *) g_object_new (LRG_TYPE_REALTIME_STAGE, NULL);

	self->rt = rt;
	self->func = func;
	self->name = name;
	return LRG_POST_EFFECT (self);
}

/* The bound target again after our own were. */
static void
bind_output (guint fbo,
             guint width,
             guint height)
{
	rlEnableFramebuffer (fbo);
	rlViewport (0, 0, (gint) width, (gint) height);
}

static void
copy_through (LrgRealtime *self,
              guint        source)
{
	Pass *p = pass_begin (self, PASS_COPY, NULL);

	set_texture (p, "sourceMap", 0, source);
	pass_draw (self);
}

static void
stage_motion (LrgRealtime *self,
              guint        source,
              guint        width,
              guint        height)
{
	View  *v = self->view;
	guint  fbo = rlGetActiveFramebuffer ();
	guint  velocity = v->velocity[v->now].tex;
	/* the longest way: a tile of the velocity texture each */
	gfloat longest = MAX ((gfloat) height * 0.05f, 4.0f);
	gint   tile = CLAMP ((gint) ceilf (longest * (gfloat) self->f.height / (gfloat) height), 2, 64);
	gint   tw = (self->f.width + tile - 1) / tile, th = (self->f.height + tile - 1) / tile;
	gfloat wx = (gfloat) width * self->f.shutter, wy = (gfloat) height * self->f.shutter;
	Pass  *p;

	if (velocity == 0 || !target_ensure (&self->tiles[0], tw, th, FALSE, FALSE) ||
	    !target_ensure (&self->tiles[1], tw, th, FALSE, FALSE) ||
	    (p = pass_begin (self, PASS_TILE, &self->tiles[0])) == NULL)
	{
		bind_output (fbo, width, height);
		copy_through (self, source);
		return;
	}
	set_vec4 (p, "way", wx, wy, longest, (gfloat) tile);
	set_texture (p, "velocityMap", 0, velocity);
	pass_draw (self);
	p = pass_begin (self, PASS_AROUND, &self->tiles[1]);
	if (p != NULL)
	{
		set_texture (p, "tileMap", 0, self->tiles[0].tex);
		pass_draw (self);
	}
	bind_output (fbo, width, height);
	p = pass_begin (self, PASS_MOTION, NULL);
	if (p == NULL)
	{
		copy_through (self, source);
		return;
	}
	set_vec4 (p, "way", wx, wy, longest, (gfloat) tile);
	set_vec4 (p, "outSize", (gfloat) width, (gfloat) height, 1.0f / (gfloat) width, 1.0f / (gfloat) height);
	set_vec2 (p, "taps", (gfloat) Q (MOTION_BLUR_SAMPLES), (gfloat) _lrg_realtime_noise_frame (self));
	set_texture (p, "sourceMap", 0, source);
	set_texture (p, "velocityMap", 1, velocity);
	set_texture (p, "tileMap", 2, self->tiles[1].tex);
	pass_draw (self);
}

/* Whether the measured exposure counts. */
static gboolean
is_metered (LrgRealtime *self)
{
	return self->meter->has_exposure && Q (AUTO_EXPOSURE) != 0.0;
}

static void
stage_expose (LrgRealtime *self,
              guint        source,
              guint        width,
              guint        height)
{
	guint meter = is_metered (self) ? self->meter->exposure[self->meter->now].tex : 0;
	Pass *p = pass_begin (self, PASS_EXPOSE, NULL);

	(void) width;
	(void) height;
	set_vec2 (p, "stops", self->f.exposure, meter != 0 ? 1.0f : 0.0f);
	set_texture (p, "sourceMap", 0, source);
	set_texture (p, "meterMap", 1, meter != 0 ? meter : rlGetTextureIdDefault ());
	pass_draw (self);
}

/* Measures @picture (with mipmaps) and lets the exposure follow. */
static void
measure (LrgRealtime  *self,
         const Target *picture)
{
	View   *v = self->view;
	Target *t = &v->exposure[v->now];
	Target *old = &v->exposure[1 - v->now];
	gfloat  dt = CLAMP (self->frame_time, 0.0f, 0.25f);
	gfloat  lo = (gfloat) Q (MIN_EXPOSURE), hi = (gfloat) Q (MAX_EXPOSURE);
	Pass   *p;

	if (!target_ensure (t, 1, 1, FALSE, FALSE) || !target_ensure (old, 1, 1, FALSE, FALSE) ||
	    (p = pass_begin (self, PASS_METER, t)) == NULL)
		return;
	set_vec4 (p, "meter", MAX (log2f ((gfloat) picture->h / 24.0f), 0.0f), v->has_exposure ? 0.0f : 1.0f,
	          1.0f - expf (-dt * (gfloat) Q (ADAPTATION_TO_LIGHT)), 1.0f - expf (-dt * (gfloat) Q (ADAPTATION_TO_DARK)));
	set_vec2 (p, "bounds", MIN (lo, hi), MAX (lo, hi));
	set_texture (p, "sourceMap", 0, picture->tex);
	set_texture (p, "beforeMap", 1, old->tex);
	pass_draw (self);
	v->has_exposure = TRUE;
}

/* A still draws many times: it keeps the exposure it finds. */
static void
keep_exposure (View *v)
{
	Target t = v->exposure[v->now];

	v->exposure[v->now] = v->exposure[1 - v->now];
	v->exposure[1 - v->now] = t;
}

void
_lrg_realtime_keep_solid (LrgRealtime *self,
                          guint        fbo)
{
	gint w = self->f.width, h = self->f.height;

	if (self->has_solid || self->priming || !ON (TEMPORAL_ANTIALIASING) ||
	    !target_ensure (&self->solid, w, h, FALSE, FALSE))
		return;
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, fbo);
	rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->solid.fbo);
	rlBlitFramebuffer (0, 0, w, h, 0, 0, w, h, RT_GL_COLOR_BUFFER_BIT);
	self->has_solid = TRUE;
}

guint
_lrg_realtime_glass_behind (LrgRealtime *self,
                            guint        fbo,
                            const gint  *rect,
                            gboolean     blurred,
                            gint        *levels)
{
	gint w = self->f.width, h = self->f.height;

	if (!target_ensure (&self->behind, w, h, TRUE, FALSE))
		return 0;
	if (rect != NULL && rect[2] > rect[0] && rect[3] > rect[1])
	{
		rlBindFramebuffer (RL_READ_FRAMEBUFFER, fbo);
		rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->behind.fbo);
		/* raylib hands these on as corners */
		rlBlitFramebuffer (rect[0], rect[1], rect[2], rect[3],
		                   rect[0], rect[1], rect[2], rect[3], RT_GL_COLOR_BUFFER_BIT);
		if (blurred)
			target_mipmaps (self, &self->behind);
		rlTextureParameters (self->behind.tex, RL_TEXTURE_MIN_FILTER,
		                     blurred ? RL_TEXTURE_FILTER_MIP_LINEAR : RL_TEXTURE_FILTER_LINEAR);
	}
	*levels = blurred ? MAX ((gint) log2f ((gfloat) MAX (MIN (w, h), 1)) - 2, 0) : 0;
	return self->behind.tex;
}

/* Where the things drawn after _keep_solid() changed the scene. */
static void
find_changed (LrgRealtime *self,
              guint        color_texture)
{
	View   *v = self->view;
	Target *t = &v->changed[v->now];
	Pass   *p;

	v->has_changed[v->now] = FALSE;
	if (!self->has_solid)
		return;
	self->has_solid = FALSE;
	if (self->solid.w != self->f.width || self->solid.h != self->f.height ||
	    !target_ensure (t, self->f.width, self->f.height, TRUE, FALSE) ||
	    (p = pass_begin (self, PASS_CHANGED, t)) == NULL)
		return;
	set_texture (p, "sourceMap", 0, color_texture);
	set_texture (p, "solidMap", 1, self->solid.tex);
	pass_draw (self);
	v->has_changed[v->now] = TRUE;
}

guint
_lrg_realtime_resolve (LrgRealtime *self,
                       guint        color_texture)
{
	View    *v = self->view;
	gboolean average = ON (TEMPORAL_ANTIALIASING) && !self->priming;
	gboolean keep = average || self->f.history || ON (AUTO_EXPOSURE) || self->priming;
	gint     w = average ? self->f.out_width : self->f.width, h = average ? self->f.out_height : self->f.height;
	Target  *t = &v->picture[v->now];
	Target  *old = &v->picture[1 - v->now];
	Pass    *p = NULL;

	if (!keep)
	{
		memcpy (v->view, self->cur_view, sizeof v->view);
		memcpy (v->proj, self->true_proj, sizeof v->proj);
		v->has_velocity = self->f.velocity;
		v->has_camera = TRUE;
		v->has_picture = v->has_average = FALSE;
		if (v->has_exposure)
			keep_exposure (v);
		return color_texture;
	}
	if (!target_ensure (t, w, h, TRUE, TRUE))
		return color_texture;
	if (average)
	{
		find_changed (self, color_texture);
		p = pass_begin (self, PASS_TEMPORAL, t);
	}
	if (p != NULL)
	{
		gboolean fresh = !v->has_average || !v->has_velocity || old->tex == 0;

		set_vec4 (p, "size", (gfloat) self->f.width, (gfloat) self->f.height,
		          1.0f / (gfloat) self->f.width, 1.0f / (gfloat) self->f.height);
		set_vec4 (p, "outSize", (gfloat) w, (gfloat) h, 1.0f / (gfloat) w, 1.0f / (gfloat) h);
		set_vec4 (p, "blend", self->jitter[0], self->jitter[1], (gfloat) Q (TEMPORAL_BLEND), fresh ? 1.0f : 0.0f);
		set_texture (p, "sourceMap", 0, color_texture);
		set_texture (p, "velocityMap", 1, v->velocity[v->now].tex);
		set_texture (p, "beforeMap", 2, old->tex != 0 ? old->tex : color_texture);
		set_texture (p, "oldVelocityMap", 3, v->velocity[1 - v->now].tex);
		set_vec2 (p, "changed", v->has_changed[v->now] ? 1.0f : 0.0f, v->has_changed[1 - v->now] ? 1.0f : 0.0f);
		set_texture (p, "changedMap", 4, v->has_changed[v->now] ? v->changed[v->now].tex : rlGetTextureIdDefault ());
		set_texture (p, "oldChangedMap", 5,
		             v->has_changed[1 - v->now] ? v->changed[1 - v->now].tex : rlGetTextureIdDefault ());
		pass_draw (self);
	}
	else
	{
		p = pass_begin (self, PASS_COPY, t);
		set_texture (p, "sourceMap", 0, color_texture);
		pass_draw (self);
	}
	/* a texture that asks for mipmaps it does not have reads black */
	if (self->f.history || ON (AUTO_EXPOSURE))
		target_mipmaps (self, t);
	rlTextureParameters (t->tex, RL_TEXTURE_MIN_FILTER, self->f.history || ON (AUTO_EXPOSURE)
	                                                    ? RL_TEXTURE_FILTER_MIP_LINEAR : RL_TEXTURE_FILTER_LINEAR);
	if (ON (AUTO_EXPOSURE))
		measure (self, t);
	else if (v->has_exposure)
		keep_exposure (v);
	rlDisableFramebuffer ();

	memcpy (v->view, self->cur_view, sizeof v->view);
	memcpy (v->proj, self->true_proj, sizeof v->proj);
	v->has_camera = v->has_picture = TRUE;
	v->has_average = average;
	v->has_velocity = self->f.velocity;
	return t->tex;
}

/* Makes the chain of our effects, in the order light takes through a
 * camera. */
static void
ensure_chain (LrgRealtime *self)
{
	gint priority = 0;

	if (self->chain != NULL)
		return;
	self->chain = lrg_post_processor_new (1, 1);
	lrg_post_processor_set_hdr (self->chain, TRUE);
	self->dof = lrg_depth_of_field_new ();
	self->motion = stage_new (self, stage_motion, "motion-blur");
	self->expose = stage_new (self, stage_expose, "exposure");
	self->bloom = lrg_bloom_new ();
	self->tonemap = lrg_tonemap_new ();
	self->sharpen = lrg_sharpen_new ();
	self->fxaa = lrg_fxaa_new ();
#define ADD(effect) \
	lrg_post_effect_set_priority (LRG_POST_EFFECT (effect), priority++); \
	lrg_post_processor_add_effect (self->chain, LRG_POST_EFFECT (effect)); \
	g_object_unref (effect)
	ADD (self->dof);
	ADD (self->motion);
	ADD (self->expose);
	ADD (self->bloom);
	ADD (self->tonemap);
	ADD (self->sharpen);
	ADD (self->fxaa);
#undef ADD
}

static void
enable (gpointer effect,
        gboolean on)
{
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (effect), on);
}

guint
_lrg_realtime_finish (LrgRealtime *self,
                      guint        picture,
                      guint        depth_texture)
{
	gboolean dof = ON (DEPTH_OF_FIELD) && depth_texture != 0 && self->f.lens;

	ensure_chain (self);
	enable (self->dof, dof);
	enable (self->motion, ON (MOTION_BLUR));
	enable (self->expose, self->f.exposure != 0.0f || is_metered (self));
	enable (self->bloom, ON (BLOOM));
	enable (self->tonemap, ON (TONE_MAP));
	enable (self->sharpen, Q (SHARPEN) > 0.0 && ON (TEMPORAL_ANTIALIASING));
	enable (self->fxaa, Q (FXAA) != 0.0 && !ON (TEMPORAL_ANTIALIASING));
	if (dof)
	{
		const LrgCameraShot *s = &self->f.shot;

		lrg_depth_of_field_set_focus_distance (self->dof, s->focus_distance);
		lrg_depth_of_field_set_aperture (self->dof, s->f_number);
		lrg_depth_of_field_set_sensor_height (self->dof, s->picture_height);
		lrg_depth_of_field_set_meters_per_unit (self->dof, s->meters_per_unit);
		/* the property ends at f/64 and f/0.5: the rest into the strength */
		lrg_depth_of_field_set_strength (self->dof, lrg_depth_of_field_get_aperture (self->dof) / s->f_number);
		/* a wide lens close up blurs over a tenth of the picture; the low
		 * tiers have too few taps to fill that */
		lrg_depth_of_field_set_max_blur (self->dof, Q (EFFECT_QUALITY) >= LRG_POST_QUALITY_HIGH ? 128.0f : 64.0f);
		lrg_post_effect_set_quality_tier (LRG_POST_EFFECT (self->dof), (LrgPostQuality) (gint) Q (EFFECT_QUALITY));
	}
	if (ON (BLOOM))
	{
		lrg_bloom_set_intensity (self->bloom, (gfloat) Q (BLOOM));
		lrg_bloom_set_threshold (self->bloom, (gfloat) Q (BLOOM_THRESHOLD));
		lrg_bloom_set_streaks (self->bloom, (gfloat) Q (LIGHT_STREAKS));
		lrg_post_effect_set_quality_tier (LRG_POST_EFFECT (self->bloom), (LrgPostQuality) (gint) Q (EFFECT_QUALITY));
	}
	if (ON (TONE_MAP))
		lrg_tonemap_set_operator (self->tonemap, (LrgTonemapOperator) (gint) Q (TONE_MAP));
	lrg_sharpen_set_sharpness (self->sharpen, (gfloat) Q (SHARPEN));

	lrg_post_processor_resize (self->chain, (guint) self->f.out_width, (guint) self->f.out_height);
	lrg_post_processor_set_scene_depth (self->chain, dof ? depth_texture : 0, self->true_proj, (guint) self->f.out_height);
	picture = lrg_post_processor_process (self->chain, picture, self->frame_time);
	lrg_post_processor_set_scene_depth (self->chain, 0, NULL, 0);
	return picture;
}

gfloat
_lrg_realtime_read_exposure (LrgRealtime *self)
{
	View    *v = self->view;
	guint16 *half;
	gfloat   out = 0.0f;

	/* GLES reads every texture back as 8-bit: there only what was asked for */
	if (!v->has_exposure || Q (AUTO_EXPOSURE) == 0.0 || v->exposure[v->now].tex == 0 || !IsWindowReady () ||
	    (rlGetVersion () != RL_OPENGL_33 && rlGetVersion () != RL_OPENGL_43))
		return self->f.exposure;
	half = (guint16 *) rlReadTexturePixels (v->exposure[v->now].tex, 1, 1, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
	if (half != NULL)
	{
		gint   e = (half[0] >> 10) & 31;
		gfloat m = (gfloat) (half[0] & 1023) / 1024.0f;

		out = e == 0 ? ldexpf (m, -14) : ldexpf (1.0f + m, e - 15);
		if (half[0] & 0x8000)
			out = -out;
		MemFree (half);
	}
	return out + self->f.exposure;
}
