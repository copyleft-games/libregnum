/* lrg-gpu-compute.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGpuCompute: compute shaders over functions loaded while the program
 * runs.  raylib is built for OpenGL 3.3, whose loader has none of them, and
 * asks for a 3.3 core context; Mesa, NVIDIA and AMD answer with the newest
 * core context they have.  The version of the context is asked, not the
 * addresses: some loaders hand out addresses for functions that do not work.
 */

#include "config.h"

#include <string.h>
#include <gmodule.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-gpu-compute.h"
#include "lrg-gpu-thread-private.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_GRAPHICS
#include "../lrg-log.h"

/* ==========================================================================
 * GL
 * ========================================================================== */

#define GL_NO_ERROR_                     0
#define GL_OUT_OF_MEMORY_                0x0505
#define GL_RENDERER_                     0x1F01
#define GL_VERSION_                      0x1F02
#define GL_MAJOR_VERSION_                0x821B
#define GL_MINOR_VERSION_                0x821C
#define GL_COMPUTE_SHADER_               0x91B9
#define GL_COMPILE_STATUS_               0x8B81
#define GL_LINK_STATUS_                  0x8B82
#define GL_INFO_LOG_LENGTH_              0x8B84
#define GL_SHADER_STORAGE_BUFFER_        0x90D2
#define GL_DISPATCH_INDIRECT_BUFFER_     0x90EE
#define GL_COPY_READ_BUFFER_             0x8F36
#define GL_COPY_WRITE_BUFFER_            0x8F37
#define GL_DYNAMIC_COPY_                 0x88EA
#define GL_STREAM_READ_                  0x88E1
#define GL_MAP_READ_BIT_                 0x0001
#define GL_MAX_SHADER_STORAGE_BLOCK_SIZE_ 0x90DE
#define GL_MAX_3D_TEXTURE_SIZE_          0x8073
#define GL_MAX_COMPUTE_WORK_GROUP_COUNT_ 0x91BE
#define GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS_ 0x90DB
#define GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS_ 0x90DD
#define GL_SYNC_GPU_COMMANDS_COMPLETE_   0x9117
#define GL_ALREADY_SIGNALED_             0x911A
#define GL_CONDITION_SATISFIED_          0x911C
#define GL_WAIT_FAILED_                  0x911D
#define GL_SYNC_FLUSH_COMMANDS_BIT_      0x0001
#define GL_TIMESTAMP_                    0x8E28
#define GL_QUERY_RESULT_                 0x8866
#define GL_QUERY_RESULT_AVAILABLE_       0x8867
#define GL_TEXTURE_3D_                   0x806F
#define GL_TEXTURE0_                     0x84C0
#define GL_TEXTURE_MAG_FILTER_           0x2800
#define GL_TEXTURE_MIN_FILTER_           0x2801
#define GL_TEXTURE_WRAP_S_               0x2802
#define GL_TEXTURE_WRAP_T_               0x2803
#define GL_TEXTURE_WRAP_R_               0x8072
#define GL_CLAMP_TO_EDGE_                0x812F
#define GL_NEAREST_                      0x2600
#define GL_LINEAR_                       0x2601
#define GL_READ_WRITE_                   0x88BA
#define GL_READ_ONLY_                    0x88B8
#define GL_WRITE_ONLY_                   0x88B9
#define GL_UNPACK_ALIGNMENT_             0x0CF5
#define GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT_ 0x00000001
#define GL_TEXTURE_FETCH_BARRIER_BIT_    0x00000008
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT_ 0x00000020
#define GL_COMMAND_BARRIER_BIT_          0x00000040
#define GL_BUFFER_UPDATE_BARRIER_BIT_    0x00000200
#define GL_SHADER_STORAGE_BARRIER_BIT_   0x00002000

typedef struct
{
	const guint8 *(*GetString) (guint name);
	guint (*GetError) (void);
	void (*GetIntegerv) (guint name, gint *out);
	void (*GetInteger64v) (guint name, gint64 *out);
	void (*GetIntegeri_v) (guint name, guint index, gint *out);
	guint (*CreateShader) (guint type);
	void (*ShaderSource) (guint shader, gint n, const gchar *const *text, const gint *lengths);
	void (*CompileShader) (guint shader);
	void (*GetShaderiv) (guint shader, guint name, gint *out);
	void (*GetShaderInfoLog) (guint shader, gint size, gint *length, gchar *log);
	void (*DeleteShader) (guint shader);
	guint (*CreateProgram) (void);
	void (*AttachShader) (guint program, guint shader);
	void (*LinkProgram) (guint program);
	void (*GetProgramiv) (guint program, guint name, gint *out);
	void (*GetProgramInfoLog) (guint program, gint size, gint *length, gchar *log);
	void (*DeleteProgram) (guint program);
	void (*UseProgram) (guint program);
	gint (*GetUniformLocation) (guint program, const gchar *name);
	void (*ProgramUniform1iv) (guint program, gint at, gint n, const gint *v);
	void (*ProgramUniform2iv) (guint program, gint at, gint n, const gint *v);
	void (*ProgramUniform3iv) (guint program, gint at, gint n, const gint *v);
	void (*ProgramUniform4iv) (guint program, gint at, gint n, const gint *v);
	void (*ProgramUniform1fv) (guint program, gint at, gint n, const gfloat *v);
	void (*ProgramUniform2fv) (guint program, gint at, gint n, const gfloat *v);
	void (*ProgramUniform3fv) (guint program, gint at, gint n, const gfloat *v);
	void (*ProgramUniform4fv) (guint program, gint at, gint n, const gfloat *v);
	void (*DispatchCompute) (guint x, guint y, guint z);
	void (*DispatchComputeIndirect) (gssize offset);
	void (*MemoryBarrier) (guint bits);
	void (*GenBuffers) (gint n, guint *ids);
	void (*DeleteBuffers) (gint n, const guint *ids);
	void (*BindBuffer) (guint target, guint id);
	void (*BindBufferBase) (guint target, guint index, guint id);
	void (*BufferData) (guint target, gssize size, gconstpointer data, guint usage);
	void (*BufferSubData) (guint target, gssize offset, gssize size, gconstpointer data);
	void (*CopyBufferSubData) (guint from, guint to, gssize read, gssize write, gssize size);
	gpointer (*MapBufferRange) (guint target, gssize offset, gssize size, guint access);
	guint8 (*UnmapBuffer) (guint target);
	gpointer (*FenceSync) (guint condition, guint flags);
	guint (*ClientWaitSync) (gpointer sync, guint flags, guint64 timeout);
	void (*DeleteSync) (gpointer sync);
	void (*Flush) (void);
	void (*Finish) (void);
	void (*GenTextures) (gint n, guint *ids);
	void (*DeleteTextures) (gint n, const guint *ids);
	void (*BindTexture) (guint target, guint id);
	void (*ActiveTexture) (guint unit);
	void (*TexParameteri) (guint target, guint name, gint value);
	void (*TexStorage3D) (guint target, gint levels, guint format, gint w, gint h, gint d);
	void (*TexSubImage3D) (guint target, gint level, gint x, gint y, gint z, gint w, gint h, gint d, guint format,
	                       guint type, gconstpointer data);
	void (*PixelStorei) (guint name, gint value);
	void (*BindImageTexture) (guint unit, guint texture, gint level, guint8 layered, gint layer, guint access,
	                          guint format);
	/* only for timing; missing in most of OpenGL ES */
	void (*GenQueries) (gint n, guint *ids);
	void (*DeleteQueries) (gint n, const guint *ids);
	void (*QueryCounter) (guint id, guint target);
	void (*GetQueryObjectuiv) (guint id, guint name, guint *out);
	void (*GetQueryObjectui64v) (guint id, guint name, guint64 *out);
} ComputeGl;

typedef gpointer (*GlLoader) (const gchar *name);

static gpointer
window_loader (const gchar *name)
{
	return (gpointer) rlGetProcAddress (name);
}

#define LOAD(gl, load, field) ((gl)->field = (__typeof__ ((gl)->field)) load ("gl" #field))

/* What every context has: enough to ask for its version. */
static gboolean
load_first (ComputeGl *gl,
            GlLoader   load)
{
	LOAD (gl, load, GetString);
	LOAD (gl, load, GetError);
	LOAD (gl, load, GetIntegerv);
	return gl->GetString != NULL && gl->GetError != NULL && gl->GetIntegerv != NULL;
}

#define NEED(field) \
	do { \
		if (LOAD (gl, load, field) == NULL && *missing == NULL) \
			*missing = "gl" #field; \
	} while (0)

static gboolean
load_rest (ComputeGl    *gl,
           GlLoader      load,
           const gchar **missing)
{
	*missing = NULL;
	NEED (GetInteger64v);
	NEED (GetIntegeri_v);
	NEED (CreateShader);
	NEED (ShaderSource);
	NEED (CompileShader);
	NEED (GetShaderiv);
	NEED (GetShaderInfoLog);
	NEED (DeleteShader);
	NEED (CreateProgram);
	NEED (AttachShader);
	NEED (LinkProgram);
	NEED (GetProgramiv);
	NEED (GetProgramInfoLog);
	NEED (DeleteProgram);
	NEED (UseProgram);
	NEED (GetUniformLocation);
	NEED (ProgramUniform1iv);
	NEED (ProgramUniform2iv);
	NEED (ProgramUniform3iv);
	NEED (ProgramUniform4iv);
	NEED (ProgramUniform1fv);
	NEED (ProgramUniform2fv);
	NEED (ProgramUniform3fv);
	NEED (ProgramUniform4fv);
	NEED (DispatchCompute);
	NEED (DispatchComputeIndirect);
	NEED (MemoryBarrier);
	NEED (GenBuffers);
	NEED (DeleteBuffers);
	NEED (BindBuffer);
	NEED (BindBufferBase);
	NEED (BufferData);
	NEED (BufferSubData);
	NEED (CopyBufferSubData);
	NEED (MapBufferRange);
	NEED (UnmapBuffer);
	NEED (FenceSync);
	NEED (ClientWaitSync);
	NEED (DeleteSync);
	NEED (Flush);
	NEED (Finish);
	NEED (GenTextures);
	NEED (DeleteTextures);
	NEED (BindTexture);
	NEED (ActiveTexture);
	NEED (TexParameteri);
	NEED (TexStorage3D);
	NEED (TexSubImage3D);
	NEED (PixelStorei);
	NEED (BindImageTexture);
	LOAD (gl, load, GenQueries);
	LOAD (gl, load, DeleteQueries);
	LOAD (gl, load, GetQueryObjectuiv);
	LOAD (gl, load, QueryCounter);
	LOAD (gl, load, GetQueryObjectui64v);
	return *missing == NULL;
}

/* Errors other code left behind are not ours. */
static void
drop_errors (const ComputeGl *gl)
{
	guint i;

	for (i = 0; i < 16u && gl->GetError () != GL_NO_ERROR_; i++)
		;
}

/* ==========================================================================
 * EGL, for a context without a window
 * ========================================================================== */

#define EGL_NONE_                      0x3038
#define EGL_OPENGL_API_                0x30A2
#define EGL_OPENGL_ES_API_             0x30A0
#define EGL_RENDERABLE_TYPE_           0x3040
#define EGL_OPENGL_BIT_                0x0008
#define EGL_OPENGL_ES3_BIT_            0x0040
#define EGL_SURFACE_TYPE_              0x3033
#define EGL_PBUFFER_BIT_               0x0001
#define EGL_CONTEXT_MAJOR_VERSION_     0x3098
#define EGL_CONTEXT_MINOR_VERSION_     0x30FB
#define EGL_CONTEXT_PROFILE_MASK_      0x30FD
#define EGL_CONTEXT_CORE_PROFILE_BIT_  0x00000001
#define EGL_PLATFORM_SURFACELESS_      0x31DD
#define EGL_EXTENSIONS_                0x3055
#define EGL_WIDTH_                     0x3057
#define EGL_HEIGHT_                    0x3056

typedef struct
{
	GModule  *module;       /* never closed: drivers do not like that */
	gpointer (*GetProcAddress) (const gchar *name);
	gpointer (*GetDisplay) (gpointer native);
	guint (*Initialize) (gpointer dpy, gint *major, gint *minor);
	guint (*BindAPI) (guint api);
	guint (*ChooseConfig) (gpointer dpy, const gint *attribs, gpointer *configs, gint size, gint *n);
	gpointer (*CreateContext) (gpointer dpy, gpointer config, gpointer share, const gint *attribs);
	guint (*DestroyContext) (gpointer dpy, gpointer context);
	gpointer (*CreatePbufferSurface) (gpointer dpy, gpointer config, const gint *attribs);
	guint (*DestroySurface) (gpointer dpy, gpointer surface);
	guint (*MakeCurrent) (gpointer dpy, gpointer draw, gpointer read, gpointer context);
	gpointer (*GetCurrentContext) (void);
	const gchar *(*QueryString) (gpointer dpy, gint name);
	gpointer (*GetPlatformDisplay) (guint platform, gpointer native, const gint *attribs);
} Egl;

static Egl egl;

static gpointer
egl_loader (const gchar *name)
{
	return egl.GetProcAddress (name);
}

#if !defined(G_OS_WIN32) && !defined(__APPLE__)
static gboolean
egl_symbol (const gchar *name,
            gpointer     where)
{
	return g_module_symbol (egl.module, name, (gpointer *) where) && *(gpointer *) where != NULL;
}
#endif

static gboolean
egl_load (void)
{
	static gsize    once = 0;
	static gboolean ok = FALSE;

	if (g_once_init_enter (&once))
	{
#if defined(G_OS_WIN32) || defined(__APPLE__)
		ok = FALSE;
#else
		egl.module = g_module_open ("libEGL.so.1", G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
		if (egl.module == NULL)
			egl.module = g_module_open ("libEGL.so", G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
		ok = egl.module != NULL && egl_symbol ("eglGetProcAddress", &egl.GetProcAddress)
		     && egl_symbol ("eglGetDisplay", &egl.GetDisplay) && egl_symbol ("eglInitialize", &egl.Initialize)
		     && egl_symbol ("eglBindAPI", &egl.BindAPI) && egl_symbol ("eglChooseConfig", &egl.ChooseConfig)
		     && egl_symbol ("eglCreateContext", &egl.CreateContext)
		     && egl_symbol ("eglDestroyContext", &egl.DestroyContext)
		     && egl_symbol ("eglCreatePbufferSurface", &egl.CreatePbufferSurface)
		     && egl_symbol ("eglDestroySurface", &egl.DestroySurface)
		     && egl_symbol ("eglMakeCurrent", &egl.MakeCurrent)
		     && egl_symbol ("eglGetCurrentContext", &egl.GetCurrentContext)
		     && egl_symbol ("eglQueryString", &egl.QueryString);
		if (ok)
			egl.GetPlatformDisplay = (__typeof__ (egl.GetPlatformDisplay)) egl.GetProcAddress ("eglGetPlatformDisplayEXT");
#endif
		g_once_init_leave (&once, 1);
	}
	return ok;
}

/* ==========================================================================
 * Objects
 * ========================================================================== */

#define TIMER_SLOTS 8

typedef struct
{
	guint    ids[TIMER_SLOTS][2];
	gboolean waiting[TIMER_SLOTS];
	guint    next;
	gint     open;          /* the slot between begin and end, or -1 */
	gdouble  ms;
} Timer;

struct _LrgGpuCompute
{
	GObject      parent_instance;

	ComputeGl    gl;
	GThread     *thread;
	gboolean     es;
	gint         major;
	gint         minor;
	gchar       *renderer;
	gint64       max_buffer;
	gint         max_texture;
	gint         max_buffers;
	gint         max_groups[3];
	gboolean     can_time;
	gboolean     timing;
	guint        mark_program;
	guint        marks[2];
	GHashTable  *timers;    /* name -> Timer */
	GQueue       asked;     /* LrgGpuReadback, not owned, without a fence yet */
	gconstpointer window;   /* whose context it is, of _lrg_gpu_window_context() */
	/* without a window */
	gpointer     display;
	gpointer     context;
	gpointer     surface;
};

struct _LrgGpuProgram
{
	GObject        parent_instance;
	LrgGpuCompute *compute;
	guint          id;
	GHashTable    *uniforms;    /* name -> location + 1 */
};

struct _LrgGpuBuffer
{
	GObject        parent_instance;
	LrgGpuCompute *compute;
	guint          id;
	gsize          size;
};

/* One for all copies that were asked for before it. */
typedef struct
{
	guint    refs;
	gpointer sync;          /* NULL once the card has been there */
} Fence;

struct _LrgGpuReadback
{
	GObject        parent_instance;
	LrgGpuCompute *compute;
	guint          id;          /* memory the processor sees */
	gsize          size;
	Fence         *fence;
	GBytes        *bytes;
	gboolean       failed;
};

struct _LrgGpuTexture3D
{
	GObject           parent_instance;
	LrgGpuCompute    *compute;
	guint             id;
	LrgGpuTexelFormat format;
	guint             size[3];
};

G_DEFINE_FINAL_TYPE (LrgGpuCompute, lrg_gpu_compute, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE (LrgGpuProgram, lrg_gpu_program, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE (LrgGpuBuffer, lrg_gpu_buffer, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE (LrgGpuReadback, lrg_gpu_readback, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE (LrgGpuTexture3D, lrg_gpu_texture3d, G_TYPE_OBJECT)

GQuark
lrg_gpu_compute_error_quark (void)
{
	return g_quark_from_static_string ("lrg-gpu-compute-error-quark");
}

GType
lrg_gpu_compute_error_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GEnumValue values[] = {
			{ LRG_GPU_COMPUTE_ERROR_NO_CONTEXT, "LRG_GPU_COMPUTE_ERROR_NO_CONTEXT", "no-context" },
			{ LRG_GPU_COMPUTE_ERROR_UNSUPPORTED, "LRG_GPU_COMPUTE_ERROR_UNSUPPORTED", "unsupported" },
			{ LRG_GPU_COMPUTE_ERROR_COMPILE, "LRG_GPU_COMPUTE_ERROR_COMPILE", "compile" },
			{ LRG_GPU_COMPUTE_ERROR_LIMIT, "LRG_GPU_COMPUTE_ERROR_LIMIT", "limit" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgGpuComputeError", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

GType
lrg_gpu_barrier_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GFlagsValue values[] = {
			{ LRG_GPU_BARRIER_STORAGE, "LRG_GPU_BARRIER_STORAGE", "storage" },
			{ LRG_GPU_BARRIER_IMAGE, "LRG_GPU_BARRIER_IMAGE", "image" },
			{ LRG_GPU_BARRIER_TEXTURE, "LRG_GPU_BARRIER_TEXTURE", "texture" },
			{ LRG_GPU_BARRIER_TRANSFER, "LRG_GPU_BARRIER_TRANSFER", "transfer" },
			{ LRG_GPU_BARRIER_VERTEX, "LRG_GPU_BARRIER_VERTEX", "vertex" },
			{ 0, NULL, NULL }
		};
		GType t = g_flags_register_static ("LrgGpuBarrier", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

GType
lrg_gpu_texel_format_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GEnumValue values[] = {
			{ LRG_GPU_TEXEL_R32F, "LRG_GPU_TEXEL_R32F", "r32f" },
			{ LRG_GPU_TEXEL_RGBA16F, "LRG_GPU_TEXEL_RGBA16F", "rgba16f" },
			{ LRG_GPU_TEXEL_RGBA32F, "LRG_GPU_TEXEL_RGBA32F", "rgba32f" },
			{ LRG_GPU_TEXEL_RGBA8, "LRG_GPU_TEXEL_RGBA8", "rgba8" },
			{ LRG_GPU_TEXEL_R32UI, "LRG_GPU_TEXEL_R32UI", "r32ui" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgGpuTexelFormat", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

/* Whether GL may be called for @self: its context is there and this is its
 * thread. */
static gboolean
usable (LrgGpuCompute *self)
{
	if (self->thread != g_thread_self ())
		return FALSE;
	if (self->context != NULL)
		return egl.GetCurrentContext () == self->context;
	/* names of a window that was closed mean something else in the next */
	return self->window != NULL && _lrg_gpu_window_context () == self->window;
}

#define RETURN_IF_UNUSABLE(self, ...) \
	do { \
		if (!usable (self)) \
		{ \
			g_critical ("%s: the GL context is gone, or this is not its thread", G_STRFUNC); \
			return __VA_ARGS__; \
		} \
	} while (0)

static void
timer_free (gpointer data)
{
	g_free (data);
}

static void
lrg_gpu_compute_finalize (GObject *object)
{
	LrgGpuCompute *self = LRG_GPU_COMPUTE (object);

	if (self->can_time && usable (self))
	{
		GHashTableIter iter;
		gpointer       value;

		g_hash_table_iter_init (&iter, self->timers);
		while (g_hash_table_iter_next (&iter, NULL, &value))
			self->gl.DeleteQueries (TIMER_SLOTS * 2, &((Timer *) value)->ids[0][0]);
		if (self->mark_program != 0)
		{
			self->gl.DeleteProgram (self->mark_program);
			self->gl.DeleteBuffers (2, self->marks);
		}
	}
	if (self->context != NULL)
	{
		if (egl.GetCurrentContext () == self->context)
			egl.MakeCurrent (self->display, NULL, NULL, NULL);
		egl.DestroyContext (self->display, self->context);
		if (self->surface != NULL)
			egl.DestroySurface (self->display, self->surface);
	}
	g_hash_table_unref (self->timers);
	g_free (self->renderer);
	G_OBJECT_CLASS (lrg_gpu_compute_parent_class)->finalize (object);
}

static void
lrg_gpu_compute_class_init (LrgGpuComputeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gpu_compute_finalize;
}

static void
lrg_gpu_compute_init (LrgGpuCompute *self)
{
	self->thread = g_thread_self ();
	self->timers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, timer_free);
}

/* Asks the current context what it can do. */
static gboolean
examine (LrgGpuCompute *self,
         GlLoader       load,
         GError       **error)
{
	const gchar *version;
	const gchar *missing = NULL;
	gint         bindings = 0;
	guint        i;

	if (!load_first (&self->gl, load))
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
		                     "the GL functions of this platform cannot be loaded");
		return FALSE;
	}
	drop_errors (&self->gl);
	version = (const gchar *) self->gl.GetString (GL_VERSION_);
	if (version == NULL)
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT, "no GL context is current");
		return FALSE;
	}
	self->es = g_str_has_prefix (version, "OpenGL ES");
	self->gl.GetIntegerv (GL_MAJOR_VERSION_, &self->major);
	self->gl.GetIntegerv (GL_MINOR_VERSION_, &self->minor);
	drop_errors (&self->gl);
	if (self->major * 10 + self->minor < (self->es ? 31 : 43))
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
		             "compute shaders need OpenGL 4.3 or OpenGL ES 3.1; the driver gives %s", version);
		return FALSE;
	}
	if (!load_rest (&self->gl, load, &missing))
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED, "the driver (%s) has no %s", version,
		             missing);
		return FALSE;
	}
	self->renderer = g_strdup ((const gchar *) self->gl.GetString (GL_RENDERER_));
	self->gl.GetInteger64v (GL_MAX_SHADER_STORAGE_BLOCK_SIZE_, &self->max_buffer);
	self->gl.GetIntegerv (GL_MAX_3D_TEXTURE_SIZE_, &self->max_texture);
	self->gl.GetIntegerv (GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS_, &self->max_buffers);
	/* and as many can be bound, which a driver counts apart */
	self->gl.GetIntegerv (GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS_, &bindings);
	self->max_buffers = MIN (self->max_buffers, bindings);
	for (i = 0; i < 3; i++)
		self->gl.GetIntegeri_v (GL_MAX_COMPUTE_WORK_GROUP_COUNT_, i, &self->max_groups[i]);
	self->can_time = !self->es && self->gl.GenQueries != NULL && self->gl.DeleteQueries != NULL
	                 && self->gl.QueryCounter != NULL && self->gl.GetQueryObjectuiv != NULL
	                 && self->gl.GetQueryObjectui64v != NULL;
	drop_errors (&self->gl);
	return TRUE;
}

static gboolean
switched_off (GError **error)
{
	if (g_strcmp0 (g_getenv ("LRG_GPU_COMPUTE"), "0") != 0)
		return FALSE;
	g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
	                     "switched off with LRG_GPU_COMPUTE=0");
	return TRUE;
}

LrgGpuCompute *
lrg_gpu_compute_new (GError **error)
{
	g_autoptr(LrgGpuCompute) self = NULL;

	if (switched_off (error))
		return NULL;
	if (!IsWindowReady ())
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT,
		                     "no window is open, or this thread may not use it");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_GPU_COMPUTE, NULL);
	self->window = _lrg_gpu_window_context ();
	return examine (self, window_loader, error) ? g_steal_pointer (&self) : NULL;
}

LrgGpuCompute *
lrg_gpu_compute_new_windowless (GError **error)
{
	/* the newest first; a driver gives the version asked for or refuses */
	static const gint wanted[][3] = { { 0, 4, 6 }, { 0, 4, 5 }, { 0, 4, 3 }, { 1, 3, 2 }, { 1, 3, 1 } };
	g_autoptr(LrgGpuCompute) self = NULL;
	gint                     major = 0;
	gint                     minor = 0;
	guint                    i;

	if (switched_off (error))
		return NULL;
	if (IsWindowReady ())
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT,
		                     "this thread draws in a window: use lrg_gpu_compute_new()");
		return NULL;
	}
	if (!egl_load ())
	{
		g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT, "libEGL is not installed");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_GPU_COMPUTE, NULL);
	/* Mesa's platform without any window system, else whatever is there */
	if (egl.GetPlatformDisplay != NULL)
		self->display = egl.GetPlatformDisplay (EGL_PLATFORM_SURFACELESS_, NULL, NULL);
	if (self->display == NULL || !egl.Initialize (self->display, &major, &minor))
	{
		self->display = egl.GetDisplay (NULL);
		if (self->display == NULL || !egl.Initialize (self->display, &major, &minor))
		{
			g_set_error_literal (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_NO_CONTEXT, "EGL finds no graphics card");
			return NULL;
		}
	}
	for (i = 0; i < G_N_ELEMENTS (wanted) && self->context == NULL; i++)
	{
		const gint config_attribs[] = {
			EGL_SURFACE_TYPE_, EGL_PBUFFER_BIT_,
			EGL_RENDERABLE_TYPE_, wanted[i][0] ? EGL_OPENGL_ES3_BIT_ : EGL_OPENGL_BIT_,
			EGL_NONE_
		};
		const gint context_attribs[] = {
			EGL_CONTEXT_MAJOR_VERSION_, wanted[i][1],
			EGL_CONTEXT_MINOR_VERSION_, wanted[i][2],
			wanted[i][0] ? EGL_NONE_ : EGL_CONTEXT_PROFILE_MASK_, EGL_CONTEXT_CORE_PROFILE_BIT_,
			EGL_NONE_
		};
		const gint surface_attribs[] = { EGL_WIDTH_, 1, EGL_HEIGHT_, 1, EGL_NONE_ };
		gpointer   config = NULL;
		gint       n = 0;

		if (!egl.BindAPI (wanted[i][0] ? EGL_OPENGL_ES_API_ : EGL_OPENGL_API_)
		    || !egl.ChooseConfig (self->display, config_attribs, &config, 1, &n) || n < 1)
			continue;
		self->context = egl.CreateContext (self->display, config, NULL, context_attribs);
		if (self->context == NULL)
			continue;
		if (!egl.MakeCurrent (self->display, NULL, NULL, self->context))
		{
			/* a driver that wants a surface */
			self->surface = egl.CreatePbufferSurface (self->display, config, surface_attribs);
			if (self->surface == NULL || !egl.MakeCurrent (self->display, self->surface, self->surface, self->context))
			{
				if (self->surface != NULL)
					egl.DestroySurface (self->display, self->surface);
				self->surface = NULL;
				egl.DestroyContext (self->display, self->context);
				self->context = NULL;
			}
		}
	}
	if (self->context == NULL)
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
		             "EGL %d.%d makes no context of OpenGL 4.3 or OpenGL ES 3.1", major, minor);
		return NULL;
	}
	return examine (self, egl_loader, error) ? g_steal_pointer (&self) : NULL;
}

gboolean
lrg_gpu_compute_is_available (gchar **out_reason)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) compute = lrg_gpu_compute_new (&error);

	if (out_reason != NULL)
		*out_reason = compute == NULL ? g_strdup (error->message) : NULL;
	return compute != NULL;
}

const gchar *
lrg_gpu_compute_get_renderer (LrgGpuCompute *self)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), NULL);
	return self->renderer;
}

gboolean
lrg_gpu_compute_get_version (LrgGpuCompute *self,
                             gint          *out_major,
                             gint          *out_minor)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), FALSE);

	if (out_major != NULL)
		*out_major = self->major;
	if (out_minor != NULL)
		*out_minor = self->minor;
	return self->es;
}

gboolean
lrg_gpu_compute_is_software (LrgGpuCompute *self)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), FALSE);
	return self->renderer != NULL
	       && (strstr (self->renderer, "llvmpipe") != NULL || strstr (self->renderer, "softpipe") != NULL
	           || strstr (self->renderer, "SwiftShader") != NULL);
}

gsize
lrg_gpu_compute_get_max_buffer_size (LrgGpuCompute *self)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), 0);
	return (gsize) MAX (self->max_buffer, 0);
}

guint
lrg_gpu_compute_get_max_buffers (LrgGpuCompute *self)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), 0);
	return (guint) MAX (self->max_buffers, 0);
}

gboolean
lrg_gpu_compute_make_current (LrgGpuCompute *self)
{
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), FALSE);

	if (self->context == NULL)
		return usable (self);
	if (!egl.MakeCurrent (self->display, self->surface, self->surface, self->context))
		return FALSE;
	self->thread = g_thread_self ();
	return TRUE;
}

void
lrg_gpu_compute_dispatch (LrgGpuCompute *self,
                          LrgGpuProgram *program,
                          guint          x,
                          guint          y,
                          guint          z)
{
	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	g_return_if_fail (LRG_IS_GPU_PROGRAM (program) && program->compute == self);
	RETURN_IF_UNUSABLE (self);

	/* the driver would only leave an error behind that nobody asks for */
	if (x > (guint) self->max_groups[0] || y > (guint) self->max_groups[1] || z > (guint) self->max_groups[2])
	{
		g_critical ("%s: %u x %u x %u work groups: the context allows %d x %d x %d", G_STRFUNC, x, y, z, self->max_groups[0],
		            self->max_groups[1], self->max_groups[2]);
		return;
	}
	self->gl.UseProgram (program->id);
	self->gl.DispatchCompute (x, y, z);
	/* rlgl makes its own program current for whatever it draws */
	self->gl.UseProgram (0);
}

void
lrg_gpu_compute_dispatch_indirect (LrgGpuCompute *self,
                                   LrgGpuProgram *program,
                                   LrgGpuBuffer  *commands,
                                   gsize          offset)
{
	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	g_return_if_fail (LRG_IS_GPU_PROGRAM (program) && program->compute == self);
	g_return_if_fail (LRG_IS_GPU_BUFFER (commands) && commands->compute == self);
	g_return_if_fail (offset % 4u == 0 && offset + 12u <= commands->size);
	RETURN_IF_UNUSABLE (self);

	self->gl.UseProgram (program->id);
	self->gl.BindBuffer (GL_DISPATCH_INDIRECT_BUFFER_, commands->id);
	self->gl.DispatchComputeIndirect ((gssize) offset);
	self->gl.BindBuffer (GL_DISPATCH_INDIRECT_BUFFER_, 0);
	self->gl.UseProgram (0);
}

void
lrg_gpu_compute_barrier (LrgGpuCompute *self,
                         LrgGpuBarrier  what)
{
	guint bits = 0;

	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	RETURN_IF_UNUSABLE (self);

	if (what & LRG_GPU_BARRIER_STORAGE)
		bits |= GL_SHADER_STORAGE_BARRIER_BIT_;
	if (what & LRG_GPU_BARRIER_IMAGE)
		bits |= GL_SHADER_IMAGE_ACCESS_BARRIER_BIT_;
	if (what & LRG_GPU_BARRIER_TEXTURE)
		bits |= GL_TEXTURE_FETCH_BARRIER_BIT_;
	if (what & LRG_GPU_BARRIER_TRANSFER)
		bits |= GL_BUFFER_UPDATE_BARRIER_BIT_;
	if (what & LRG_GPU_BARRIER_VERTEX)
		bits |= GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT_ | GL_COMMAND_BARRIER_BIT_;
	if (bits != 0)
		self->gl.MemoryBarrier (bits);
}

void
lrg_gpu_compute_flush (LrgGpuCompute *self)
{
	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	RETURN_IF_UNUSABLE (self);
	self->gl.Flush ();
}

void
lrg_gpu_compute_finish (LrgGpuCompute *self)
{
	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	RETURN_IF_UNUSABLE (self);
	self->gl.Finish ();
}

/* ==========================================================================
 * Timing
 * ========================================================================== */

/* Takes the results that have come. */
static void
timer_collect (LrgGpuCompute *self,
               Timer         *timer)
{
	guint i;

	for (i = 0; i < TIMER_SLOTS; i++)
	{
		guint   slot = (timer->next + i) % TIMER_SLOTS;     /* the oldest first */
		guint   ready = 0;
		guint64 from = 0;
		guint64 to = 0;

		if (!timer->waiting[slot])
			continue;
		self->gl.GetQueryObjectuiv (timer->ids[slot][1], GL_QUERY_RESULT_AVAILABLE_, &ready);
		if (!ready)
			return;
		self->gl.GetQueryObjectui64v (timer->ids[slot][0], GL_QUERY_RESULT_, &from);
		self->gl.GetQueryObjectui64v (timer->ids[slot][1], GL_QUERY_RESULT_, &to);
		timer->waiting[slot] = FALSE;
		timer->ms = to > from ? (gdouble) (to - from) * 1e-6 : 0.0;
	}
}

/*
 * Takes the time when all programs so far are done.  A driver can keep
 * programs and everything else in two queues, with the clock in the other
 * one (Mesa does on Intel), so a mark goes through both: a program writes it
 * and a copy, which has to wait for that, carries it over.
 */
static void
stamp (LrgGpuCompute *self,
       guint          query)
{
	self->gl.UseProgram (self->mark_program);
	self->gl.BindBufferBase (GL_SHADER_STORAGE_BUFFER_, 0, self->marks[0]);
	self->gl.MemoryBarrier (GL_SHADER_STORAGE_BARRIER_BIT_);
	self->gl.DispatchCompute (1, 1, 1);
	self->gl.UseProgram (0);
	self->gl.MemoryBarrier (GL_BUFFER_UPDATE_BARRIER_BIT_);
	self->gl.BindBuffer (GL_COPY_READ_BUFFER_, self->marks[0]);
	self->gl.BindBuffer (GL_COPY_WRITE_BUFFER_, self->marks[1]);
	self->gl.CopyBufferSubData (GL_COPY_READ_BUFFER_, GL_COPY_WRITE_BUFFER_, 0, 0, 4);
	self->gl.BindBuffer (GL_COPY_READ_BUFFER_, 0);
	self->gl.BindBuffer (GL_COPY_WRITE_BUFFER_, 0);
	self->gl.QueryCounter (query, GL_TIMESTAMP_);
}

void
lrg_gpu_compute_set_timing (LrgGpuCompute *self,
                            gboolean       timing)
{
	static const gchar *source = "layout(local_size_x = 1) in;\n"
	                             "layout(std430, binding = 0) buffer Mark { uint mark; };\n"
	                             "void main () { mark++; }\n";
	guint i;

	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	RETURN_IF_UNUSABLE (self);

	if (timing && self->can_time && self->mark_program == 0)
	{
		g_autoptr(LrgGpuProgram) program = lrg_gpu_program_new (self, "timer", source, NULL, NULL);

		if (program == NULL)
			return;
		/* taken over: a program holds a reference to us */
		self->mark_program = program->id;
		program->id = 0;
		self->gl.GenBuffers (2, self->marks);
		for (i = 0; i < 2; i++)
		{
			const guint32 zero = 0;

			self->gl.BindBuffer (GL_COPY_WRITE_BUFFER_, self->marks[i]);
			self->gl.BufferData (GL_COPY_WRITE_BUFFER_, 4, &zero, GL_DYNAMIC_COPY_);
		}
		self->gl.BindBuffer (GL_COPY_WRITE_BUFFER_, 0);
	}
	self->timing = timing && self->mark_program != 0;
}

void
lrg_gpu_compute_begin_timer (LrgGpuCompute *self,
                             const gchar   *name)
{
	Timer *timer;

	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	g_return_if_fail (name != NULL);
	RETURN_IF_UNUSABLE (self);

	if (!self->timing)
		return;
	timer = g_hash_table_lookup (self->timers, name);
	if (timer == NULL)
	{
		timer = g_new0 (Timer, 1);
		timer->ms = -1.0;
		self->gl.GenQueries (TIMER_SLOTS * 2, &timer->ids[0][0]);
		g_hash_table_insert (self->timers, g_strdup (name), timer);
	}
	timer_collect (self, timer);
	/* a graphics card that is far behind: skip this one */
	timer->open = timer->waiting[timer->next] ? -1 : (gint) timer->next;
	if (timer->open >= 0)
		stamp (self, timer->ids[timer->open][0]);
}

void
lrg_gpu_compute_end_timer (LrgGpuCompute *self,
                           const gchar   *name)
{
	Timer *timer;

	g_return_if_fail (LRG_IS_GPU_COMPUTE (self));
	g_return_if_fail (name != NULL);
	RETURN_IF_UNUSABLE (self);

	timer = self->timing ? g_hash_table_lookup (self->timers, name) : NULL;
	if (timer == NULL || timer->open < 0)
		return;
	stamp (self, timer->ids[timer->open][1]);
	timer->waiting[timer->open] = TRUE;
	timer->next = ((guint) timer->open + 1u) % TIMER_SLOTS;
	timer->open = -1;
}

gdouble
lrg_gpu_compute_get_time (LrgGpuCompute *self,
                          const gchar   *name)
{
	Timer *timer;

	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (self), -1.0);
	g_return_val_if_fail (name != NULL, -1.0);
	RETURN_IF_UNUSABLE (self, -1.0);

	timer = g_hash_table_lookup (self->timers, name);
	if (timer == NULL)
		return -1.0;
	timer_collect (self, timer);
	return timer->ms;
}

/* ==========================================================================
 * LrgGpuProgram
 * ========================================================================== */

static void
lrg_gpu_program_finalize (GObject *object)
{
	LrgGpuProgram *self = LRG_GPU_PROGRAM (object);

	if (self->compute != NULL)
	{
		if (self->id != 0 && usable (self->compute))
			self->compute->gl.DeleteProgram (self->id);
		g_object_unref (self->compute);
	}
	g_hash_table_unref (self->uniforms);
	G_OBJECT_CLASS (lrg_gpu_program_parent_class)->finalize (object);
}

static void
lrg_gpu_program_class_init (LrgGpuProgramClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gpu_program_finalize;
}

static void
lrg_gpu_program_init (LrgGpuProgram *self)
{
	self->uniforms = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
}

LrgGpuProgram *
lrg_gpu_program_new (LrgGpuCompute       *compute,
                     const gchar         *name,
                     const gchar         *source,
                     const gchar * const *defines,
                     GError             **error)
{
	g_autoptr(LrgGpuProgram) self = NULL;
	g_autoptr(GString)       text = NULL;
	const ComputeGl         *gl;
	const gchar             *whole;
	guint                    shader;
	gint                     ok = 0;
	guint                    i;

	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (compute), NULL);
	g_return_val_if_fail (name != NULL && source != NULL, NULL);
	RETURN_IF_UNUSABLE (compute, NULL);

	gl = &compute->gl;
	text = g_string_new (compute->es ? "#version 310 es\nprecision highp float;\nprecision highp int;\n"
	                                   "precision highp image3D;\nprecision highp uimage3D;\nprecision highp sampler3D;\n"
	                                 : "#version 430 core\n");
	for (i = 0; defines != NULL && defines[i] != NULL; i++)
		g_string_append_printf (text, "#define %s\n", defines[i]);
	g_string_append (text, "#line 1\n");
	g_string_append (text, source);
	whole = text->str;

	drop_errors (gl);
	shader = gl->CreateShader (GL_COMPUTE_SHADER_);
	gl->ShaderSource (shader, 1, &whole, NULL);
	gl->CompileShader (shader);
	gl->GetShaderiv (shader, GL_COMPILE_STATUS_, &ok);
	if (!ok)
	{
		gchar log[4096] = "";

		gl->GetShaderInfoLog (shader, sizeof log, NULL, log);
		gl->DeleteShader (shader);
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_COMPILE, "%s: %s", name, log);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_GPU_PROGRAM, NULL);
	self->compute = g_object_ref (compute);
	self->id = gl->CreateProgram ();
	gl->AttachShader (self->id, shader);
	gl->LinkProgram (self->id);
	gl->DeleteShader (shader);
	gl->GetProgramiv (self->id, GL_LINK_STATUS_, &ok);
	if (!ok)
	{
		gchar log[4096] = "";

		gl->GetProgramInfoLog (self->id, sizeof log, NULL, log);
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_COMPILE, "%s: %s", name, log);
		return NULL;
	}
	return g_steal_pointer (&self);
}

/* The location of a uniform, -1 for none. */
static gint
locate (LrgGpuProgram *self,
        const gchar   *uniform)
{
	gpointer known;
	gint     at;

	if (g_hash_table_lookup_extended (self->uniforms, uniform, NULL, &known))
		return GPOINTER_TO_INT (known) - 1;
	at = self->compute->gl.GetUniformLocation (self->id, uniform);
	g_hash_table_insert (self->uniforms, g_strdup (uniform), GINT_TO_POINTER (at + 1));
	return at;
}

void
lrg_gpu_program_set_ints (LrgGpuProgram *self,
                          const gchar   *uniform,
                          const gint    *values,
                          guint          n)
{
	const ComputeGl *gl;
	gint             at;

	g_return_if_fail (LRG_IS_GPU_PROGRAM (self));
	g_return_if_fail (uniform != NULL && values != NULL && n >= 1 && n <= 4);
	RETURN_IF_UNUSABLE (self->compute);

	gl = &self->compute->gl;
	at = locate (self, uniform);
	if (at < 0)
		return;
	if (n == 1)
		gl->ProgramUniform1iv (self->id, at, 1, values);
	else if (n == 2)
		gl->ProgramUniform2iv (self->id, at, 1, values);
	else if (n == 3)
		gl->ProgramUniform3iv (self->id, at, 1, values);
	else
		gl->ProgramUniform4iv (self->id, at, 1, values);
}

void
lrg_gpu_program_set_int (LrgGpuProgram *self,
                         const gchar   *uniform,
                         gint           value)
{
	lrg_gpu_program_set_ints (self, uniform, &value, 1);
}

void
lrg_gpu_program_set_floats (LrgGpuProgram *self,
                            const gchar   *uniform,
                            const gfloat  *values,
                            guint          n)
{
	const ComputeGl *gl;
	gint             at;

	g_return_if_fail (LRG_IS_GPU_PROGRAM (self));
	g_return_if_fail (uniform != NULL && values != NULL && n >= 1 && n <= 4);
	RETURN_IF_UNUSABLE (self->compute);

	gl = &self->compute->gl;
	at = locate (self, uniform);
	if (at < 0)
		return;
	if (n == 1)
		gl->ProgramUniform1fv (self->id, at, 1, values);
	else if (n == 2)
		gl->ProgramUniform2fv (self->id, at, 1, values);
	else if (n == 3)
		gl->ProgramUniform3fv (self->id, at, 1, values);
	else
		gl->ProgramUniform4fv (self->id, at, 1, values);
}

void
lrg_gpu_program_set_float (LrgGpuProgram *self,
                           const gchar   *uniform,
                           gfloat         value)
{
	lrg_gpu_program_set_floats (self, uniform, &value, 1);
}

/* ==========================================================================
 * LrgGpuBuffer
 * ========================================================================== */

static void
lrg_gpu_buffer_finalize (GObject *object)
{
	LrgGpuBuffer *self = LRG_GPU_BUFFER (object);

	if (self->compute != NULL)
	{
		if (self->id != 0 && usable (self->compute))
			self->compute->gl.DeleteBuffers (1, &self->id);
		g_object_unref (self->compute);
	}
	G_OBJECT_CLASS (lrg_gpu_buffer_parent_class)->finalize (object);
}

static void
lrg_gpu_buffer_class_init (LrgGpuBufferClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gpu_buffer_finalize;
}

static void
lrg_gpu_buffer_init (LrgGpuBuffer *self)
{
}

LrgGpuBuffer *
lrg_gpu_buffer_new (LrgGpuCompute  *compute,
                    gsize           size,
                    gconstpointer   data,
                    GError        **error)
{
	g_autoptr(LrgGpuBuffer) self = NULL;
	const ComputeGl        *gl;

	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (compute), NULL);
	g_return_val_if_fail (size > 0, NULL);
	RETURN_IF_UNUSABLE (compute, NULL);

	if (size > lrg_gpu_compute_get_max_buffer_size (compute))
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_LIMIT,
		             "a buffer of %" G_GSIZE_FORMAT " bytes is larger than the %" G_GSIZE_FORMAT " a program can see", size,
		             lrg_gpu_compute_get_max_buffer_size (compute));
		return NULL;
	}
	gl = &compute->gl;
	self = g_object_new (LRG_TYPE_GPU_BUFFER, NULL);
	self->compute = g_object_ref (compute);
	self->size = size;
	drop_errors (gl);
	gl->GenBuffers (1, &self->id);
	gl->BindBuffer (GL_SHADER_STORAGE_BUFFER_, self->id);
	gl->BufferData (GL_SHADER_STORAGE_BUFFER_, (gssize) size, data, GL_DYNAMIC_COPY_);
	gl->BindBuffer (GL_SHADER_STORAGE_BUFFER_, 0);
	if (gl->GetError () == GL_OUT_OF_MEMORY_)
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_LIMIT,
		             "no memory for a buffer of %" G_GSIZE_FORMAT " bytes", size);
		return NULL;
	}
	if (data == NULL)
		lrg_gpu_buffer_clear (self);
	return g_steal_pointer (&self);
}

gsize
lrg_gpu_buffer_get_size (LrgGpuBuffer *self)
{
	g_return_val_if_fail (LRG_IS_GPU_BUFFER (self), 0);
	return self->size;
}

guint
lrg_gpu_buffer_get_gl_id (LrgGpuBuffer *self)
{
	g_return_val_if_fail (LRG_IS_GPU_BUFFER (self), 0);
	return usable (self->compute) ? self->id : 0;
}

void
lrg_gpu_buffer_bind (LrgGpuBuffer *self,
                     guint         binding)
{
	g_return_if_fail (LRG_IS_GPU_BUFFER (self));
	RETURN_IF_UNUSABLE (self->compute);
	self->compute->gl.BindBufferBase (GL_SHADER_STORAGE_BUFFER_, binding, self->id);
}

void
lrg_gpu_buffer_write (LrgGpuBuffer  *self,
                      gsize          offset,
                      gconstpointer  data,
                      gsize          size)
{
	const ComputeGl *gl;

	g_return_if_fail (LRG_IS_GPU_BUFFER (self));
	g_return_if_fail (offset <= self->size && size <= self->size - offset);
	RETURN_IF_UNUSABLE (self->compute);

	if (size == 0)
		return;
	gl = &self->compute->gl;
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, self->id);
	gl->BufferSubData (GL_COPY_WRITE_BUFFER_, (gssize) offset, (gssize) size, data);
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, 0);
}

void
lrg_gpu_buffer_clear (LrgGpuBuffer *self)
{
	/* glClearBufferData() is not in OpenGL ES: pieces of zeros do */
	const gsize       piece = 1u << 20;
	g_autofree gchar *zeros = NULL;
	const ComputeGl  *gl;
	gsize             at;

	g_return_if_fail (LRG_IS_GPU_BUFFER (self));
	RETURN_IF_UNUSABLE (self->compute);

	gl = &self->compute->gl;
	zeros = g_malloc0 (MIN (piece, self->size));
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, self->id);
	gl->BufferSubData (GL_COPY_WRITE_BUFFER_, 0, (gssize) MIN (piece, self->size), zeros);
	/* copies double what is there, all of it on the graphics card */
	gl->BindBuffer (GL_COPY_READ_BUFFER_, self->id);
	for (at = piece; at < self->size; at *= 2u)
		gl->CopyBufferSubData (GL_COPY_READ_BUFFER_, GL_COPY_WRITE_BUFFER_, 0, (gssize) at,
		                       (gssize) MIN (at, self->size - at));
	gl->BindBuffer (GL_COPY_READ_BUFFER_, 0);
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, 0);
}

gboolean
lrg_gpu_buffer_read (LrgGpuBuffer *self,
                     gsize         offset,
                     gsize         size,
                     gpointer      out)
{
	g_autoptr(LrgGpuReadback) copy = NULL;
	GBytes                   *bytes;

	g_return_val_if_fail (LRG_IS_GPU_BUFFER (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	copy = lrg_gpu_buffer_read_later (self, offset, size);
	bytes = copy != NULL ? lrg_gpu_readback_get_bytes (copy) : NULL;
	if (bytes == NULL)
		return FALSE;
	memcpy (out, g_bytes_get_data (bytes, NULL), size);
	return TRUE;
}

LrgGpuReadback *
lrg_gpu_buffer_read_later (LrgGpuBuffer *self,
                           gsize         offset,
                           gsize         size)
{
	LrgGpuReadback  *copy;
	const ComputeGl *gl;

	g_return_val_if_fail (LRG_IS_GPU_BUFFER (self), NULL);
	RETURN_IF_UNUSABLE (self->compute, NULL);

	if (size == 0 || offset > self->size || size > self->size - offset)
		return NULL;
	gl = &self->compute->gl;
	copy = g_object_new (LRG_TYPE_GPU_READBACK, NULL);
	copy->compute = g_object_ref (self->compute);
	copy->size = size;
	gl->GenBuffers (1, &copy->id);
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, copy->id);
	gl->BufferData (GL_COPY_WRITE_BUFFER_, (gssize) size, NULL, GL_STREAM_READ_);
	gl->BindBuffer (GL_COPY_READ_BUFFER_, self->id);
	gl->MemoryBarrier (GL_BUFFER_UPDATE_BARRIER_BIT_);
	gl->CopyBufferSubData (GL_COPY_READ_BUFFER_, GL_COPY_WRITE_BUFFER_, (gssize) offset, 0, (gssize) size);
	gl->BindBuffer (GL_COPY_READ_BUFFER_, 0);
	gl->BindBuffer (GL_COPY_WRITE_BUFFER_, 0);
	/* The fence comes with the first question whether it is there: a driver that
	 * works on a thread of its own first finishes what it was given when a fence is
	 * made, and just now that is a lot. */
	g_queue_push_tail (&self->compute->asked, copy);
	return copy;
}

/* ==========================================================================
 * LrgGpuReadback
 * ========================================================================== */

/* Gives the GL objects back. */
static void
readback_release (LrgGpuReadback *self)
{
	const gboolean can = self->compute != NULL && usable (self->compute);

	if (self->fence == NULL && self->compute != NULL)
		(void) g_queue_remove (&self->compute->asked, self);
	else if (self->fence != NULL && --self->fence->refs == 0)
	{
		if (self->fence->sync != NULL && can)
			self->compute->gl.DeleteSync (self->fence->sync);
		g_free (self->fence);
	}
	if (self->id != 0 && can)
		self->compute->gl.DeleteBuffers (1, &self->id);
	self->fence = NULL;
	self->id = 0;
}

/* A fence behind all that was asked for until now.  With one for each copy, made
 * when that one is asked about, whoever looks at a queue of them from its head
 * would get one a frame at most, and never catch up. */
static void
make_fence (LrgGpuCompute *compute)
{
	Fence          *fence = g_new0 (Fence, 1);
	LrgGpuReadback *copy;

	fence->sync = compute->gl.FenceSync (GL_SYNC_GPU_COMMANDS_COMPLETE_, 0);
	/* without this the fence could stay in a queue nobody sends off */
	compute->gl.Flush ();
	while ((copy = g_queue_pop_head (&compute->asked)) != NULL)
	{
		copy->fence = fence;
		fence->refs++;
	}
}

static void
lrg_gpu_readback_finalize (GObject *object)
{
	LrgGpuReadback *self = LRG_GPU_READBACK (object);

	readback_release (self);
	g_clear_object (&self->compute);
	g_clear_pointer (&self->bytes, g_bytes_unref);
	G_OBJECT_CLASS (lrg_gpu_readback_parent_class)->finalize (object);
}

static void
lrg_gpu_readback_class_init (LrgGpuReadbackClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gpu_readback_finalize;
}

static void
lrg_gpu_readback_init (LrgGpuReadback *self)
{
}

/* Waits up to @timeout_ns for the copy. */
static gboolean
readback_wait (LrgGpuReadback *self,
               guint64         timeout_ns)
{
	guint state;

	if (self->fence == NULL)
		make_fence (self->compute);
	if (self->fence->sync == NULL)
		return TRUE;
	state = self->compute->gl.ClientWaitSync (self->fence->sync, timeout_ns > 0 ? GL_SYNC_FLUSH_COMMANDS_BIT_ : 0, timeout_ns);
	if (state == GL_WAIT_FAILED_)
		self->failed = TRUE;
	else if (state != GL_ALREADY_SIGNALED_ && state != GL_CONDITION_SATISFIED_)
		return FALSE;
	self->compute->gl.DeleteSync (self->fence->sync);
	self->fence->sync = NULL;
	return TRUE;
}

gboolean
lrg_gpu_readback_is_ready (LrgGpuReadback *self)
{
	g_return_val_if_fail (LRG_IS_GPU_READBACK (self), FALSE);

	if (self->bytes != NULL || self->failed)
		return TRUE;
	RETURN_IF_UNUSABLE (self->compute, FALSE);
	return readback_wait (self, 0);
}

GBytes *
lrg_gpu_readback_get_bytes (LrgGpuReadback *self)
{
	const ComputeGl *gl;
	gconstpointer    data;
	guint            tries;

	g_return_val_if_fail (LRG_IS_GPU_READBACK (self), NULL);

	if (self->bytes != NULL || self->failed)
		return self->bytes;
	RETURN_IF_UNUSABLE (self->compute, NULL);

	/* a graphics card that is gone never gets there */
	for (tries = 0; tries < 30 && !readback_wait (self, G_GUINT64_CONSTANT (1000000000)); tries++)
		;
	self->failed = self->failed || tries == 30;
	if (self->failed)
	{
		readback_release (self);
		return NULL;
	}
	gl = &self->compute->gl;
	gl->BindBuffer (GL_COPY_READ_BUFFER_, self->id);
	data = gl->MapBufferRange (GL_COPY_READ_BUFFER_, 0, (gssize) self->size, GL_MAP_READ_BIT_);
	if (data != NULL)
	{
		self->bytes = g_bytes_new (data, self->size);
		gl->UnmapBuffer (GL_COPY_READ_BUFFER_);
	}
	else
		self->failed = TRUE;
	gl->BindBuffer (GL_COPY_READ_BUFFER_, 0);
	readback_release (self);
	return self->bytes;
}

/* ==========================================================================
 * LrgGpuTexture3D
 * ========================================================================== */

typedef struct
{
	guint    internal;
	guint    format;
	guint    type;
	guint    bytes;      /* a cell, as it is written */
	gboolean filtered;
} TexelInfo;

static const TexelInfo *
texel_info (LrgGpuTexelFormat format)
{
	static const TexelInfo infos[] = {
		{ 0x822E, 0x1903, 0x1406, 4, FALSE },       /* GL_R32F, GL_RED, GL_FLOAT */
		{ 0x881A, 0x1908, 0x1406, 16, TRUE },       /* GL_RGBA16F, GL_RGBA, GL_FLOAT */
		{ 0x8814, 0x1908, 0x1406, 16, FALSE },      /* GL_RGBA32F */
		{ 0x8058, 0x1908, 0x1401, 4, TRUE },        /* GL_RGBA8, GL_UNSIGNED_BYTE */
		{ 0x8236, 0x8D94, 0x1405, 4, FALSE }        /* GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT */
	};

	return &infos[MIN ((guint) format, G_N_ELEMENTS (infos) - 1u)];
}

static void
lrg_gpu_texture3d_finalize (GObject *object)
{
	LrgGpuTexture3D *self = LRG_GPU_TEXTURE3D (object);

	if (self->compute != NULL)
	{
		if (self->id != 0 && usable (self->compute))
			self->compute->gl.DeleteTextures (1, &self->id);
		g_object_unref (self->compute);
	}
	G_OBJECT_CLASS (lrg_gpu_texture3d_parent_class)->finalize (object);
}

static void
lrg_gpu_texture3d_class_init (LrgGpuTexture3DClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gpu_texture3d_finalize;
}

static void
lrg_gpu_texture3d_init (LrgGpuTexture3D *self)
{
}

LrgGpuTexture3D *
lrg_gpu_texture3d_new (LrgGpuCompute      *compute,
                       LrgGpuTexelFormat   format,
                       guint               width,
                       guint               height,
                       guint               depth,
                       GError            **error)
{
	g_autoptr(LrgGpuTexture3D) self = NULL;
	g_autofree gchar          *zeros = NULL;
	const TexelInfo           *info = texel_info (format);
	const ComputeGl           *gl;
	gint                       filter;

	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (compute), NULL);
	g_return_val_if_fail (width > 0 && height > 0 && depth > 0, NULL);
	RETURN_IF_UNUSABLE (compute, NULL);

	if (MAX (MAX (width, height), depth) > (guint) MAX (compute->max_texture, 0))
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_LIMIT,
		             "%u x %u x %u cells: the context allows %d on an edge", width, height, depth, compute->max_texture);
		return NULL;
	}
	gl = &compute->gl;
	self = g_object_new (LRG_TYPE_GPU_TEXTURE3D, NULL);
	self->compute = g_object_ref (compute);
	self->format = format;
	self->size[0] = width;
	self->size[1] = height;
	self->size[2] = depth;
	drop_errors (gl);
	gl->GenTextures (1, &self->id);
	gl->ActiveTexture (GL_TEXTURE0_);
	gl->BindTexture (GL_TEXTURE_3D_, self->id);
	gl->TexStorage3D (GL_TEXTURE_3D_, 1, info->internal, (gint) width, (gint) height, (gint) depth);
	filter = info->filtered ? GL_LINEAR_ : GL_NEAREST_;
	gl->TexParameteri (GL_TEXTURE_3D_, GL_TEXTURE_MIN_FILTER_, filter);
	gl->TexParameteri (GL_TEXTURE_3D_, GL_TEXTURE_MAG_FILTER_, filter);
	gl->TexParameteri (GL_TEXTURE_3D_, GL_TEXTURE_WRAP_S_, GL_CLAMP_TO_EDGE_);
	gl->TexParameteri (GL_TEXTURE_3D_, GL_TEXTURE_WRAP_T_, GL_CLAMP_TO_EDGE_);
	gl->TexParameteri (GL_TEXTURE_3D_, GL_TEXTURE_WRAP_R_, GL_CLAMP_TO_EDGE_);
	gl->BindTexture (GL_TEXTURE_3D_, 0);
	if (gl->GetError () != GL_NO_ERROR_)
	{
		g_set_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_LIMIT, "no memory for %u x %u x %u cells", width,
		             height, depth);
		return NULL;
	}
	zeros = g_malloc0 ((gsize) width * height * depth * info->bytes);
	lrg_gpu_texture3d_write (self, zeros, (gsize) width * height * depth * info->bytes);
	return g_steal_pointer (&self);
}

guint
lrg_gpu_texture3d_get_gl_id (LrgGpuTexture3D *self)
{
	g_return_val_if_fail (LRG_IS_GPU_TEXTURE3D (self), 0);
	return usable (self->compute) ? self->id : 0;
}

void
lrg_gpu_texture3d_write (LrgGpuTexture3D *self,
                         gconstpointer    data,
                         gsize            size)
{
	const TexelInfo *info;
	const ComputeGl *gl;

	g_return_if_fail (LRG_IS_GPU_TEXTURE3D (self));
	g_return_if_fail (data != NULL);
	info = texel_info (self->format);
	g_return_if_fail (size == (gsize) self->size[0] * self->size[1] * self->size[2] * info->bytes);
	RETURN_IF_UNUSABLE (self->compute);

	gl = &self->compute->gl;
	gl->ActiveTexture (GL_TEXTURE0_);
	gl->BindTexture (GL_TEXTURE_3D_, self->id);
	/* and so it stays: raylib sets it to 1 and counts on that */
	gl->PixelStorei (GL_UNPACK_ALIGNMENT_, 1);
	gl->TexSubImage3D (GL_TEXTURE_3D_, 0, 0, 0, 0, (gint) self->size[0], (gint) self->size[1], (gint) self->size[2],
	                   info->format, info->type, data);
	gl->BindTexture (GL_TEXTURE_3D_, 0);
}

void
lrg_gpu_texture3d_bind_image (LrgGpuTexture3D *self,
                              guint            binding,
                              gboolean         writable)
{
	gboolean both;

	g_return_if_fail (LRG_IS_GPU_TEXTURE3D (self));
	RETURN_IF_UNUSABLE (self->compute);

	/* OpenGL ES reads and writes only one-channel images in one program */
	both = !self->compute->es || self->format == LRG_GPU_TEXEL_R32F || self->format == LRG_GPU_TEXEL_R32UI;
	self->compute->gl.BindImageTexture (binding, self->id, 0, 1, 0,
	                                    !writable ? GL_READ_ONLY_ : both ? GL_READ_WRITE_ : GL_WRITE_ONLY_,
	                                    texel_info (self->format)->internal);
}

void
lrg_gpu_texture3d_bind_sampler (LrgGpuTexture3D *self,
                                guint            unit)
{
	const ComputeGl *gl;

	g_return_if_fail (LRG_IS_GPU_TEXTURE3D (self));
	RETURN_IF_UNUSABLE (self->compute);

	gl = &self->compute->gl;
	gl->ActiveTexture (GL_TEXTURE0_ + unit);
	gl->BindTexture (GL_TEXTURE_3D_, self->id);
	gl->ActiveTexture (GL_TEXTURE0_);
}
