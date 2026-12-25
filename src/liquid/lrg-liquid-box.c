/* lrg-liquid-box.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thread of honey fills a fiftieth of the box it falls through, and a step
 * goes over the grid thirty times.  find_busy() of lrg-liquid-particles.c does
 * for the processor what this does for the card, with the same margins: what a
 * cell knows reaches some cells further, and what the last step left behind has
 * to be wiped where the liquid has gone.
 */

#include "config.h"

#include <string.h>

#include "lrg-liquid-box-private.h"

#define BINDING (9)

typedef struct
{
	guint32 groups[4];
	gint32  from[4];
	gint32  last_low[4];
	gint32  last_high[4];
	gint32  low[4];
	gint32  high[4];
} CardBox;

struct _LiquidBox
{
	LrgGpuCompute *compute;
	LrgGpuProgram *find;
	LrgGpuProgram *make;
	LrgGpuBuffer  *buffer;
	gint           n[3];
	gboolean       open;       /* all of the grid */
};

#define BOX(access) \
	"layout(std430, binding = 9) " access " buffer Box { uvec4 box_groups; ivec4 box_from; ivec4 last_low; ivec4 last_high; int low[4]; int high[4]; };\n"

/* The first and last cell with a particle; first in each group of them, for the
 * card is slow when all write to one place. */
static const gchar find_glsl[] =
	"layout(local_size_x = 64) in;\n"
	"struct Particle { vec4 a; vec4 v[4]; };\n"
	"layout(std430, binding = 0) readonly buffer Particles { Particle p[]; };\n"
	BOX ("")
	"uniform ivec3 n;\n"
	"uniform vec3 origin;\n"
	"uniform float dx;\n"
	"uniform int slots;\n"
	"shared int least[3];\n"
	"shared int most[3];\n"
	"void main() {\n"
	"	uint k = gl_LocalInvocationIndex;\n"
	"	int i = " LIQUID_ITEM ";\n"
	"	if (k < 3u) { least[k] = 1 << 20; most[k] = -1; }\n"
	"	memoryBarrierShared();\n"
	"	barrier();\n"
	"	if (i < slots && p[i].a.w >= 0.0) {\n"
	"		ivec3 c = clamp(ivec3((p[i].a.xyz - origin) / dx), ivec3(0), n - 1);\n"
	"		for (int a = 0; a < 3; a++) { atomicMin(least[a], c[a]); atomicMax(most[a], c[a]); }\n"
	"	}\n"
	"	memoryBarrierShared();\n"
	"	barrier();\n"
	"	if (k < 3u) { atomicMin(low[k], least[k]); atomicMax(high[k], most[k]); }\n"
	"}\n";

static const gchar make_glsl[] =
	"layout(local_size_x = 1) in;\n"
	BOX ("")
	"uniform ivec3 n;\n"
	"void main() {\n"
	"	ivec3 a = clamp(ivec3(low[0], low[1], low[2]) - 5, ivec3(0), n);\n"
	"	ivec3 b = clamp(ivec3(high[0], high[1], high[2]) + 7, ivec3(1), n + 1);\n"
	"	if (high[0] < 0) { a = n; b = ivec3(0); }\n"
	"	ivec3 f = min(a, last_low.xyz) & ~3;\n"
	"	ivec3 t = max(b, last_high.xyz);\n"
	"	box_from = ivec4(f, 0);\n"
	"	box_groups = uvec4(uvec3(max(t - f + 3, ivec3(0))) / 4u, 0u);\n"
	"	last_low.xyz = a;\n"
	"	last_high.xyz = b;\n"
	"	for (int k = 0; k < 3; k++) { low[k] = 1 << 20; high[k] = -1; }\n"
	"}\n";

void
_lrg_liquid_run_items (LrgGpuCompute *compute,
                       LrgGpuProgram *program,
                       guint          count)
{
	const guint groups = count / 64 + (count % 64 != 0 ? 1 : 0);

	G_STATIC_ASSERT (LIQUID_ROW * 64 == 524288);
	lrg_gpu_compute_dispatch (compute, program, MIN (groups, LIQUID_ROW), (groups + LIQUID_ROW - 1) / LIQUID_ROW, 1);
}

LiquidBox *
_lrg_liquid_box_new (LrgGpuCompute *compute,
                     const gint    *n,
                     const gfloat  *origin,
                     gfloat         dx)
{
	LiquidBox *self;

	if (lrg_gpu_compute_get_max_buffers (compute) <= BINDING)
		return NULL;
	self = g_new0 (LiquidBox, 1);
	self->compute = g_object_ref (compute);
	memcpy (self->n, n, sizeof self->n);
	self->find = lrg_gpu_program_new (compute, "liquid box find", find_glsl, NULL, NULL);
	self->make = lrg_gpu_program_new (compute, "liquid box make", make_glsl, NULL, NULL);
	self->buffer = lrg_gpu_buffer_new (compute, sizeof (CardBox), NULL, NULL);
	if (self->find == NULL || self->make == NULL || self->buffer == NULL)
	{
		_lrg_liquid_box_free (self);
		return NULL;
	}
	lrg_gpu_program_set_ints (self->find, "n", n, 3);
	lrg_gpu_program_set_floats (self->find, "origin", origin, 3);
	lrg_gpu_program_set_float (self->find, "dx", dx);
	lrg_gpu_program_set_ints (self->make, "n", n, 3);
	_lrg_liquid_box_open (self);
	return self;
}

void
_lrg_liquid_box_free (LiquidBox *self)
{
	if (self == NULL)
		return;
	g_clear_object (&self->find);
	g_clear_object (&self->make);
	g_clear_object (&self->buffer);
	g_clear_object (&self->compute);
	g_free (self);
}

LrgGpuProgram *
_lrg_liquid_box_program (LiquidBox           *self,
                         LrgGpuCompute       *compute,
                         const gchar         *name,
                         const gchar         *source,
                         const gchar * const *defines,
                         GError             **error)
{
	static const gchar  node[] = "ivec3(gl_GlobalInvocationID)";
	static const gchar  group[] = "uvec3(gl_WorkGroupID)";
	g_autoptr(GString)  text = NULL;

	if (self == NULL)
		return lrg_gpu_program_new (compute, name, source, defines, error);
	text = g_string_new (source);
	g_string_replace (text, node, "(box_from.xyz + ivec3 (gl_GlobalInvocationID))", 0);
	g_string_replace (text, group, "(uvec3(box_from.xyz) / 4u + uvec3 (gl_WorkGroupID))", 0);
	g_string_prepend (text, BOX ("readonly"));
	return lrg_gpu_program_new (compute, name, text->str, defines, error);
}

void
_lrg_liquid_box_find (LiquidBox    *self,
                      LrgGpuBuffer *particles,
                      guint         slots)
{
	if (self == NULL)
		return;
	self->open = FALSE;
	lrg_gpu_buffer_bind (particles, 0);
	lrg_gpu_buffer_bind (self->buffer, BINDING);
	lrg_gpu_program_set_int (self->find, "slots", (gint) slots);
	_lrg_liquid_run_items (self->compute, self->find, slots);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
	lrg_gpu_compute_dispatch (self->compute, self->make, 1, 1, 1);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_VERTEX);
}

void
_lrg_liquid_box_open (LiquidBox *self)
{
	CardBox all;
	guint   k;

	if (self == NULL)
		return;
	lrg_gpu_buffer_bind (self->buffer, BINDING);
	if (self->open)
		return;
	self->open = TRUE;
	memset (&all, 0, sizeof all);
	for (k = 0; k < 3; k++)
	{
		all.groups[k] = (guint32) (self->n[k] + 4) / 4;
		all.last_high[k] = self->n[k] + 1;
		all.low[k] = 1 << 20;
		all.high[k] = -1;
	}
	lrg_gpu_buffer_write (self->buffer, 0, &all, sizeof all);
}

void
_lrg_liquid_box_run (LiquidBox     *self,
                     LrgGpuCompute *compute,
                     LrgGpuProgram *program,
                     const gint    *n)
{
	if (self == NULL || self->open)
		lrg_gpu_compute_dispatch (compute, program, (guint) (n[0] + 4) / 4, (guint) (n[1] + 4) / 4, (guint) (n[2] + 4) / 4);
	else
		lrg_gpu_compute_dispatch_indirect (compute, program, self->buffer, 0);
	lrg_gpu_compute_barrier (compute, LRG_GPU_BARRIER_STORAGE);
}
