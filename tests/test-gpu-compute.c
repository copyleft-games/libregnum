/* test-gpu-compute.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGpuCompute: in the ordinary window (build-aux/xrun.sh) and without one,
 * where EGL gives a context of its own.  Without a graphics card of the test's
 * own choice the windowless context is Mesa's software renderer.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

#define SKIP_IF_NO_DISPLAY() \
	do { \
		if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) \
		{ \
			g_test_skip ("No display available"); \
			return; \
		} \
	} while (0)

static const gchar *square_source =
	"layout(local_size_x = 64) in;\n"
	"layout(std430, binding = 0) readonly buffer In { float a[]; };\n"
	"layout(std430, binding = 1) writeonly buffer Out { float b[]; };\n"
	"uniform int u_n;\n"
	"uniform float u_add;\n"
	"uniform vec2 u_two;\n"
	"uniform ivec2 u_none;\n"
	"void main ()\n"
	"{\n"
	"	uint i = gl_GlobalInvocationID.x;\n"
	"	if (int (i) < u_n)\n"
	"		b[i] = a[i] * a[i] * float (FACTOR) + u_add + u_two.y + float (u_none.x - u_none.y);\n"
	"}\n";

static const gchar *image_source =
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
	"layout(r32f, binding = 0) uniform image3D u_image;\n"
	"layout(std430, binding = 1) writeonly buffer Out { float b[]; };\n"
	"void main ()\n"
	"{\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	float v = imageLoad (u_image, c).x * 2.0;\n"
	"	imageStore (u_image, c, vec4 (v));\n"
	"	b[c.x + 8 * (c.y + 8 * c.z)] = v + 1.0;\n"
	"}\n";

/* Everything once, in whatever context @c has. */
static void
check_all (LrgGpuCompute *c)
{
	const gchar * const          defines[] = { "FACTOR 3", NULL };
	const gfloat                 two[2] = { 100.0f, 0.25f };
	const gint                   sevens[2] = { 7, 7 };
	const guint                  n = 100000;
	g_autoptr(GError)            error = NULL;
	g_autoptr(LrgGpuProgram)     square = NULL;
	g_autoptr(LrgGpuProgram)     bad = NULL;
	g_autoptr(LrgGpuProgram)     image = NULL;
	g_autoptr(LrgGpuBuffer)      in = NULL;
	g_autoptr(LrgGpuBuffer)      out = NULL;
	g_autoptr(LrgGpuBuffer)      command = NULL;
	g_autoptr(LrgGpuTexture3D)   texture = NULL;
	g_autoptr(LrgGpuReadback)    later = NULL;
	g_autofree gfloat           *a = g_new (gfloat, n);
	g_autofree gfloat           *b = g_new (gfloat, n);
	guint32                      groups[3] = { (100000 + 63) / 64, 1, 1 };
	gfloat                       cells[512];
	const gfloat                *copy;
	gint                         major = 0;
	gint                         minor = 0;
	gboolean                     es;
	guint                        polls = 0;
	guint                        i;

	es = lrg_gpu_compute_get_version (c, &major, &minor);
	g_test_message ("%s, OpenGL%s %d.%d%s", lrg_gpu_compute_get_renderer (c), es ? " ES" : "", major, minor,
	                lrg_gpu_compute_is_software (c) ? " (software)" : "");
	g_assert_cmpint (major * 10 + minor, >=, es ? 31 : 43);
	g_assert_cmpuint (lrg_gpu_compute_get_max_buffer_size (c), >=, 1u << 27);

	bad = lrg_gpu_program_new (c, "bad", "void main () { nonsense; }", NULL, &error);
	g_assert_null (bad);
	g_assert_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_COMPILE);
	g_assert_nonnull (strstr (error->message, "nonsense"));
	g_clear_error (&error);

	for (i = 0; i < n; i++)
		a[i] = (gfloat) (i % 1000u) * 0.01f;
	square = lrg_gpu_program_new (c, "square", square_source, defines, &error);
	g_assert_no_error (error);
	in = lrg_gpu_buffer_new (c, n * sizeof (gfloat), a, &error);
	g_assert_no_error (error);
	out = lrg_gpu_buffer_new (c, n * sizeof (gfloat), NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_gpu_buffer_read (out, 0, n * sizeof (gfloat), b));
	for (i = 0; i < n; i++)
		g_assert_cmpfloat (b[i], ==, 0.0f);
	g_assert_cmpuint (lrg_gpu_buffer_get_size (out), ==, n * sizeof (gfloat));
	g_assert_cmpuint (lrg_gpu_buffer_get_gl_id (out), !=, lrg_gpu_buffer_get_gl_id (in));
	g_assert_cmpuint (lrg_gpu_compute_get_max_buffers (c), >=, 4);
	g_assert_true (lrg_gpu_compute_make_current (c));
	lrg_gpu_compute_flush (c);
	g_assert_false (lrg_gpu_buffer_read (out, n * sizeof (gfloat) - 4u, 8, b));

	lrg_gpu_program_set_int (square, "u_n", (gint) n);
	lrg_gpu_program_set_float (square, "u_add", 0.5f);
	lrg_gpu_program_set_floats (square, "u_two", two, 2);
	lrg_gpu_program_set_ints (square, "u_none", sevens, 2);
	lrg_gpu_program_set_float (square, "u_not_there", 1.0f);
	g_assert_cmpfloat (lrg_gpu_compute_get_time (c, "square"), ==, -1.0);
	lrg_gpu_compute_set_timing (c, TRUE);
	lrg_gpu_compute_begin_timer (c, "square");
	lrg_gpu_buffer_bind (in, 0);
	lrg_gpu_buffer_bind (out, 1);
	lrg_gpu_compute_dispatch (c, square, groups[0], 1, 1);
	lrg_gpu_compute_end_timer (c, "square");
	lrg_gpu_compute_barrier (c, LRG_GPU_BARRIER_TRANSFER | LRG_GPU_BARRIER_STORAGE);
	later = lrg_gpu_buffer_read_later (out, 0, n * sizeof (gfloat));
	while (!lrg_gpu_readback_is_ready (later))
	{
		polls++;
		g_usleep (100);
		g_assert_cmpuint (polls, <, 100000);
	}
	copy = g_bytes_get_data (lrg_gpu_readback_get_bytes (later), NULL);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat_with_epsilon (copy[i], a[i] * a[i] * 3.0f + 0.75f, 1e-4f);
	lrg_gpu_compute_finish (c);
	if (!es)
		g_assert_cmpfloat (lrg_gpu_compute_get_time (c, "square"), >, 0.0);
	lrg_gpu_buffer_bind (in, 0);

	/* Copies that are waited for together come together: whoever asks from the
	 * oldest on, once a frame, would never catch up when each only began to be
	 * watched with the first question about it. */
	{
		LrgGpuReadback *line[4];

		for (i = 0; i < G_N_ELEMENTS (line); i++)
			line[i] = lrg_gpu_buffer_read_later (out, 0, n * sizeof (gfloat));
		for (polls = 0; !lrg_gpu_readback_is_ready (line[0]); polls++)
		{
			g_usleep (100);
			g_assert_cmpuint (polls, <, 100000);
		}
		/* there is work for the card behind them, so a question that only now
		 * began would find it busy */
		for (i = 0; i < 200; i++)
			lrg_gpu_compute_dispatch (c, square, groups[0], 1, 1);
		for (i = 1; i < G_N_ELEMENTS (line); i++)
			g_assert_true (lrg_gpu_readback_is_ready (line[i]));
		/* let go in any order, one that nobody ever asked about too */
		g_object_unref (lrg_gpu_buffer_read_later (out, 0, 64));
		g_object_unref (line[2]);
		copy = g_bytes_get_data (lrg_gpu_readback_get_bytes (line[3]), NULL);
		g_assert_cmpfloat_with_epsilon (copy[7], a[7] * a[7] * 3.0f + 0.75f, 1e-4f);
		g_object_unref (line[0]);
		g_object_unref (line[1]);
		g_object_unref (line[3]);
	}

	/* the same with counts from a buffer, over changed input */
	lrg_gpu_buffer_write (in, 40, &two[0], sizeof (gfloat));
	lrg_gpu_buffer_clear (out);
	command = lrg_gpu_buffer_new (c, sizeof groups, groups, &error);
	g_assert_no_error (error);
	lrg_gpu_compute_dispatch_indirect (c, square, command, 0);
	lrg_gpu_compute_barrier (c, LRG_GPU_BARRIER_TRANSFER);
	g_assert_true (lrg_gpu_buffer_read (out, 0, n * sizeof (gfloat), b));
	g_assert_cmpfloat_with_epsilon (b[10], 30000.75f, 0.01f);
	g_assert_cmpfloat_with_epsilon (b[n - 1u], a[n - 1u] * a[n - 1u] * 3.0f + 0.75f, 1e-4f);

	/* a texture that is read and written */
	for (i = 0; i < 512; i++)
		cells[i] = (gfloat) i;
	texture = lrg_gpu_texture3d_new (c, LRG_GPU_TEXEL_R32F, 8, 8, 8, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gpu_texture3d_get_gl_id (texture), !=, 0);
	lrg_gpu_texture3d_write (texture, cells, sizeof cells);
	image = lrg_gpu_program_new (c, "image", image_source, NULL, &error);
	g_assert_no_error (error);
	lrg_gpu_texture3d_bind_image (texture, 0, TRUE);
	lrg_gpu_texture3d_bind_sampler (texture, 3);
	lrg_gpu_compute_dispatch (c, image, 2, 2, 2);
	lrg_gpu_compute_barrier (c, LRG_GPU_BARRIER_IMAGE | LRG_GPU_BARRIER_TEXTURE);
	lrg_gpu_compute_dispatch (c, image, 2, 2, 2);
	lrg_gpu_compute_barrier (c, LRG_GPU_BARRIER_TRANSFER);
	g_assert_true (lrg_gpu_buffer_read (out, 0, sizeof cells, cells));
	for (i = 0; i < 512; i++)
		g_assert_cmpfloat (cells[i], ==, (gfloat) i * 4.0f + 1.0f);
}

/* More work groups than any context allows are refused aloud; the driver alone
 * would do nothing and say nothing. */
static void
check_too_many (LrgGpuCompute *c)
{
	const gchar              *source = "layout(local_size_x = 1) in;\n"
	                                   "layout(std430, binding = 0) buffer Count { uint n; };\n"
	                                   "void main () { atomicAdd (n, 1u); }\n";
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGpuProgram)  count = lrg_gpu_program_new (c, "count", source, NULL, &error);
	g_autoptr(LrgGpuBuffer)   buffer = NULL;
	guint32                   n = 0;

	g_assert_no_error (error);
	buffer = lrg_gpu_buffer_new (c, 4, NULL, &error);
	g_assert_no_error (error);
	lrg_gpu_buffer_bind (buffer, 0);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*work groups*");
	lrg_gpu_compute_dispatch (c, count, G_MAXUINT, 1, 1);
	g_test_assert_expected_messages ();
	lrg_gpu_compute_dispatch (c, count, 65535, 1, 1);
	lrg_gpu_compute_barrier (c, LRG_GPU_BARRIER_TRANSFER);
	g_assert_true (lrg_gpu_buffer_read (buffer, 0, 4, &n));
	g_assert_cmpuint (n, ==, 65535);
}

static void
test_reasons (void)
{
	g_autofree gchar         *reason = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGpuCompute)  none = NULL;

	/* no window is open here */
	g_assert_false (lrg_gpu_compute_is_available (&reason));
	g_assert_nonnull (strstr (reason, "window"));
	g_setenv ("LRG_GPU_COMPUTE", "0", TRUE);
	none = lrg_gpu_compute_new_windowless (&error);
	g_unsetenv ("LRG_GPU_COMPUTE");
	g_assert_null (none);
	g_assert_error (error, LRG_GPU_COMPUTE_ERROR, LRG_GPU_COMPUTE_ERROR_UNSUPPORTED);
}

static void
test_windowless (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) c = lrg_gpu_compute_new_windowless (&error);

	if (c == NULL)
	{
		g_test_skip (error->message);
		return;
	}
	check_all (c);
	check_too_many (c);
}

/* As a small device has it: OpenGL ES 3.1.  Mesa can be told to have no more,
 * before it makes its first context, so a process of its own does it. */
static void
test_es (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) c = NULL;

	if (!g_test_subprocess ())
	{
		/* a child that skips counts as one that failed: so it is asked here */
		c = lrg_gpu_compute_new_windowless (&error);
		if (c == NULL)
		{
			g_test_skip (error->message);
			return;
		}
		g_clear_object (&c);
		g_setenv ("MESA_GL_VERSION_OVERRIDE", "3.3", TRUE);
		g_setenv ("MESA_GLES_VERSION_OVERRIDE", "3.1", TRUE);
		g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
		g_unsetenv ("MESA_GL_VERSION_OVERRIDE");
		g_unsetenv ("MESA_GLES_VERSION_OVERRIDE");
		g_test_trap_assert_passed ();
		return;
	}
	c = lrg_gpu_compute_new_windowless (&error);
	if (c == NULL || !lrg_gpu_compute_get_version (c, NULL, NULL))
	{
		g_print ("# %s\n", c == NULL ? error->message : "this driver has only desktop OpenGL");
		return;
	}
	check_all (c);
	check_too_many (c);
}

static gpointer
other_thread (gpointer data)
{
	test_windowless ();
	return NULL;
}

/* A worker has a context of its own. */
static void
test_windowless_thread (void)
{
	g_thread_join (g_thread_new ("compute", other_thread, NULL));
}

/* raylib sends rows without gaps between them, also after a 3D texture was
 * written: it says so to GL only when it makes a texture. */
static void
check_unpacking (LrgGpuCompute *c)
{
	const gfloat               cell[1] = { 1.0f };
	guint8                     gray[32] = { 0 };
	const Image                image = { gray, 5, 3, 1, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE };
	const Texture2D            texture = LoadTextureFromImage (image);
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgGpuTexture3D) cells = NULL;
	Image                      back;
	guint                      i;

	cells = lrg_gpu_texture3d_new (c, LRG_GPU_TEXEL_R32F, 1, 1, 1, &error);
	g_assert_no_error (error);
	lrg_gpu_texture3d_write (cells, cell, sizeof cell);
	for (i = 0; i < 15; i++)
		gray[i] = (guint8) (10 + i);
	UpdateTexture (texture, gray);
	back = LoadImageFromTexture (texture);
	for (i = 0; i < 15; i++)
		g_assert_cmpint (((guint8 *) back.data)[i], ==, 10 + (gint) i);
	UnloadImage (back);
	UnloadTexture (texture);
}

static void
test_window (void)
{
	g_autoptr(LrgGpuCompute) c = NULL;
	g_autoptr(GError)        error = NULL;
	Color                    pixel;
	Image                    shot;

	SKIP_IF_NO_DISPLAY ();
	SetTraceLogLevel (LOG_ERROR);
	InitWindow (64, 64, "compute");
	if (!IsWindowReady ())
	{
		g_test_skip ("No window");
		return;
	}
	c = lrg_gpu_compute_new (&error);
	if (c == NULL)
	{
		g_test_skip (error->message);
		CloseWindow ();
		return;
	}
	check_all (c);
	g_assert_true (lrg_gpu_compute_is_available (NULL));
	check_unpacking (c);

	/* drawing goes on as if nothing had happened */
	BeginDrawing ();
	ClearBackground (BLACK);
	DrawRectangle (0, 0, 64, 64, (Color) { 200, 40, 10, 255 });
	rlDrawRenderBatchActive ();
	shot = LoadImageFromScreen ();
	EndDrawing ();
	pixel = GetImageColor (shot, 32, 32);
	g_assert_cmpint (pixel.r, ==, 200);
	g_assert_cmpint (pixel.g, ==, 40);
	UnloadImage (shot);
	g_clear_object (&c);
	CloseWindow ();
}

#define N_OF_EACH (16)

/* What is let go after its window was closed leaves the next window's things
 * alone, which have the same numbers. */
static void
test_window_again (void)
{
	const gfloat                   min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                   size[3] = { 0.2f, 0.2f, 0.2f };
	const Camera3D                 camera = { { 0.1f, 0.3f, 0.8f }, { 0.1f, 0.1f, 0.1f }, { 0.0f, 1.0f, 0.0f }, 45.0f, CAMERA_PERSPECTIVE };
	const gchar                   *source = "layout(local_size_x = 1) in;\nvoid main () { }\n";
	g_autoptr(LrgLiquidParticles)  liquid = NULL;
	g_autoptr(LrgLiquidRenderer)   renderer = lrg_liquid_renderer_new ();
	g_autoptr(LrgLiquidRenderer)   dropped = lrg_liquid_renderer_new ();
	g_autoptr(LrgSurfaceDropsRenderer) lenses = lrg_surface_drops_renderer_new ();
	g_autoptr(LrgSurfaceDropsRenderer) gone = lrg_surface_drops_renderer_new ();
	g_autoptr(LrgLightSet)         lights = lrg_light_set_new ();
	const gfloat                   corners[12] = { 0.0f, 0.0f, 0.1f, 0.2f, 0.0f, 0.1f, 0.2f, 0.2f, 0.1f, 0.0f, 0.2f, 0.1f };
	const guint32                  sides[6] = { 0, 1, 2, 0, 2, 3 };
	g_autoptr(LrgMeshData)         pane = lrg_mesh_data_new_from_triangles (corners, 12, sides, 6, NULL);
	g_autoptr(LrgSurfaceDrops)     drops = NULL;
	const gfloat                   top[3] = { 0.1f, 0.1f, 0.1f };
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgGpuCompute)       c = NULL;
	LrgGpuBuffer                  *buffers[N_OF_EACH];
	LrgGpuProgram                 *programs[N_OF_EACH];
	LrgGpuTexture3D               *textures[N_OF_EACH];
	LrgGpuReadback                *later;
	guint                          new_buffers[N_OF_EACH * 4];
	Shader                         new_programs[N_OF_EACH * 2];
	Texture2D                      new_textures[N_OF_EACH * 4];
	Image                          image;
	guint8                       (*is_buffer) (guint id);
	guint8                       (*is_program) (guint id);
	guint8                       (*is_texture) (guint id);
	guint                          i;

	SKIP_IF_NO_DISPLAY ();
	SetTraceLogLevel (LOG_ERROR);
	InitWindow (64, 64, "first");
	if (!IsWindowReady () || (c = lrg_gpu_compute_new (&error)) == NULL)
	{
		g_test_skip (error != NULL ? error->message : "No window");
		if (IsWindowReady ())
			CloseWindow ();
		return;
	}
	for (i = 0; i < N_OF_EACH; i++)
	{
		buffers[i] = lrg_gpu_buffer_new (c, 64, NULL, &error);
		g_assert_no_error (error);
		programs[i] = lrg_gpu_program_new (c, "nothing", source, NULL, &error);
		g_assert_no_error (error);
		textures[i] = lrg_gpu_texture3d_new (c, LRG_GPU_TEXEL_R32F, 2, 2, 2, &error);
		g_assert_no_error (error);
	}
	later = lrg_gpu_buffer_read_later (buffers[0], 0, 64);
	(void) lrg_gpu_readback_is_ready (later);
	liquid = lrg_liquid_particles_new (NULL, min, size, 0.02f, 9000, LRG_AIR_BACKEND_CPU, NULL, &error);
	g_assert_no_error (error);
	lrg_liquid_particles_add_box (liquid, 0, min, size, NULL);
	/* the window is small, and so are they in it */
	lrg_surface_drops_renderer_set_smallest (lenses, 0.1f);
	lrg_surface_drops_renderer_set_smallest (gone, 0.1f);
	drops = lrg_surface_drops_new (pane, NULL, 0.0f, 100, NULL);
	g_assert_true (lrg_surface_drops_add (drops, top, 0.05f, 30e-9, NULL, 0.0f));
	BeginDrawing ();
	BeginMode3D (camera);
	g_assert_true (lrg_liquid_renderer_draw (renderer, liquid, NULL));
	g_assert_true (lrg_liquid_renderer_draw (dropped, liquid, NULL));
	g_assert_cmpuint (lrg_surface_drops_renderer_draw (lenses, drops, lights), >, 0);
	g_assert_cmpuint (lrg_surface_drops_renderer_draw (gone, drops, lights), >, 0);
	EndMode3D ();
	EndDrawing ();
	CloseWindow ();

	InitWindow (64, 64, "second");
	g_assert_true (IsWindowReady ());
	is_buffer = (guint8 (*) (guint)) rlGetProcAddress ("glIsBuffer");
	is_program = (guint8 (*) (guint)) rlGetProcAddress ("glIsProgram");
	is_texture = (guint8 (*) (guint)) rlGetProcAddress ("glIsTexture");
	image = GenImageColor (4, 4, RED);
	for (i = 0; i < G_N_ELEMENTS (new_textures); i++)
		new_textures[i] = LoadTextureFromImage (image);
	for (i = 0; i < G_N_ELEMENTS (new_buffers); i++)
		new_buffers[i] = rlLoadVertexBuffer (NULL, 64, TRUE);
	for (i = 0; i < G_N_ELEMENTS (new_programs); i++)
		new_programs[i] = LoadShaderFromMemory (NULL, "#version 330\nout vec4 c;\nvoid main () { c = vec4 (0.5); }\n");
	UnloadImage (image);

	g_assert_cmpuint (lrg_gpu_buffer_get_gl_id (buffers[0]), ==, 0);
	g_assert_cmpuint (lrg_gpu_texture3d_get_gl_id (textures[0]), ==, 0);
	g_assert_false (lrg_gpu_compute_make_current (c));
	g_object_unref (later);
	for (i = 0; i < N_OF_EACH; i++)
	{
		g_object_unref (buffers[i]);
		g_object_unref (programs[i]);
		g_object_unref (textures[i]);
	}
	g_clear_object (&dropped);
	g_clear_object (&gone);
	/* this one is used on, with all of it made anew */
	BeginDrawing ();
	BeginMode3D (camera);
	g_assert_true (lrg_liquid_renderer_draw (renderer, liquid, NULL));
	g_assert_cmpuint (lrg_surface_drops_renderer_draw (lenses, drops, lights), >, 0);
	EndMode3D ();
	EndDrawing ();
	lrg_liquid_renderer_release_gpu (renderer);
	lrg_surface_drops_renderer_release_gpu (lenses);
	for (i = 0; i < G_N_ELEMENTS (new_textures); i++)
		g_assert_true (is_texture (new_textures[i].id));
	for (i = 0; i < G_N_ELEMENTS (new_buffers); i++)
		g_assert_true (is_buffer (new_buffers[i]));
	for (i = 0; i < G_N_ELEMENTS (new_programs); i++)
	{
		g_assert_true (is_program (new_programs[i].id));
		UnloadShader (new_programs[i]);
	}

	/* and one made here computes */
	g_clear_object (&c);
	c = lrg_gpu_compute_new (&error);
	g_assert_no_error (error);
	check_too_many (c);
	g_clear_object (&c);
	CloseWindow ();
}

int
main (int   argc,
      char *argv[])
{
	/* the real graphics card is for bin/gpu and for those who ask */
	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/gpu-compute/reasons", test_reasons);
	g_test_add_func ("/gpu-compute/windowless", test_windowless);
	g_test_add_func ("/gpu-compute/windowless-thread", test_windowless_thread);
	g_test_add_func ("/gpu-compute/es", test_es);
	g_test_add_func ("/gpu-compute/window", test_window);
	g_test_add_func ("/gpu-compute/window-again", test_window_again);
	return g_test_run ();
}
