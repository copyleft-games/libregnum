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
	g_test_add_func ("/gpu-compute/window", test_window);
	return g_test_run ();
}
