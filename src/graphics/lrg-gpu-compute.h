/* lrg-gpu-compute.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * General computing on the graphics card: programs, storage buffers, 3D
 * textures, dispatch, barriers, reading results back without making the
 * frame wait, and timing.
 *
 * It needs OpenGL 4.3 or OpenGL ES 3.1.  The engine's window asks for
 * OpenGL 3.3 core and still does: drivers answer with the newest context
 * that is compatible, so on most desktop systems the ordinary window can
 * compute.  The functions are loaded while the program runs, and where they
 * are missing lrg_gpu_compute_new() says why.  Whoever uses this keeps a way
 * to do the same work on the processor.
 *
 * Everything here belongs to the thread whose GL context it was made in.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_GPU_COMPUTE_ERROR:
 *
 * Error domain of the compute layer; codes are #LrgGpuComputeError.
 *
 * Since: 0.36
 */
#define LRG_GPU_COMPUTE_ERROR (lrg_gpu_compute_error_quark ())

/**
 * lrg_gpu_compute_error_quark:
 *
 * Returns: the domain of #LrgGpuComputeError
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GQuark lrg_gpu_compute_error_quark (void);

/**
 * LrgGpuComputeError:
 * @LRG_GPU_COMPUTE_ERROR_NO_CONTEXT: there is no window, or this thread may
 *   not use it, or no windowless context could be made
 * @LRG_GPU_COMPUTE_ERROR_UNSUPPORTED: the context has no compute shaders
 * @LRG_GPU_COMPUTE_ERROR_COMPILE: a program did not compile or link; the
 *   message holds the driver's log
 * @LRG_GPU_COMPUTE_ERROR_LIMIT: a buffer or texture is larger than the
 *   context allows, or there is no memory for it
 *
 * What went wrong.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_GPU_COMPUTE_ERROR_NO_CONTEXT,
	LRG_GPU_COMPUTE_ERROR_UNSUPPORTED,
	LRG_GPU_COMPUTE_ERROR_COMPILE,
	LRG_GPU_COMPUTE_ERROR_LIMIT
} LrgGpuComputeError;

LRG_AVAILABLE_IN_ALL
GType lrg_gpu_compute_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GPU_COMPUTE_ERROR (lrg_gpu_compute_error_get_type ())

/**
 * LrgGpuBarrier:
 * @LRG_GPU_BARRIER_STORAGE: what programs wrote to buffers is seen by
 *   programs that read them
 * @LRG_GPU_BARRIER_IMAGE: the same for images
 * @LRG_GPU_BARRIER_TEXTURE: images written are seen by texture lookups, those
 *   of ordinary drawing too
 * @LRG_GPU_BARRIER_TRANSFER: buffers written are seen by copies and reads
 * @LRG_GPU_BARRIER_VERTEX: buffers written are seen as vertices, and indirect
 *   commands
 *
 * What must be finished before what follows.
 *
 * Since: 0.36
 */
typedef enum /*< flags >*/
{
	LRG_GPU_BARRIER_STORAGE  = 1 << 0,
	LRG_GPU_BARRIER_IMAGE    = 1 << 1,
	LRG_GPU_BARRIER_TEXTURE  = 1 << 2,
	LRG_GPU_BARRIER_TRANSFER = 1 << 3,
	LRG_GPU_BARRIER_VERTEX   = 1 << 4
} LrgGpuBarrier;

LRG_AVAILABLE_IN_ALL
GType lrg_gpu_barrier_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GPU_BARRIER (lrg_gpu_barrier_get_type ())

/**
 * LrgGpuTexelFormat:
 * @LRG_GPU_TEXEL_R32F: one 32-bit float (`r32f`)
 * @LRG_GPU_TEXEL_RGBA16F: four 16-bit floats (`rgba16f`), filtered
 * @LRG_GPU_TEXEL_RGBA32F: four 32-bit floats (`rgba32f`)
 * @LRG_GPU_TEXEL_RGBA8: four bytes, 0 .. 1 (`rgba8`), filtered
 * @LRG_GPU_TEXEL_R32UI: one 32-bit unsigned integer (`r32ui`)
 *
 * The cells of an #LrgGpuTexture3D; the name in brackets is the layout an
 * `image3D` has in the program.  All of them can be written by programs in
 * OpenGL and OpenGL ES alike.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_GPU_TEXEL_R32F,
	LRG_GPU_TEXEL_RGBA16F,
	LRG_GPU_TEXEL_RGBA32F,
	LRG_GPU_TEXEL_RGBA8,
	LRG_GPU_TEXEL_R32UI
} LrgGpuTexelFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_gpu_texel_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GPU_TEXEL_FORMAT (lrg_gpu_texel_format_get_type ())

#define LRG_TYPE_GPU_COMPUTE (lrg_gpu_compute_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGpuCompute, lrg_gpu_compute, LRG, GPU_COMPUTE, GObject)

#define LRG_TYPE_GPU_PROGRAM (lrg_gpu_program_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGpuProgram, lrg_gpu_program, LRG, GPU_PROGRAM, GObject)

#define LRG_TYPE_GPU_BUFFER (lrg_gpu_buffer_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGpuBuffer, lrg_gpu_buffer, LRG, GPU_BUFFER, GObject)

#define LRG_TYPE_GPU_TEXTURE3D (lrg_gpu_texture3d_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGpuTexture3D, lrg_gpu_texture3d, LRG, GPU_TEXTURE3D, GObject)

#define LRG_TYPE_GPU_READBACK (lrg_gpu_readback_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGpuReadback, lrg_gpu_readback, LRG, GPU_READBACK, GObject)

/* ==========================================================================
 * LrgGpuCompute
 * ========================================================================== */

/**
 * lrg_gpu_compute_new:
 * @error: return location for a #GError
 *
 * Computing in the GL context of the open window, on the thread that draws.
 * The environment variable `LRG_GPU_COMPUTE=0` makes this fail, to try the
 * processor's way.
 *
 * Returns: (transfer full) (nullable): a new #LrgGpuCompute, or %NULL with
 *   the reason in @error
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuCompute * lrg_gpu_compute_new (GError **error);

/**
 * lrg_gpu_compute_new_windowless:
 * @error: return location for a #GError
 *
 * Computing without a window and without a display server: it makes a GL
 * context of its own through EGL, which is loaded while the program runs, and
 * makes it current on the calling thread.  For offline work and worker
 * threads.  Fails on a thread that has a window's context already.
 *
 * Returns: (transfer full) (nullable): a new #LrgGpuCompute, or %NULL with
 *   the reason in @error
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuCompute * lrg_gpu_compute_new_windowless (GError **error);

/**
 * lrg_gpu_compute_is_available:
 * @out_reason: (out) (optional) (transfer full) (nullable): why not, for
 *   people
 *
 * Whether lrg_gpu_compute_new() would work here and now.
 *
 * Returns: %TRUE when the window's context can compute
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_compute_is_available (gchar **out_reason);

/**
 * lrg_gpu_compute_get_renderer:
 * @self: an #LrgGpuCompute
 *
 * Returns: (transfer none): the driver's name of the graphics card
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_gpu_compute_get_renderer (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_get_version:
 * @self: an #LrgGpuCompute
 * @out_major: (out) (optional): major version of the context
 * @out_minor: (out) (optional): minor version
 *
 * Returns: %TRUE for OpenGL ES, %FALSE for desktop OpenGL
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_compute_get_version (LrgGpuCompute *self,
                                      gint          *out_major,
                                      gint          *out_minor);

/**
 * lrg_gpu_compute_is_software:
 * @self: an #LrgGpuCompute
 *
 * Whether the "graphics card" is a program on the processor (llvmpipe,
 * SwiftShader): correct, and slower than doing the work there directly.
 *
 * Returns: %TRUE for a software renderer
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_compute_is_software (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_get_max_buffer_size:
 * @self: an #LrgGpuCompute
 *
 * Returns: the largest storage buffer a program can see, in bytes
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_gpu_compute_get_max_buffer_size (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_get_max_buffers:
 * @self: an #LrgGpuCompute
 *
 * Returns: how many storage buffers one program can use, bound at 0 and up: 8
 *   at least with desktop OpenGL, 4 with OpenGL ES
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gpu_compute_get_max_buffers (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_make_current:
 * @self: an #LrgGpuCompute
 *
 * Makes a windowless context current on the calling thread, for a program
 * that has several.  Does nothing for the window's.
 *
 * Returns: %TRUE when its context is current
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_compute_make_current (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_dispatch:
 * @self: an #LrgGpuCompute
 * @program: the program to run
 * @x: work groups along x
 * @y: work groups along y
 * @z: work groups along z
 *
 * Runs @program with the uniforms, buffers and images it was given.  Returns
 * at once: the graphics card works on while the program goes on.
 *
 * OpenGL promises 65535 work groups along each axis.  More than the context
 * allows are refused with a critical message, and nothing runs: whoever has
 * more to do spreads it over two axes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_dispatch (LrgGpuCompute *self,
                               LrgGpuProgram *program,
                               guint          x,
                               guint          y,
                               guint          z);

/**
 * lrg_gpu_compute_dispatch_indirect:
 * @self: an #LrgGpuCompute
 * @program: the program to run
 * @commands: a buffer with three 32-bit counts of work groups
 * @offset: where in @commands they are, a multiple of 4
 *
 * lrg_gpu_compute_dispatch() with counts another program wrote.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_dispatch_indirect (LrgGpuCompute *self,
                                        LrgGpuProgram *program,
                                        LrgGpuBuffer  *commands,
                                        gsize          offset);

/**
 * lrg_gpu_compute_barrier:
 * @self: an #LrgGpuCompute
 * @what: what must be finished
 *
 * Orders the work: what later commands of the kinds in @what read is what
 * earlier programs wrote.  Without one, programs may overlap.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_barrier (LrgGpuCompute *self,
                              LrgGpuBarrier  what);

/**
 * lrg_gpu_compute_flush:
 * @self: an #LrgGpuCompute
 *
 * Hands everything asked for so far to the graphics card.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_flush (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_finish:
 * @self: an #LrgGpuCompute
 *
 * Waits until everything asked for is done.  For tests and offline work.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_finish (LrgGpuCompute *self);

/**
 * lrg_gpu_compute_set_timing:
 * @self: an #LrgGpuCompute
 * @timing: whether sections are timed
 *
 * Switches lrg_gpu_compute_begin_timer() on.  It is off at first: a section
 * waits for the work before it and lets nothing overlap its end, which costs
 * some hundredths of a millisecond.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_set_timing (LrgGpuCompute *self,
                                 gboolean       timing);

/**
 * lrg_gpu_compute_begin_timer:
 * @self: an #LrgGpuCompute
 * @name: name of the section
 *
 * Starts timing on the graphics card's own clock, when
 * lrg_gpu_compute_set_timing() asked for it.  Buffer binding 0 is another one
 * afterwards.  Each name is one section.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_begin_timer (LrgGpuCompute *self,
                                  const gchar   *name);

/**
 * lrg_gpu_compute_end_timer:
 * @self: an #LrgGpuCompute
 * @name: name of the section
 *
 * Ends the section.  Its time is known some frames later.  Buffer binding 0
 * is another one afterwards.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_compute_end_timer (LrgGpuCompute *self,
                                const gchar   *name);

/**
 * lrg_gpu_compute_get_time:
 * @self: an #LrgGpuCompute
 * @name: name of the section
 *
 * The newest time the graphics card reported for the section, without
 * waiting for one.
 *
 * Returns: milliseconds, or -1 while none is known (or the context cannot
 *   tell)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gpu_compute_get_time (LrgGpuCompute *self,
                                  const gchar   *name);

/* ==========================================================================
 * LrgGpuProgram
 * ========================================================================== */

/**
 * lrg_gpu_program_new:
 * @compute: an #LrgGpuCompute
 * @name: what error messages call it
 * @source: GLSL of a compute shader without a `#version` line
 * @defines: (array zero-terminated=1) (nullable): `NAME VALUE` lines to
 *   `#define` before @source
 * @error: return location for a #GError
 *
 * Compiles a program.  The `#version` line and, for OpenGL ES, the
 * precision lines are put in front, so that one source serves both.  Give
 * bindings in the source (`layout(std430, binding = 0) buffer`).
 *
 * Returns: (transfer full) (nullable): the program, or %NULL with the
 *   driver's log in @error
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuProgram * lrg_gpu_program_new (LrgGpuCompute       *compute,
                                     const gchar         *name,
                                     const gchar         *source,
                                     const gchar * const *defines,
                                     GError             **error);

/**
 * lrg_gpu_program_set_int:
 * @self: an #LrgGpuProgram
 * @uniform: name of an `int` uniform
 * @value: the value
 *
 * Sets a uniform; a name the program does not use is ignored.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_program_set_int (LrgGpuProgram *self,
                              const gchar   *uniform,
                              gint           value);

/**
 * lrg_gpu_program_set_ints:
 * @self: an #LrgGpuProgram
 * @uniform: name of an `ivec2`, `ivec3` or `ivec4` uniform
 * @values: (array length=n): the values
 * @n: 1 to 4
 *
 * Sets an integer vector.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_program_set_ints (LrgGpuProgram *self,
                               const gchar   *uniform,
                               const gint    *values,
                               guint          n);

/**
 * lrg_gpu_program_set_float:
 * @self: an #LrgGpuProgram
 * @uniform: name of a `float` uniform
 * @value: the value
 *
 * Sets a uniform; a name the program does not use is ignored.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_program_set_float (LrgGpuProgram *self,
                                const gchar   *uniform,
                                gfloat         value);

/**
 * lrg_gpu_program_set_floats:
 * @self: an #LrgGpuProgram
 * @uniform: name of a `vec2`, `vec3` or `vec4` uniform
 * @values: (array length=n): the values
 * @n: 1 to 4
 *
 * Sets a vector.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_program_set_floats (LrgGpuProgram *self,
                                 const gchar   *uniform,
                                 const gfloat  *values,
                                 guint          n);

/* ==========================================================================
 * LrgGpuBuffer
 * ========================================================================== */

/**
 * lrg_gpu_buffer_new:
 * @compute: an #LrgGpuCompute
 * @size: bytes, more than 0
 * @data: (array length=size) (element-type guint8) (nullable): what it holds
 *   at first, %NULL for zeros
 * @error: return location for a #GError
 *
 * Creates a storage buffer in the memory of the graphics card.
 *
 * Returns: (transfer full) (nullable): the buffer
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuBuffer * lrg_gpu_buffer_new (LrgGpuCompute  *compute,
                                   gsize           size,
                                   gconstpointer   data,
                                   GError        **error);

/**
 * lrg_gpu_buffer_get_size:
 * @self: an #LrgGpuBuffer
 *
 * Returns: its size in bytes
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_gpu_buffer_get_size (LrgGpuBuffer *self);

/**
 * lrg_gpu_buffer_get_gl_id:
 * @self: an #LrgGpuBuffer
 *
 * Returns: the GL name, to use it as a vertex buffer in drawing code; 0 when
 *   its context is not current, or was closed with its window
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gpu_buffer_get_gl_id (LrgGpuBuffer *self);

/**
 * lrg_gpu_buffer_bind:
 * @self: an #LrgGpuBuffer
 * @binding: the `binding` in the program
 *
 * Shows the buffer to the programs that run from now on.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_buffer_bind (LrgGpuBuffer *self,
                          guint         binding);

/**
 * lrg_gpu_buffer_write:
 * @self: an #LrgGpuBuffer
 * @offset: first byte
 * @data: (array length=size) (element-type guint8): the bytes
 * @size: how many
 *
 * Changes a part of the buffer.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_buffer_write (LrgGpuBuffer  *self,
                           gsize          offset,
                           gconstpointer  data,
                           gsize          size);

/**
 * lrg_gpu_buffer_clear:
 * @self: an #LrgGpuBuffer
 *
 * Fills it with zeros.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_buffer_clear (LrgGpuBuffer *self);

/**
 * lrg_gpu_buffer_read:
 * @self: an #LrgGpuBuffer
 * @offset: first byte
 * @size: how many
 * @out: (out caller-allocates) (array length=size) (element-type guint8):
 *   where they go
 *
 * Reads a part now, which waits for the graphics card.  In a frame use
 * lrg_gpu_buffer_read_later().
 *
 * Returns: %FALSE when the range is outside the buffer or the driver refused
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_buffer_read (LrgGpuBuffer *self,
                              gsize         offset,
                              gsize         size,
                              gpointer      out);

/**
 * lrg_gpu_buffer_read_later:
 * @self: an #LrgGpuBuffer
 * @offset: first byte
 * @size: how many
 *
 * Asks for a copy of a part as it is after the work asked for so far.
 * Nothing waits; look at lrg_gpu_readback_is_ready() in the next frames.
 *
 * Returns: (transfer full) (nullable): the copy to come, %NULL when the range
 *   is outside the buffer
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuReadback * lrg_gpu_buffer_read_later (LrgGpuBuffer *self,
                                            gsize         offset,
                                            gsize         size);

/* ==========================================================================
 * LrgGpuReadback
 * ========================================================================== */

/**
 * lrg_gpu_readback_is_ready:
 * @self: an #LrgGpuReadback
 *
 * Returns: %TRUE when lrg_gpu_readback_get_bytes() does not have to wait
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gpu_readback_is_ready (LrgGpuReadback *self);

/**
 * lrg_gpu_readback_get_bytes:
 * @self: an #LrgGpuReadback
 *
 * The copy.  Waits for it when it is not ready.
 *
 * Returns: (transfer none) (nullable): the bytes, %NULL when the driver
 *   refused
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_gpu_readback_get_bytes (LrgGpuReadback *self);

/* ==========================================================================
 * LrgGpuTexture3D
 * ========================================================================== */

/**
 * lrg_gpu_texture3d_new:
 * @compute: an #LrgGpuCompute
 * @format: what a cell holds
 * @width: cells along x
 * @height: cells along y
 * @depth: cells along z
 * @error: return location for a #GError
 *
 * Creates a 3D texture that programs can write and drawing can sample.  It
 * holds zeros and clamps at its edges.
 *
 * Returns: (transfer full) (nullable): the texture
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuTexture3D * lrg_gpu_texture3d_new (LrgGpuCompute      *compute,
                                         LrgGpuTexelFormat   format,
                                         guint               width,
                                         guint               height,
                                         guint               depth,
                                         GError            **error);

/**
 * lrg_gpu_texture3d_get_gl_id:
 * @self: an #LrgGpuTexture3D
 *
 * Returns: the GL name, for drawing code; 0 when its context is not current,
 *   or was closed with its window
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_gpu_texture3d_get_gl_id (LrgGpuTexture3D *self);

/**
 * lrg_gpu_texture3d_write:
 * @self: an #LrgGpuTexture3D
 * @data: (array length=size) (element-type guint8): every cell, x fastest, as
 *   32-bit floats (bytes for %LRG_GPU_TEXEL_RGBA8, 32-bit integers for
 *   %LRG_GPU_TEXEL_R32UI)
 * @size: bytes in @data, exactly as many as that takes
 *
 * Replaces the whole texture.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_texture3d_write (LrgGpuTexture3D *self,
                              gconstpointer    data,
                              gsize            size);

/**
 * lrg_gpu_texture3d_bind_image:
 * @self: an #LrgGpuTexture3D
 * @binding: the `binding` of the `image3D` in the program
 * @writable: whether the program writes it (it may read it too, where the
 *   format allows that)
 *
 * Shows the texture to programs as an image.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_texture3d_bind_image (LrgGpuTexture3D *self,
                                   guint            binding,
                                   gboolean         writable);

/**
 * lrg_gpu_texture3d_bind_sampler:
 * @self: an #LrgGpuTexture3D
 * @unit: the texture unit, the `binding` of the `sampler3D`
 *
 * Shows the texture to programs that sample it.  Unit 0 is left active.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_gpu_texture3d_bind_sampler (LrgGpuTexture3D *self,
                                     guint            unit);

G_END_DECLS
