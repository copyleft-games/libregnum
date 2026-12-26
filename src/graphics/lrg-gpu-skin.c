/* lrg-gpu-skin.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One vertex program with transform feedback: resting positions, normals
 * and tangents, joints and weights come in from a buffer of our own, the
 * posed ones go out into the buffers raylib made for the mesh.
 */

#include "config.h"

#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-gpu-skin-private.h"
#include "lrg-glsl.h"
#include "lrg-glsl-private.h"

#define GL_ARRAY_BUFFER_              (0x8892)
#define GL_UNIFORM_BUFFER_            (0x8A11)
#define GL_TRANSFORM_FEEDBACK_BUFFER_ (0x8C8E)
#define GL_SEPARATE_ATTRIBS_          (0x8C8D)
#define GL_RASTERIZER_DISCARD_        (0x8C89)
#define GL_STATIC_DRAW_               (0x88E4)
#define GL_STREAM_DRAW_               (0x88E0)
#define GL_FLOAT_                     (0x1406)
#define GL_POINTS_                    (0x0000)
#define GL_VERTEX_SHADER_             (0x8B31)
#define GL_FRAGMENT_SHADER_           (0x8B30)
#define GL_COMPILE_STATUS_            (0x8B81)
#define GL_LINK_STATUS_               (0x8B82)
#define GL_INVALID_INDEX_             (0xFFFFFFFFu)

/* 3 position, 3 normal, 4 tangent, 4 joints, 4 weights */
#define STRIDE (18)

static const gchar skin_vs[] =
	LRG_GLSL_HEADER
	"layout (location = 0) in vec3 position;\n"
	"layout (location = 1) in vec3 normal;\n"
	"layout (location = 2) in vec4 tangent;\n"
	"layout (location = 3) in vec4 joints;\n"
	"layout (location = 4) in vec4 weights;\n"
	"layout (std140) uniform Palette { vec4 rows[768]; };\n"
	"out vec3 outPosition;\n"
	"out vec3 outNormal;\n"
	"out vec4 outTangent;\n"
	"void main () {\n"
	"    vec4 r0 = vec4 (0.0);\n"
	"    vec4 r1 = vec4 (0.0);\n"
	"    vec4 r2 = vec4 (0.0);\n"
	"    for (int i = 0; i < 4; i++) {\n"
	"        int b = int (joints[i] + 0.5) * 3;\n"
	"        r0 += rows[b] * weights[i];\n"
	"        r1 += rows[b + 1] * weights[i];\n"
	"        r2 += rows[b + 2] * weights[i];\n"
	"    }\n"
	"    vec4 p = vec4 (position, 1.0);\n"
	"    outPosition = vec3 (dot (r0, p), dot (r1, p), dot (r2, p));\n"
	"    vec3 n = vec3 (dot (r0.xyz, normal), dot (r1.xyz, normal), dot (r2.xyz, normal));\n"
	"    vec3 t = vec3 (dot (r0.xyz, tangent.xyz), dot (r1.xyz, tangent.xyz), dot (r2.xyz, tangent.xyz));\n"
	"    outNormal = n / max (length (n), 1e-8);\n"
	"    outTangent = vec4 (t / max (length (t), 1e-8), tangent.w);\n"
	"    gl_Position = vec4 (0.0);\n"
	"}\n";

static const gchar skin_fs[] =
	LRG_GLSL_HEADER
	"out vec4 finalColor;\n"
	"void main () { finalColor = vec4 (0.0); }\n";

/* rlgl wraps none of what this takes */
static struct
{
	gboolean tried, ok;
	void  (*gen_buffers) (gint, guint *);
	void  (*delete_buffers) (gint, const guint *);
	void  (*bind_buffer) (guint, guint);
	void  (*buffer_data) (guint, gssize, const void *, guint);
	void  (*gen_vertex_arrays) (gint, guint *);
	void  (*delete_vertex_arrays) (gint, const guint *);
	void  (*bind_vertex_array) (guint);
	void  (*vertex_attrib_pointer) (guint, gint, guint, guint8, gint, const void *);
	void  (*enable_vertex_attrib_array) (guint);
	guint (*create_shader) (guint);
	void  (*shader_source) (guint, gint, const gchar *const *, const gint *);
	void  (*compile_shader) (guint);
	void  (*get_shaderiv) (guint, guint, gint *);
	void  (*delete_shader) (guint);
	guint (*create_program) (void);
	void  (*attach_shader) (guint, guint);
	void  (*link_program) (guint);
	void  (*get_programiv) (guint, guint, gint *);
	void  (*delete_program) (guint);
	void  (*use_program) (guint);
	guint (*get_uniform_block_index) (guint, const gchar *);
	void  (*uniform_block_binding) (guint, guint, guint);
	void  (*feedback_varyings) (guint, gint, const gchar *const *, guint);
	void  (*bind_buffer_base) (guint, guint, guint);
	void  (*begin_feedback) (guint);
	void  (*end_feedback) (void);
	void  (*draw_arrays) (guint, gint, gint);
	void  (*enable) (guint);
	void  (*disable) (guint);
} gl;

static gboolean
load_gl (void)
{
	if (!IsWindowReady ())
		return FALSE;
	if (gl.tried)
		return gl.ok;
	gl.tried = TRUE;
	gl.ok = TRUE;
#define LOAD(field, name) \
	G_STMT_START { \
		gl.field = (__typeof__ (gl.field)) rlGetProcAddress (name); \
		gl.ok = gl.ok && gl.field != NULL; \
	} G_STMT_END
	LOAD (gen_buffers, "glGenBuffers");
	LOAD (delete_buffers, "glDeleteBuffers");
	LOAD (bind_buffer, "glBindBuffer");
	LOAD (buffer_data, "glBufferData");
	LOAD (gen_vertex_arrays, "glGenVertexArrays");
	LOAD (delete_vertex_arrays, "glDeleteVertexArrays");
	LOAD (bind_vertex_array, "glBindVertexArray");
	LOAD (vertex_attrib_pointer, "glVertexAttribPointer");
	LOAD (enable_vertex_attrib_array, "glEnableVertexAttribArray");
	LOAD (create_shader, "glCreateShader");
	LOAD (shader_source, "glShaderSource");
	LOAD (compile_shader, "glCompileShader");
	LOAD (get_shaderiv, "glGetShaderiv");
	LOAD (delete_shader, "glDeleteShader");
	LOAD (create_program, "glCreateProgram");
	LOAD (attach_shader, "glAttachShader");
	LOAD (link_program, "glLinkProgram");
	LOAD (get_programiv, "glGetProgramiv");
	LOAD (delete_program, "glDeleteProgram");
	LOAD (use_program, "glUseProgram");
	LOAD (get_uniform_block_index, "glGetUniformBlockIndex");
	LOAD (uniform_block_binding, "glUniformBlockBinding");
	LOAD (feedback_varyings, "glTransformFeedbackVaryings");
	LOAD (bind_buffer_base, "glBindBufferBase");
	LOAD (begin_feedback, "glBeginTransformFeedback");
	LOAD (end_feedback, "glEndTransformFeedback");
	LOAD (draw_arrays, "glDrawArrays");
	LOAD (enable, "glEnable");
	LOAD (disable, "glDisable");
#undef LOAD
	return gl.ok;
}

typedef struct
{
	guint vao;
	guint rest;            /* buffer of STRIDE floats per vertex */
	guint out[3];          /* the mesh's own: position, normal, tangent (0: none) */
	guint spare;           /* takes a normal or tangent the mesh has no buffer for */
	gint  n_vertices;
	gint  mesh;            /* its number in the model */
	guint moved;           /* positions, then normals, of a resting shape that changes; 0: none */
} Part;

struct _LrgGpuSkin
{
	GArray *parts;
	guint   palette;       /* uniform buffer */
};

/* One program for the whole process, as long as anything is skinned. */
static guint program = 0;
static guint program_users = 0;

static guint
compile_stage (guint        type,
               const gchar *text)
{
	g_autofree gchar *source = lrg_glsl_prepare_source (text, NULL);
	const gchar      *lines = source;
	guint             id = gl.create_shader (type);
	gint              good = 0;

	gl.shader_source (id, 1, &lines, NULL);
	gl.compile_shader (id);
	gl.get_shaderiv (id, GL_COMPILE_STATUS_, &good);
	if (good)
		return id;
	gl.delete_shader (id);
	return 0;
}

static gboolean
acquire_program (void)
{
	static const gchar *const varyings[] = { "outPosition", "outNormal", "outTangent" };
	guint                     vs, fs, block = GL_INVALID_INDEX_;
	gint                      good = 0;

	if (program != 0)
	{
		program_users++;
		return TRUE;
	}
	vs = compile_stage (GL_VERTEX_SHADER_, skin_vs);
	fs = compile_stage (GL_FRAGMENT_SHADER_, skin_fs);
	if (vs != 0 && fs != 0)
	{
		program = gl.create_program ();
		gl.attach_shader (program, vs);
		gl.attach_shader (program, fs);
		gl.feedback_varyings (program, 3, varyings, GL_SEPARATE_ATTRIBS_);
		gl.link_program (program);
		gl.get_programiv (program, GL_LINK_STATUS_, &good);
		if (good)
			block = gl.get_uniform_block_index (program, "Palette");
	}
	if (vs != 0)
		gl.delete_shader (vs);
	if (fs != 0)
		gl.delete_shader (fs);
	if (block == GL_INVALID_INDEX_)
	{
		if (program != 0)
			gl.delete_program (program);
		program = 0;
		return FALSE;
	}
	gl.uniform_block_binding (program, block, 0);
	program_users = 1;
	return TRUE;
}

static void
release_program (void)
{
	if (program_users == 0 || --program_users > 0)
		return;
	if (IsWindowReady ())
		gl.delete_program (program);
	program = 0;
}

static void
add_part (GArray     *parts,
          const Mesh *mesh,
          gint        number)
{
	static const gint  sizes[5] = { 3, 3, 4, 4, 4 };
	g_autofree gfloat *data = NULL;
	Part               part;
	gsize              offset = 0;
	gint               i;
	guint              k;

	if (mesh->boneIndices == NULL || mesh->boneWeights == NULL || mesh->vertices == NULL || mesh->vboId == NULL ||
	    mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION] == 0 || mesh->vertexCount <= 0)
		return;
	memset (&part, 0, sizeof part);
	part.n_vertices = mesh->vertexCount;
	part.mesh = number;
	part.out[0] = mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION];
	part.out[1] = mesh->normals != NULL ? mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL] : 0;
	part.out[2] = mesh->tangents != NULL ? mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TANGENT] : 0;

	data = g_new0 (gfloat, (gsize) mesh->vertexCount * STRIDE);
	for (i = 0; i < mesh->vertexCount; i++)
	{
		gfloat *v = data + (gsize) i * STRIDE;
		gfloat  sum = 0.0f;

		memcpy (v, mesh->vertices + 3 * i, 3 * sizeof (gfloat));
		if (mesh->normals != NULL)
			memcpy (v + 3, mesh->normals + 3 * i, 3 * sizeof (gfloat));
		if (mesh->tangents != NULL)
			memcpy (v + 6, mesh->tangents + 4 * i, 4 * sizeof (gfloat));
		for (k = 0; k < 4; k++)
			sum += mesh->boneWeights[4 * i + (gint) k];
		for (k = 0; k < 4; k++)
		{
			v[10 + k] = (gfloat) mesh->boneIndices[4 * i + (gint) k];
			v[14 + k] = sum > 0.0f ? mesh->boneWeights[4 * i + (gint) k] / sum : (k == 0 ? 1.0f : 0.0f);
		}
	}

	gl.gen_vertex_arrays (1, &part.vao);
	gl.gen_buffers (1, &part.rest);
	gl.bind_vertex_array (part.vao);
	gl.bind_buffer (GL_ARRAY_BUFFER_, part.rest);
	gl.buffer_data (GL_ARRAY_BUFFER_, (gssize) mesh->vertexCount * STRIDE * (gssize) sizeof (gfloat), data,
	                GL_STATIC_DRAW_);
	for (k = 0; k < 5; k++)
	{
		gl.enable_vertex_attrib_array (k);
		gl.vertex_attrib_pointer (k, sizes[k], GL_FLOAT_, 0, STRIDE * (gint) sizeof (gfloat),
		                          (const guint8 *) NULL + offset);
		offset += (gsize) sizes[k] * sizeof (gfloat);
	}
	gl.bind_vertex_array (0);
	if (part.out[1] == 0 || part.out[2] == 0)
	{
		/* every output needs a buffer, and no buffer may take two */
		gl.gen_buffers (1, &part.spare);
		gl.bind_buffer (GL_ARRAY_BUFFER_, part.spare);
		gl.buffer_data (GL_ARRAY_BUFFER_, (gssize) mesh->vertexCount * 7 * (gssize) sizeof (gfloat), NULL,
		                GL_STREAM_DRAW_);
	}
	gl.bind_buffer (GL_ARRAY_BUFFER_, 0);
	g_array_append_val (parts, part);
}

LrgGpuSkin *
_lrg_gpu_skin_new (const Model *model)
{
	LrgGpuSkin *self;
	gint        i;

	if (model == NULL || !load_gl ())
		return NULL;
	for (i = 0; i < model->meshCount; i++)
	{
		const Mesh *mesh = &model->meshes[i];

		/* a mesh that lacks both would need two spare buffers */
		if (mesh->boneIndices != NULL && mesh->normals == NULL)
			return NULL;
	}
	if (!acquire_program ())
		return NULL;
	rlDrawRenderBatchActive ();
	self = g_new0 (LrgGpuSkin, 1);
	self->parts = g_array_new (FALSE, FALSE, sizeof (Part));
	for (i = 0; i < model->meshCount; i++)
		add_part (self->parts, &model->meshes[i], i);
	if (self->parts->len == 0)
	{
		_lrg_gpu_skin_free (self);
		return NULL;
	}
	gl.gen_buffers (1, &self->palette);
	return self;
}

void
_lrg_gpu_skin_change_rest (LrgGpuSkin *self,
                           gint        mesh_index,
                           const Mesh *mesh)
{
	guint i;

	g_return_if_fail (self != NULL && mesh != NULL);
	for (i = 0; i < self->parts->len; i++)
	{
		Part        *part = &g_array_index (self->parts, Part, i);
		const gssize size = (gssize) part->n_vertices * 3 * (gssize) sizeof (gfloat);
		const gsize  normals = (gsize) size;
		guint        k;

		if (part->mesh != mesh_index || mesh->normals == NULL || mesh->vertexCount != part->n_vertices)
			continue;
		if (part->moved == 0)
		{
			/* a buffer of their own for what changes; joints and weights stay where they are */
			gl.gen_buffers (1, &part->moved);
			gl.bind_vertex_array (part->vao);
			gl.bind_buffer (GL_ARRAY_BUFFER_, part->moved);
			gl.buffer_data (GL_ARRAY_BUFFER_, 2 * size, NULL, GL_STREAM_DRAW_);
			for (k = 0; k < 2; k++)
				gl.vertex_attrib_pointer (k, 3, GL_FLOAT_, 0, 0, (const guint8 *) NULL + k * normals);
			gl.bind_vertex_array (0);
			gl.bind_buffer (GL_ARRAY_BUFFER_, 0);
		}
		rlUpdateVertexBuffer (part->moved, mesh->vertices, (int) size, 0);
		rlUpdateVertexBuffer (part->moved, mesh->normals, (int) size, (int) size);
	}
}

void
_lrg_gpu_skin_run (LrgGpuSkin   *self,
                   const gfloat *palette,
                   guint         n_bones)
{
	gfloat rows[LRG_GPU_SKIN_MAX_BONES * 12];
	guint  i, r, c;

	g_return_if_fail (self != NULL);
	g_return_if_fail (palette != NULL);

	n_bones = MIN (n_bones, LRG_GPU_SKIN_MAX_BONES);
	for (i = 0; i < n_bones; i++)
		for (r = 0; r < 3; r++)
			for (c = 0; c < 4; c++)
				rows[i * 12 + r * 4 + c] = palette[i * 16 + c * 4 + r];
	/* a joint without a bone stays where it is */
	for (; i < LRG_GPU_SKIN_MAX_BONES; i++)
		for (r = 0; r < 3; r++)
			for (c = 0; c < 4; c++)
				rows[i * 12 + r * 4 + c] = r == c ? 1.0f : 0.0f;

	rlDrawRenderBatchActive ();
	gl.bind_buffer (GL_UNIFORM_BUFFER_, self->palette);
	gl.buffer_data (GL_UNIFORM_BUFFER_, sizeof rows, rows, GL_STREAM_DRAW_);
	gl.bind_buffer_base (GL_UNIFORM_BUFFER_, 0, self->palette);
	gl.use_program (program);
	gl.enable (GL_RASTERIZER_DISCARD_);
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = &g_array_index (self->parts, Part, i);

		gl.bind_vertex_array (part->vao);
		for (r = 0; r < 3; r++)
			gl.bind_buffer_base (GL_TRANSFORM_FEEDBACK_BUFFER_, r, part->out[r] != 0 ? part->out[r] : part->spare);
		gl.begin_feedback (GL_POINTS_);
		gl.draw_arrays (GL_POINTS_, 0, part->n_vertices);
		gl.end_feedback ();
	}
	gl.disable (GL_RASTERIZER_DISCARD_);
	for (r = 0; r < 3; r++)
		gl.bind_buffer_base (GL_TRANSFORM_FEEDBACK_BUFFER_, r, 0);
	gl.bind_buffer_base (GL_UNIFORM_BUFFER_, 0, 0);
	gl.bind_vertex_array (0);
	gl.use_program (0);
}

void
_lrg_gpu_skin_free (LrgGpuSkin *self)
{
	guint i;

	if (self == NULL)
		return;
	if (IsWindowReady ())
	{
		for (i = 0; i < self->parts->len; i++)
		{
			Part *part = &g_array_index (self->parts, Part, i);

			gl.delete_vertex_arrays (1, &part->vao);
			gl.delete_buffers (1, &part->rest);
			if (part->spare != 0)
				gl.delete_buffers (1, &part->spare);
			if (part->moved != 0)
				gl.delete_buffers (1, &part->moved);
		}
		if (self->palette != 0)
			gl.delete_buffers (1, &self->palette);
	}
	release_program ();
	g_array_unref (self->parts);
	g_free (self);
}
