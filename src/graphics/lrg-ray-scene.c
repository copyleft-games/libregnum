/* lrg-ray-scene.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lrg-ray-scene-private.h.  What is where in the textures (RGBA32F,
 * every whole number below 2^24, so floats hold them exactly):
 *
 * geometry, whole rows per mesh, positions in the mesh's own space:
 *   node      4 texels: both children's boxes; w of the smallest corner is
 *             the child: a node (0 and up) or a leaf, -(first * 4 + count - 1) - 1
 *   triangle  3 texels: first corner, the two edges from it
 *   corners   3 texels: (normal, colour, u, v) of each, packed to 24 bits
 *
 * frame, made anew every frame:
 *   node      as above, over the things; a leaf's triangles are things
 *   thing     LRG_RAY_THING_TEXELS texels: rows of world to mesh (3), first
 *             node, first triangle, how near a hit is still the surface
 *             itself, whether it has holes (1), rows of the world now to the
 *             world a frame ago (3), colour and cutoff, (roughness,
 *             metallic, coat, its roughness), (emission, first corner),
 *             (layer, layer of the emission, whether alpha is roughness)
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-ray-scene-private.h"
#include "lrg-ray-glsl-private.h"
#include "lrg-glsl.h"
#include "lrg-glsl-private.h"
#include "lrg-mesh-simplify.h"
#include "lrg-raylib-free-private.h"
#include "../core/lrg-math3d.h"
#include "../lighting/lrg-bake-bvh-private.h"

#define RAY_LOG_DOMAIN "Libregnum-Graphics"

#define N_FRAMES         (3)       /* textures the frames take in turn */
#define LAYER_SIZE       (256)
#define LAYER_LEVELS     (9)
#define N_LAYERS         (64)
#define UPLOAD_ROWS      (96)      /* of the geometry in one frame: 3 MB */
#define LAYERS_A_FRAME   (4)
#define FORGET_AFTER     (240)     /* frames */
#define COPY_VERTICES    (250000)  /* for the workers in one frame */
#define TRY_AGAIN        (30)      /* frames after there was no room */
#define FRAME_TEXELS     (LRG_RAY_SCENE_MAX_THINGS * (LRG_RAY_THING_TEXELS + 4))

/* gl.h's names; the functions come from rlGetProcAddress() */
#define GL_TEXTURE_2D_            (0x0DE1)
#define GL_TEXTURE_2D_ARRAY_      (0x8C1A)
#define GL_TEXTURE_MAX_LOD_       (0x813B)
#define GL_RGBA8_                 (0x8058)
#define GL_RGBA_                  (0x1908)
#define GL_UNSIGNED_BYTE_         (0x1401)
#define GL_TEXTURE_MIN_FILTER_    (0x2801)
#define GL_TEXTURE_MAG_FILTER_    (0x2800)
#define GL_TEXTURE_MAX_LEVEL_     (0x813D)
#define GL_LINEAR_                (0x2601)
#define GL_LINEAR_MIPMAP_LINEAR_  (0x2703)
#define GL_FRAMEBUFFER_           (0x8D40)
#define GL_COLOR_ATTACHMENT0_     (0x8CE0)

/* A tree and its triangles, ready for the texture. */
typedef struct
{
	gfloat  *texels;       /* nodes, triangles, corners */
	guint    n_nodes;
	guint    n_triangles;
	guint   *corners;      /* vertex of each corner, in the order of the tree: deforming ones */
	guint    n_vertices;   /* what those number */
	gfloat   bounds[6];
	gfloat   slack;        /* how far the simplified surface is from the real one */
} RayMesh;

/* What a worker makes one from: copies of everything. */
typedef struct
{
	gfloat  *positions;
	gfloat  *normals;
	gfloat  *texcoords;
	guint8  *colors;
	guint32 *indices;
	guint    n_vertices;
	guint    n_indices;
	guint    target;       /* triangles */
	gboolean deforms;
	RayMesh *result;
	gint     state;        /* 0 working, 1 done */
	gint     refs;         /* the scene's and the worker's */
} Job;

typedef struct
{
	RayMesh *mesh;         /* on the graphics card at @row, or NULL */
	Job     *job;
	guint    source;       /* triangles before they were simplified */
	guint    source_vertices;
	guint    later;        /* the frame to ask for room again, or 0 */
	gint     row;
	gint     rows;
	guint    seen;         /* frame */
	guint64  stamp;        /* the revision that was looked at last */
	guint64  checksum;     /* of all vertices of what is shown or built */
} Shape;

typedef struct
{
	gfloat world[16];
	guint  frame;
	gfloat before[16];
	guint  before_frame;
} Place;

typedef struct
{
	guint    albedo, orm, gloss;
	gboolean alpha;        /* the texture's own alpha counts */
	guint    seen;         /* frame, 0: free */
	gboolean drawn;
	gfloat   marks[3];     /* of the textures it was drawn from (texture_mark()) */
} Layer;

/* a thing of this frame */
typedef struct
{
	const Shape   *shape;
	gfloat         inverse[16];
	gfloat         back[16];
	gfloat         slack;
	LrgRayMaterial material;
	gint           layer;
	gint           glow;
	gboolean       mapped;
	gboolean       one_sided;
	gboolean       plain;          /* its texture is white */
} Thing;

typedef void (*TexImage3DFn) (guint target, gint level, gint format, gint w, gint h, gint d, gint border, guint from,
                              guint type, gconstpointer data);
typedef void (*TexParameteriFn) (guint target, guint name, gint value);
typedef void (*TexParameterfFn) (guint target, guint name, gfloat value);
typedef void (*GetTexParameterfvFn) (guint target, guint name, gfloat *out);
typedef void (*BindTextureFn) (guint target, guint id);
typedef void (*GenTexturesFn) (gint n, guint *ids);
typedef void (*FramebufferTextureLayerFn) (guint target, guint attachment, guint texture, gint level, gint layer);

struct _LrgRayScene
{
	gint                       supported;      /* -1 unknown */
	const gchar               *why;
	TexImage3DFn               tex_image_3d;
	TexParameteriFn            tex_parameter;
	TexParameterfFn            tex_parameter_float;
	GetTexParameterfvFn        get_tex_parameter;
	BindTextureFn              bind_texture;
	GenTexturesFn              gen_textures;
	FramebufferTextureLayerFn  attach_layer;

	GThreadPool               *pool;
	GMutex                     lock;
	GCond                      done;

	guint                      budget;
	gint                       height;         /* of the geometry texture */
	guint                      geometry;
	guint                      frames[N_FRAMES];
	gint                       frame_height;
	guint                      layers_texture;
	guint                      layers_fbo;
	guint                      vao;
	Shader                     copy;
	gint                       copy_locs[4];

	GHashTable                *shapes;         /* key -> Shape */
	GHashTable                *places;         /* key -> Place */
	Layer                      layers[N_LAYERS];
	guint                      frame;

	/* this frame */
	gfloat                     eye[3];
	gfloat                     distance;
	GArray                    *things;         /* Thing, in the order they came */
	GArray                    *boxes;          /* 6 floats each */
	guint                     *order;          /* the tree's order */
	gfloat                    *texels;         /* FRAME_TEXELS */
	guint                      n_nodes;
	guint                      row_budget;
	guint                      layer_budget;
	guint                      copy_budget;    /* vertices */
	LrgRaySceneStats           stats;
};

/* ==========================================================================
 * Trees, on any thread
 * ========================================================================== */

static void
ray_mesh_free (RayMesh *m)
{
	if (m == NULL)
		return;
	g_free (m->texels);
	g_free (m->corners);
	g_free (m);
}

static void
job_unref (Job *job)
{
	if (!g_atomic_int_dec_and_test (&job->refs))
		return;
	g_free (job->positions);
	g_free (job->normals);
	g_free (job->texcoords);
	g_free (job->colors);
	g_free (job->indices);
	ray_mesh_free (job->result);
	g_free (job);
}

static inline gfloat *
node_at (gfloat *nodes,
         guint   i)
{
	return nodes + (gsize) i * 16u;
}

static void
put_empty (gfloat *half)
{
	/* a point out of reach: turned inside out it would be everywhere */
	half[0] = half[1] = half[2] = half[4] = half[5] = half[6] = 1e30f;
	half[3] = half[7] = -1.0f;
}

/* Lays the nodes out for the shader, each with the boxes of its children.
 * A node comes before those below it.  Returns their number; @out has room
 * for @n (the number of boxes) nodes, 16 floats each. */
static guint
pack_nodes (const BvhNode *tree,
            gfloat        *out)
{
	/* tree node, where to write its number (its half of the parent) */
	typedef struct { gint32 node; guint parent; guint side; } Entry;
	Entry stack[BVH_STACK];
	guint sp = 0, n = 0;

	if (tree[0].count > 0)
	{
		/* everything in one leaf */
		memcpy (out, tree[0].bmin, 3 * sizeof (gfloat));
		memcpy (out + 4, tree[0].bmax, 3 * sizeof (gfloat));
		out[3] = -(gfloat) (tree[0].first * 4 + tree[0].count - 1) - 1.0f;
		out[7] = 0.0f;
		put_empty (out + 8);
		return 1;
	}
	stack[sp].node = 0;
	stack[sp].parent = 0;
	stack[sp++].side = 2;
	while (sp > 0)
	{
		Entry   e = stack[--sp];
		guint   me = n++;
		gfloat *half = node_at (out, me);
		gint    side;

		if (e.side < 2)
			node_at (out, e.parent)[e.side * 8 + 3] = (gfloat) me;
		for (side = 1; side >= 0; side--)
		{
			const BvhNode *c = &tree[tree[e.node].first + side];

			memcpy (half + side * 8, c->bmin, 3 * sizeof (gfloat));
			memcpy (half + side * 8 + 4, c->bmax, 3 * sizeof (gfloat));
			half[side * 8 + 7] = 0.0f;
			if (c->count > 0)
				half[side * 8 + 3] = -(gfloat) (c->first * 4 + c->count - 1) - 1.0f;
			else if (sp < BVH_STACK)
			{
				stack[sp].node = tree[e.node].first + side;
				stack[sp].parent = me;
				stack[sp++].side = (guint) side;
			}
		}
	}
	return n;
}

/* A direction on an octahedron, 12 bits each way. */
static gfloat
pack_normal (const gfloat *n)
{
	gfloat s = fabsf (n[0]) + fabsf (n[1]) + fabsf (n[2]);
	gfloat x, y;

	if (!(s > 1e-20f))
		return 2048.0f * 4096.0f + 2048.0f;
	x = n[0] / s;
	y = n[1] / s;
	if (n[2] < 0.0f)
	{
		gfloat a = (1.0f - fabsf (y)) * (x >= 0.0f ? 1.0f : -1.0f);
		gfloat b = (1.0f - fabsf (x)) * (y >= 0.0f ? 1.0f : -1.0f);

		x = a;
		y = b;
	}
	return floorf ((x * 0.5f + 0.5f) * 4095.0f + 0.5f) * 4096.0f + floorf ((y * 0.5f + 0.5f) * 4095.0f + 0.5f);
}

/* Fills in a triangle from its corners' positions; the normals of corners
 * that have none are its own. */
static void
pack_triangle (gfloat       *tri,
               gfloat       *corner,
               const gfloat *const *v,
               const gfloat *const *normal)
{
	gfloat n[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		tri[k] = v[0][k];
		tri[4 + k] = v[1][k] - v[0][k];
		tri[8 + k] = v[2][k] - v[0][k];
	}
	tri[3] = tri[7] = tri[11] = 0.0f;
	n[0] = tri[5] * tri[10] - tri[6] * tri[9];
	n[1] = tri[6] * tri[8] - tri[4] * tri[10];
	n[2] = tri[4] * tri[9] - tri[5] * tri[8];
	for (k = 0; k < 3; k++)
		corner[k * 4] = pack_normal (normal[k] != NULL ? normal[k] : n);
}

static void
grow (gfloat       *box,
      const gfloat *p)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		box[k] = MIN (box[k], p[k]);
		box[3 + k] = MAX (box[3 + k], p[k]);
	}
}

static gsize
mesh_texels (const RayMesh *m)
{
	return (gsize) m->n_nodes * 4u + (gsize) m->n_triangles * 6u;
}

/* As few triangles as asked for, or as an error of @most of the mesh's size
 * allows; how far the surface may have moved is added to @error. */
static void
simplify (Job    *job,
          gfloat  most,
          gfloat *error)
{
	g_autoptr(LrgMeshSimplify) s = NULL;
	guint32                   *less = NULL;
	gsize                      n = 0;
	gfloat                     lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	guint                      i, k;

	s = lrg_mesh_simplify_new ();
	lrg_mesh_simplify_set_target_ratio (s, (gfloat) job->target / (gfloat) (job->n_indices / 3));
	lrg_mesh_simplify_set_target_error (s, most);
	g_object_set (s, "lock-border", FALSE, NULL);
	if (lrg_mesh_simplify_indices (s, job->indices, job->n_indices, job->positions, (gsize) job->n_vertices * 3u, 3,
	                               &less, &n, NULL) && n >= 3)
	{
		for (i = 0; i < job->n_vertices; i++)
			for (k = 0; k < 3; k++)
			{
				lo[k] = MIN (lo[k], job->positions[i * 3 + k]);
				hi[k] = MAX (hi[k], job->positions[i * 3 + k]);
			}
		*error += lrg_mesh_simplify_get_result_error (s) * MAX (MAX (hi[0] - lo[0], hi[1] - lo[1]), hi[2] - lo[2]);
		g_free (job->indices);
		job->indices = g_steal_pointer (&less);
		job->n_indices = (guint) n;
	}
	g_free (less);
}

/* The box around a mesh that cannot be made simple enough, in its mean colour. */
static void
stand_in (Job *job)
{
	static const guint8 faces[36] = { 0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
	                                  2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5 };
	gfloat  box[6] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint64 sum[3] = { 0, 0, 0 };
	guint   i, k;

	for (i = 0; i < job->n_vertices; i++)
	{
		grow (box, job->positions + (gsize) i * 3u);
		for (k = 0; k < 3 && job->colors != NULL; k++)
			sum[k] += job->colors[(gsize) i * 4u + k];
	}
	if (job->n_vertices < 8)
		return;
	for (i = 0; i < 8; i++)
		for (k = 0; k < 3; k++)
		{
			job->positions[i * 3 + k] = (i >> k) & 1 ? box[3 + k] : box[k];
			if (job->colors != NULL)
				job->colors[i * 4 + k] = (guint8) (sum[k] / job->n_vertices);
		}
	for (i = 0; i < 36; i++)
		job->indices[i] = faces[i];
	job->n_indices = 36;
	g_clear_pointer (&job->normals, g_free);
	job->deforms = FALSE;
}

static RayMesh *
build (Job *job)
{
	RayMesh            *m;
	guint               n, i, k, c;
	g_autofree gfloat  *boxes = NULL;
	g_autofree guint   *order = NULL;
	g_autofree gfloat  *nodes = NULL;
	g_autofree BvhNode *tree = NULL;
	gfloat              error = 0.0f, size = 0.0f;
	gfloat             *tris, *corners;

	/* gently, then at any price, then not at all like it */
	if (job->n_indices / 3 > job->target)
		simplify (job, 0.05f, &error);
	if (job->n_indices / 3 > job->target * 5 / 4)
		simplify (job, 0.5f, &error);
	if (job->n_indices / 3 > MAX (job->target, 12) * 5 / 4)
		stand_in (job);
	n = job->n_indices / 3;
	if (n == 0)
		return NULL;
	m = g_new0 (RayMesh, 1);
	for (k = 0; k < 3; k++)
	{
		m->bounds[k] = G_MAXFLOAT;
		m->bounds[3 + k] = -G_MAXFLOAT;
	}
	boxes = g_new (gfloat, (gsize) n * 6u);
	for (i = 0; i < n; i++)
	{
		gfloat *b = boxes + (gsize) i * 6u;

		b[0] = b[1] = b[2] = G_MAXFLOAT;
		b[3] = b[4] = b[5] = -G_MAXFLOAT;
		for (c = 0; c < 3; c++)
			grow (b, job->positions + (gsize) job->indices[i * 3 + c] * 3u);
		grow (m->bounds, b);
		grow (m->bounds, b + 3);
	}
	tree = _lrg_bake_bvh_build_boxes (boxes, n, &order);
	nodes = g_new (gfloat, (gsize) n * 16u);
	m->n_nodes = pack_nodes (tree, nodes);
	m->n_triangles = n;
	m->texels = g_new0 (gfloat, mesh_texels (m) * 4u);
	memcpy (m->texels, nodes, (gsize) m->n_nodes * 16u * sizeof (gfloat));
	tris = m->texels + (gsize) m->n_nodes * 16u;
	corners = tris + (gsize) n * 12u;
	if (job->deforms)
	{
		m->corners = g_new (guint, (gsize) n * 3u);
		m->n_vertices = job->n_vertices;
	}
	for (i = 0; i < n; i++)
	{
		const guint32 *index = job->indices + (gsize) order[i] * 3u;
		const gfloat  *v[3], *normal[3];
		gfloat        *corner = corners + (gsize) i * 12u;

		for (c = 0; c < 3; c++)
		{
			v[c] = job->positions + (gsize) index[c] * 3u;
			normal[c] = job->normals != NULL ? job->normals + (gsize) index[c] * 3u : NULL;
			if (m->corners != NULL)
				m->corners[i * 3 + c] = index[c];
			corner[c * 4 + 1] = 16777215.0f;
			if (job->colors != NULL)
			{
				const guint8 *rgb = job->colors + (gsize) index[c] * 4u;

				corner[c * 4 + 1] = (gfloat) (rgb[0] * 65536u + rgb[1] * 256u + rgb[2]);
			}
			if (job->texcoords != NULL)
			{
				corner[c * 4 + 2] = job->texcoords[(gsize) index[c] * 2u];
				corner[c * 4 + 3] = job->texcoords[(gsize) index[c] * 2u + 1u];
			}
		}
		pack_triangle (tris + (gsize) i * 12u, corner, v, normal);
	}
	for (k = 0; k < 3; k++)
		size = MAX (size, m->bounds[3 + k] - m->bounds[k]);
	/* flat triangles stand in for round surfaces: what is hit right where
	 * a ray starts is that surface itself */
	m->slack = MAX (2.0f * error, n > 12 ? 0.002f * size : 0.0f);
	return m;
}

static void
work (gpointer data,
      gpointer user_data)
{
	Job         *job = (Job *) data;
	LrgRayScene *self = (LrgRayScene *) user_data;

	job->result = build (job);
	g_mutex_lock (&self->lock);
	g_atomic_int_set (&job->state, 1);
	g_cond_broadcast (&self->done);
	g_mutex_unlock (&self->lock);
	job_unref (job);
}

/* The tree of a mesh whose vertices moved: the same nodes, other boxes. */
static void
refit (RayMesh           *m,
       const LrgRayShape *shape)
{
	gfloat *tris = m->texels + (gsize) m->n_nodes * 16u;
	gfloat *corners = tris + (gsize) m->n_triangles * 12u;
	guint   i, k, side;

	for (i = 0; i < m->n_triangles; i++)
	{
		const gfloat *v[3], *normal[3];

		for (k = 0; k < 3; k++)
		{
			guint at = m->corners[i * 3 + k];

			v[k] = shape->positions + (gsize) at * 3u;
			normal[k] = shape->normals != NULL ? shape->normals + (gsize) at * 3u : NULL;
		}
		pack_triangle (tris + (gsize) i * 12u, corners + (gsize) i * 12u, v, normal);
	}
	for (k = 0; k < 3; k++)
	{
		m->bounds[k] = G_MAXFLOAT;
		m->bounds[3 + k] = -G_MAXFLOAT;
	}
	/* those below come after */
	for (i = m->n_nodes; i-- > 0;)
	{
		gfloat *node = node_at (m->texels, i);

		for (side = 0; side < 2; side++)
		{
			gfloat *half = node + side * 8;
			gint    child = (gint) half[3];
			gfloat  box[6] = { 1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f };

			if (half[0] >= 1e30f)
				continue;       /* nothing there */
			if (child >= 0)
			{
				const gfloat *c = node_at (m->texels, (guint) child);

				grow (box, c);
				grow (box, c + 4);
				if (!(c[8] >= 1e30f))
				{
					grow (box, c + 8);
					grow (box, c + 12);
				}
			}
			else
			{
				guint first = (guint) (-child - 1) >> 2, count = ((guint) (-child - 1) & 3u) + 1u, t;

				for (t = first; t < first + count; t++)
				{
					const gfloat *tri = tris + (gsize) t * 12u;
					gfloat        p[3];
					guint         c;

					grow (box, tri);
					for (c = 1; c < 3; c++)
					{
						for (k = 0; k < 3; k++)
							p[k] = tri[k] + tri[c * 4 + k];
						grow (box, p);
					}
				}
			}
			memcpy (half, box, 3 * sizeof (gfloat));
			memcpy (half + 4, box + 3, 3 * sizeof (gfloat));
			grow (m->bounds, box);
			grow (m->bounds, box + 3);
		}
	}
}

/* ==========================================================================
 * GPU objects
 * ========================================================================== */

/* A small version of the material's maps: the colour, and in alpha either
 * the holes or roughness and whether it is a metal. */
static const gchar ray_copy_vs[] =
	LRG_GLSL_HEADER
	"out vec2 uv;\n"
	"void main() {\n"
	"    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
	"    uv = p;\n"
	"    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static const gchar ray_copy_fs[] =
	LRG_GLSL_HEADER
	"in vec2 uv;\n"
	"out vec4 finalColor;\n"
	"uniform sampler2D albedoMap;\n"
	"uniform sampler2D ormMap;\n"
	"uniform sampler2D glossMap;\n"
	"uniform ivec4 has;\n"          /* the three maps, the alpha of the first */
	"void main() {\n"
	"    vec4 c = vec4(0.0);\n"
	"    float rough = 0.0;\n"
	"    float metal = 0.0;\n"
	"    vec2 dx = dFdx(uv) * 0.25;\n"
	"    vec2 dy = dFdy(uv) * 0.25;\n"
	"    for (int y = 0; y < 4; y++) {\n"
	"        for (int x = 0; x < 4; x++) {\n"
	"            vec2 at = uv + dx * (float(x) - 1.5) + dy * (float(y) - 1.5);\n"
	"            c += has.x != 0 ? textureGrad(albedoMap, at, dx, dy) : vec4(1.0);\n"
	"            vec4 o = has.y != 0 ? textureGrad(ormMap, at, dx, dy) : vec4(1.0);\n"
	"            vec4 g = has.z != 0 ? textureGrad(glossMap, at, dx, dy) : vec4(1.0, 0.0, 0.0, 0.0);\n"
	"            rough += o.g * (1.0 - g.a);\n"
	"            metal += o.b * g.r;\n"
	"        }\n"
	"    }\n"
	"    c /= 16.0;\n"
	"    rough /= 16.0;\n"
	"    if (has.w == 0) c.a = metal > 8.0 ? 0.51 + 0.49 * rough : 0.49 * rough;\n"
	"    finalColor = c;\n"
	"}\n";

const gchar *
_lrg_ray_scene_unsupported (LrgRayScene *self)
{
	guint probe, fbo;

	if (self->supported >= 0)
		return self->why;
	if (!IsWindowReady ())
		return "no graphics context";
	self->supported = 0;
	self->tex_image_3d = (TexImage3DFn) rlGetProcAddress ("glTexImage3D");
	self->tex_parameter = (TexParameteriFn) rlGetProcAddress ("glTexParameteri");
	self->tex_parameter_float = (TexParameterfFn) rlGetProcAddress ("glTexParameterf");
	self->get_tex_parameter = (GetTexParameterfvFn) rlGetProcAddress ("glGetTexParameterfv");
	self->bind_texture = (BindTextureFn) rlGetProcAddress ("glBindTexture");
	self->gen_textures = (GenTexturesFn) rlGetProcAddress ("glGenTextures");
	self->attach_layer = (FramebufferTextureLayerFn) rlGetProcAddress ("glFramebufferTextureLayer");
	if (self->tex_image_3d == NULL || self->tex_parameter == NULL || self->bind_texture == NULL ||
	    self->tex_parameter_float == NULL || self->get_tex_parameter == NULL ||
	    self->gen_textures == NULL || self->attach_layer == NULL)
		return self->why = "the driver has no texture arrays";
	/* the surface is noted in full floats too */
	fbo = rlLoadFramebuffer ();
	probe = rlLoadTexture (NULL, 4, 4, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	if (fbo != 0 && probe != 0)
	{
		rlFramebufferAttach (fbo, probe, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
		self->supported = rlFramebufferComplete (fbo) ? 1 : 0;
		rlDisableFramebuffer ();
	}
	if (fbo != 0)
		rlUnloadFramebuffer (fbo);
	if (probe != 0)
		rlUnloadTexture (probe);
	if (self->supported != 1)
		return self->why = "the driver cannot draw into float textures";
	self->copy = lrg_glsl_load_shader (ray_copy_vs, ray_copy_fs);
	if (self->copy.id == 0 || self->copy.id == rlGetShaderIdDefault ())
	{
		memset (&self->copy, 0, sizeof self->copy);
		self->supported = 0;
		return self->why = "the shaders do not compile on this driver";
	}
	self->copy_locs[0] = rlGetLocationUniform (self->copy.id, "albedoMap");
	self->copy_locs[1] = rlGetLocationUniform (self->copy.id, "ormMap");
	self->copy_locs[2] = rlGetLocationUniform (self->copy.id, "glossMap");
	self->copy_locs[3] = rlGetLocationUniform (self->copy.id, "has");
	self->vao = rlLoadVertexArray ();
	self->why = NULL;
	return NULL;
}

/* The textures, for a budget of triangles. */
static gboolean
ensure_textures (LrgRayScene *self)
{
	guint i;

	if (self->geometry != 0)
		return TRUE;
	self->geometry = rlLoadTexture (NULL, LRG_RAY_GEOMETRY_WIDTH, self->height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	self->frame_height = FRAME_TEXELS / LRG_RAY_FRAME_WIDTH;
	for (i = 0; i < N_FRAMES; i++)
		self->frames[i] = rlLoadTexture (NULL, LRG_RAY_FRAME_WIDTH, self->frame_height,
		                                 RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	/* rlgl has no texture arrays */
	self->gen_textures (1, &self->layers_texture);
	self->layers_fbo = rlLoadFramebuffer ();
	if (self->geometry == 0 || self->frames[N_FRAMES - 1] == 0 || self->layers_texture == 0 || self->layers_fbo == 0)
		return FALSE;
	rlActiveTextureSlot (0);
	self->bind_texture (GL_TEXTURE_2D_ARRAY_, self->layers_texture);
	for (i = 0; i < LAYER_LEVELS; i++)
		self->tex_image_3d (GL_TEXTURE_2D_ARRAY_, (gint) i, GL_RGBA8_, LAYER_SIZE >> i, LAYER_SIZE >> i, N_LAYERS, 0,
		                    GL_RGBA_, GL_UNSIGNED_BYTE_, NULL);
	self->tex_parameter (GL_TEXTURE_2D_ARRAY_, GL_TEXTURE_MIN_FILTER_, GL_LINEAR_MIPMAP_LINEAR_);
	self->tex_parameter (GL_TEXTURE_2D_ARRAY_, GL_TEXTURE_MAG_FILTER_, GL_LINEAR_);
	self->tex_parameter (GL_TEXTURE_2D_ARRAY_, GL_TEXTURE_MAX_LEVEL_, LAYER_LEVELS - 1);
	self->bind_texture (GL_TEXTURE_2D_ARRAY_, 0);
	return TRUE;
}

static void
shape_free (gpointer data)
{
	Shape *s = (Shape *) data;

	ray_mesh_free (s->mesh);
	if (s->job != NULL)
		job_unref (s->job);
	g_free (s);
}

LrgRayScene *
_lrg_ray_scene_new (void)
{
	LrgRayScene *self = g_new0 (LrgRayScene, 1);

	self->supported = -1;
	g_mutex_init (&self->lock);
	g_cond_init (&self->done);
	self->shapes = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, shape_free);
	self->places = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	self->things = g_array_new (FALSE, FALSE, sizeof (Thing));
	self->boxes = g_array_new (FALSE, FALSE, 6 * sizeof (gfloat));
	return self;
}

void
_lrg_ray_scene_release (LrgRayScene *self,
                        gboolean     gl)
{
	guint i;

	if (gl)
	{
		if (self->geometry != 0)
			rlUnloadTexture (self->geometry);
		for (i = 0; i < N_FRAMES; i++)
			if (self->frames[i] != 0)
				rlUnloadTexture (self->frames[i]);
		if (self->layers_texture != 0)
			rlUnloadTexture (self->layers_texture);
		if (self->layers_fbo != 0)
			rlUnloadFramebuffer (self->layers_fbo);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
		if (self->copy.id != 0)
			UnloadShader (self->copy);
	}
	else if (self->copy.id != 0)
		lrg_shader_free_cpu (&self->copy);
	memset (&self->copy, 0, sizeof self->copy);
	self->geometry = self->layers_texture = self->layers_fbo = self->vao = 0;
	memset (self->frames, 0, sizeof self->frames);
	memset (self->layers, 0, sizeof self->layers);
	g_hash_table_remove_all (self->shapes);
	g_array_set_size (self->things, 0);
	g_array_set_size (self->boxes, 0);
	self->n_nodes = 0;
	self->supported = -1;
	self->why = NULL;
	memset (&self->stats, 0, sizeof self->stats);
}

void
_lrg_ray_scene_free (LrgRayScene *self)
{
	if (self == NULL)
		return;
	_lrg_ray_scene_release (self, IsWindowReady ());
	/* the workers use the lock */
	if (self->pool != NULL)
		g_thread_pool_free (self->pool, FALSE, TRUE);
	g_hash_table_unref (self->shapes);
	g_hash_table_unref (self->places);
	g_array_unref (self->things);
	g_array_unref (self->boxes);
	g_free (self->order);
	g_free (self->texels);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->done);
	g_free (self);
}

/* ==========================================================================
 * Rows of the geometry texture
 * ========================================================================== */

static gint
compare_rows (gconstpointer a,
              gconstpointer b)
{
	return (*(const Shape *const *) a)->row - (*(const Shape *const *) b)->row;
}

/* The first gap of @rows rows, or -1. */
static gint
find_rows (LrgRayScene *self,
           gint         rows)
{
	g_autoptr(GPtrArray) used = g_ptr_array_new ();
	GHashTableIter       iter;
	gpointer             value;
	gint                 at = 0;
	guint                i;

	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (((Shape *) value)->mesh != NULL)
			g_ptr_array_add (used, value);
	g_ptr_array_sort (used, compare_rows);
	for (i = 0; i < used->len; i++)
	{
		const Shape *s = (const Shape *) g_ptr_array_index (used, i);

		if (s->row - at >= rows)
			return at;
		at = s->row + s->rows;
	}
	return at + rows <= self->height ? at : -1;
}

static void
upload_rows (LrgRayScene  *self,
             gint          row,
             const gfloat *texels,
             gsize         n)
{
	/* without a window only the numbers are kept */
	gint whole = self->geometry != 0 ? (gint) (n / LRG_RAY_GEOMETRY_WIDTH) : 0, rest = (gint) (n % LRG_RAY_GEOMETRY_WIDTH);

	if (whole > 0)
		rlUpdateTexture (self->geometry, 0, row, LRG_RAY_GEOMETRY_WIDTH, whole, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32,
		                 texels);
	if (rest > 0 && self->geometry != 0)
		rlUpdateTexture (self->geometry, 0, row + whole, rest, 1, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32,
		                 texels + (gsize) whole * LRG_RAY_GEOMETRY_WIDTH * 4u);
}

/* Puts what a worker finished on the graphics card.  FALSE: not now. */
static gboolean
take_result (LrgRayScene *self,
             Shape       *s)
{
	RayMesh *fresh = s->job->result;
	RayMesh *old = s->mesh;
	gint     rows, row;

	if (fresh == NULL)
	{
		/* nothing in it */
		job_unref (s->job);
		s->job = NULL;
		ray_mesh_free (s->mesh);
		s->mesh = NULL;
		return TRUE;
	}
	rows = (gint) ((mesh_texels (fresh) + LRG_RAY_GEOMETRY_WIDTH - 1u) / LRG_RAY_GEOMETRY_WIDTH);
	if ((guint) rows > self->row_budget && self->row_budget < UPLOAD_ROWS)
		return FALSE;
	/* over the old one when it fits: the frames that use it are sent */
	s->mesh = NULL;
	row = old != NULL && rows <= s->rows ? s->row : find_rows (self, rows);
	if (row < 0)
	{
		s->mesh = old;
		self->stats.left_out++;
		return FALSE;
	}
	self->row_budget -= MIN ((guint) rows, self->row_budget);
	s->mesh = fresh;
	s->job->result = NULL;
	job_unref (s->job);
	s->job = NULL;
	s->rows = rows;
	s->row = row;
	ray_mesh_free (old);
	upload_rows (self, row, fresh->texels, mesh_texels (fresh));
	self->stats.uploads++;
	return TRUE;
}

/* ==========================================================================
 * Layers
 * ========================================================================== */

/*
 * A number that tells a texture from a later one with the same id: OpenGL
 * hands the ids of deleted textures out again, so after a change of level an
 * id often means another picture.  It is kept in the texture itself, as its
 * highest level of detail: a new texture has 1000, and anything above that
 * means the same to the graphics card.  One below was set by somebody and
 * stays.  @make: give the texture one when it has none.
 */
static gfloat
texture_mark (LrgRayScene *self,
              guint        id,
              gboolean     make)
{
	static guint made = 0;
	gfloat       mark = 0.0f;

	if (id == 0)
		return 0.0f;
	rlActiveTextureSlot (0);
	rlEnableTexture (id);
	self->get_tex_parameter (GL_TEXTURE_2D_, GL_TEXTURE_MAX_LOD_, &mark);
	if (make && mark == 1000.0f)
	{
		/* whole numbers a float can hold */
		made = made % 16000000u + 1;
		mark = 1000.0f + (gfloat) made;
		self->tex_parameter_float (GL_TEXTURE_2D_, GL_TEXTURE_MAX_LOD_, mark);
	}
	rlDisableTexture ();
	return mark;
}

/* Whether the textures of @l are still the ones it was drawn from. */
static gboolean
layer_is_current (LrgRayScene *self,
                  const Layer *l)
{
	return texture_mark (self, l->albedo, FALSE) == l->marks[0] &&
	       texture_mark (self, l->orm, FALSE) == l->marks[1] &&
	       texture_mark (self, l->gloss, FALSE) == l->marks[2];
}

static void
draw_layer (LrgRayScene *self,
            guint        index)
{
	Layer *l = &self->layers[index];
	gint   has[4] = { l->albedo != 0, l->orm != 0, l->gloss != 0, l->alpha };
	guint  textures[3] = { l->albedo, l->orm, l->gloss };
	gint   i;

	rlDrawRenderBatchActive ();
	for (i = 0; i < 3; i++)
		l->marks[i] = texture_mark (self, textures[i], TRUE);
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlDisableColorBlend ();
	rlDisableBackfaceCulling ();
	rlEnableShader (self->copy.id);
	for (i = 0; i < 3; i++)
	{
		rlActiveTextureSlot (i);
		rlEnableTexture (textures[i] != 0 ? textures[i] : rlGetTextureIdDefault ());
		rlSetUniform (self->copy_locs[i], &i, RL_SHADER_UNIFORM_INT, 1);
	}
	rlSetUniform (self->copy_locs[3], has, RL_SHADER_UNIFORM_IVEC4, 1);
	rlEnableFramebuffer (self->layers_fbo);
	rlEnableVertexArray (self->vao);
	for (i = 0; i < LAYER_LEVELS; i++)
	{
		self->attach_layer (GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, self->layers_texture, i, (gint) index);
		rlViewport (0, 0, LAYER_SIZE >> i, LAYER_SIZE >> i);
		rlDrawVertexArray (0, 3);
	}
	rlDisableVertexArray ();
	rlDisableFramebuffer ();
	rlDisableShader ();
	for (i = 2; i >= 0; i--)
	{
		rlActiveTextureSlot (i);
		rlDisableTexture ();
	}
	rlEnableDepthTest ();
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
	rlEnableColorBlend ();
	l->drawn = TRUE;
}

/* The layer with small versions of these maps, or -1. */
static gint
get_layer (LrgRayScene *self,
           guint        albedo,
           guint        orm,
           guint        gloss,
           gboolean     alpha)
{
	const guint white = self->layers_texture != 0 ? rlGetTextureIdDefault () : 0;
	gint        free_one = -1;
	guint       i, oldest = self->frame;
	Layer      *l;

	albedo = albedo == white ? 0 : albedo;
	orm = orm == white ? 0 : orm;
	gloss = gloss == white ? 0 : gloss;
	if (self->layers_texture == 0 || (albedo == 0 && orm == 0 && gloss == 0))
		return -1;
	for (i = 0; i < N_LAYERS; i++)
	{
		l = &self->layers[i];
		if (l->seen != 0 && l->albedo == albedo && l->orm == orm && l->gloss == gloss && l->alpha == alpha)
		{
			/* once a frame: do the ids still mean the same textures? */
			if (l->drawn && l->seen != self->frame && !layer_is_current (self, l))
				l->drawn = FALSE;
			l->seen = self->frame;
			if (!l->drawn && self->layer_budget > 0)
			{
				self->layer_budget--;
				draw_layer (self, i);
			}
			return l->drawn ? (gint) i : -1;
		}
		if (l->seen < oldest)
		{
			oldest = l->seen;
			free_one = (gint) i;
		}
	}
	if (free_one < 0)
		return -1;
	l = &self->layers[free_one];
	l->albedo = albedo;
	l->orm = orm;
	l->gloss = gloss;
	l->alpha = alpha;
	l->seen = self->frame;
	l->drawn = FALSE;
	if (self->layer_budget == 0)
		return -1;
	self->layer_budget--;
	draw_layer (self, (guint) free_one);
	return free_one;
}

/* ==========================================================================
 * A frame
 * ========================================================================== */

/* Forgets meshes and places nothing asked for in a while. */
static gboolean
shape_is_old (gpointer key,
              gpointer value,
              gpointer user_data)
{
	(void) key;
	return ((Shape *) value)->seen + FORGET_AFTER < GPOINTER_TO_UINT (user_data);
}

static gboolean
place_is_old (gpointer key,
              gpointer value,
              gpointer user_data)
{
	(void) key;
	return ((Place *) value)->frame + 2 < GPOINTER_TO_UINT (user_data);
}

void
_lrg_ray_scene_begin (LrgRayScene  *self,
                      const gfloat *eye,
                      gfloat        distance,
                      guint         triangles,
                      gboolean      hurry)
{
	triangles = CLAMP (triangles, 1000u, 1000000u);
	if (triangles != self->budget)
	{
		/* another size of everything */
		if (self->geometry != 0)
			_lrg_ray_scene_release (self, TRUE);
		self->budget = triangles;
		/* a node for every two triangles, and half empty last rows */
		self->height = (gint) CLAMP ((guint64) triangles * 9u / LRG_RAY_GEOMETRY_WIDTH + 256u, 256u, 8192u);
	}
	if (_lrg_ray_scene_unsupported (self) == NULL && !ensure_textures (self))
	{
		self->supported = 0;
		self->why = "the driver has no room for the scene";
	}
	self->frame++;
	memcpy (self->eye, eye, sizeof self->eye);
	self->distance = distance;
	g_array_set_size (self->things, 0);
	g_array_set_size (self->boxes, 0);
	self->row_budget = hurry ? G_MAXINT : UPLOAD_ROWS;
	self->layer_budget = hurry ? N_LAYERS : LAYERS_A_FRAME;
	self->copy_budget = hurry ? G_MAXUINT : COPY_VERTICES;
	self->stats.uploads = 0;
	self->stats.waiting = 0;
	self->stats.left_out = 0;
	if (self->frame % 64 == 0)
	{
		g_hash_table_foreach_remove (self->shapes, shape_is_old, GUINT_TO_POINTER (self->frame));
		g_hash_table_foreach_remove (self->places, place_is_old, GUINT_TO_POINTER (self->frame));
	}
}

gboolean
_lrg_ray_scene_wants (LrgRayScene  *self,
                      const gfloat *b)
{
	gfloat d2 = 0.0f, size2 = 0.0f;
	guint  k;

	if (!(b[0] <= b[3] && b[1] <= b[4] && b[2] <= b[5]))
		return TRUE;     /* it may be anywhere */
	for (k = 0; k < 3; k++)
	{
		gfloat d = self->eye[k] - CLAMP (self->eye[k], b[k], b[3 + k]);

		d2 += d * d;
		size2 += (b[3 + k] - b[k]) * (b[3 + k] - b[k]);
	}
	/* nor what is too small to be seen from here */
	return d2 <= self->distance * self->distance && size2 > d2 * 1e-5f;
}

static guint
used_triangles (LrgRayScene *self)
{
	GHashTableIter iter;
	gpointer       value;
	guint          n = 0;

	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const Shape *s = (const Shape *) value;

		n += s->job != NULL ? s->job->target : s->mesh != NULL ? s->mesh->n_triangles : 0;
	}
	return n;
}

/* The longest side of a thing where it stands. */
static gfloat
extent (const LrgRayThing *thing)
{
	gfloat box[6] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat most = 0.0f;
	guint  i, k;

	for (i = 0; i < thing->shape.n_vertices; i++)
		grow (box, thing->shape.positions + (gsize) i * 3u);
	for (k = 0; k < 3; k++)
	{
		const gfloat *axis = thing->world + k * 4;

		most = MAX (most, (box[3 + k] - box[k]) * sqrtf (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]));
	}
	return isfinite (most) ? most : 0.0f;
}

/* FALSE: there is no room for it. */
static gboolean
start_job (LrgRayScene       *self,
           Shape             *s,
           const LrgRayThing *thing)
{
	const LrgRayShape *shape = &thing->shape;
	guint              n = shape->indices != NULL ? shape->n_indices / 3 * 3 : shape->n_vertices / 3 * 3;
	guint              used = used_triangles (self), left = self->budget > used ? self->budget - used : 0;
	guint              i;
	Job               *job;

	if (left < 12)
	{
		self->stats.left_out++;
		return FALSE;
	}
	job = g_new0 (Job, 1);
	job->refs = 2;
	job->n_vertices = shape->n_vertices;
	job->n_indices = n;
	job->deforms = thing->deforms;
	/* no mesh takes more than a share, small things a smaller one; the last
	 * ones get what is left */
	job->target = (guint) ((gfloat) (self->budget / 32) * CLAMP (extent (thing) / (0.01f * self->distance), 0.08f, 1.0f));
	job->target = MIN (n / 3, MAX (job->target, 12));
	if (thing->deforms)
		job->target = MIN (job->target, 4000);
	if (job->target > left / 4 && used > self->budget / 2)
		job->target = MAX (left / 4, 12);
	job->positions = g_memdup2 (shape->positions, (gsize) shape->n_vertices * 3u * sizeof (gfloat));
	if (shape->normals != NULL)
		job->normals = g_memdup2 (shape->normals, (gsize) shape->n_vertices * 3u * sizeof (gfloat));
	if (shape->texcoords != NULL)
		job->texcoords = g_memdup2 (shape->texcoords, (gsize) shape->n_vertices * 2u * sizeof (gfloat));
	if (shape->colors != NULL)
		job->colors = g_memdup2 (shape->colors, (gsize) shape->n_vertices * 4u);
	job->indices = g_new (guint32, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		job->indices[i] = shape->indices != NULL ? shape->indices[i] : i;
		if (job->indices[i] >= shape->n_vertices)
			job->indices[i] = 0;
	}
	s->job = job;
	s->source = MAX (n, 1u);
	s->source_vertices = shape->n_vertices;
	if (self->pool == NULL)
		self->pool = g_thread_pool_new (work, self, 2, FALSE, NULL);
	g_thread_pool_push (self->pool, job, NULL);
	self->copy_budget -= MIN (shape->n_vertices, self->copy_budget);
	return TRUE;
}

/* The world to world matrix that takes a thing back to where it was. */
static void
find_before (LrgRayScene       *self,
             const LrgRayThing *thing,
             const gfloat      *inverse,
             gfloat            *back)
{
	guint64  key = thing->thing_key;
	Place   *p;

	/* several with one name are told apart by their order */
	while ((p = (Place *) g_hash_table_lookup (self->places, &key)) != NULL && p->frame == self->frame)
		key++;
	if (p == NULL)
	{
		p = g_new0 (Place, 1);
		g_hash_table_insert (self->places, g_memdup2 (&key, sizeof key), p);
	}
	memcpy (p->before, p->world, sizeof p->before);
	p->before_frame = p->frame;
	memcpy (p->world, thing->world, sizeof p->world);
	p->frame = self->frame;
	if (p->before_frame + 1 == p->frame && p->before_frame != 0 && memcmp (p->before, p->world, sizeof p->world) != 0)
		lrg_math3d_multiply (p->before, inverse, back);
	else
		lrg_math3d_identity (back);
}

/* All of a shape's vertices in one number. */
static guint64
checksum (const LrgRayShape *shape)
{
	guint64 h = G_GUINT64_CONSTANT (14695981039346656037);
	gsize   n = (gsize) shape->n_vertices * 3u, i;

	for (i = 0; i < n; i++)
	{
		guint32 bits;

		memcpy (&bits, shape->positions + i, sizeof bits);
		h = (h ^ bits) * G_GUINT64_CONSTANT (1099511628211);
	}
	h = (h ^ shape->n_indices) * G_GUINT64_CONSTANT (1099511628211);
	for (i = 0; shape->indices != NULL && i < shape->n_indices; i += 7)
		h = (h ^ shape->indices[i]) * G_GUINT64_CONSTANT (1099511628211);
	return h;
}

gboolean
_lrg_ray_scene_add (LrgRayScene       *self,
                    const LrgRayThing *thing)
{
	Shape   *s;
	Thing    t;
	gfloat   box[6];
	gfloat   scale = 0.0f;
	guint    c, k;

	if (self->things->len >= LRG_RAY_SCENE_MAX_THINGS || thing->shape.positions == NULL || thing->shape.n_vertices < 3)
	{
		self->stats.left_out++;
		return FALSE;
	}
	s = (Shape *) g_hash_table_lookup (self->shapes, &thing->shape_key);
	if (s == NULL)
	{
		s = g_new0 (Shape, 1);
		g_hash_table_insert (self->shapes, g_memdup2 (&thing->shape_key, sizeof thing->shape_key), s);
	}
	s->seen = self->frame;
	if (s->job != NULL && g_atomic_int_get (&s->job->state) == 1)
		(void) take_result (self, s);
	if (s->job == NULL && s->later <= self->frame && (s->source == 0 || s->source_vertices != thing->shape.n_vertices ||
	                                                  (!thing->deforms && s->stamp != thing->revision)))
	{
		/* many at once take turns: their vertices are copied here */
		if (self->copy_budget == 0)
			s->later = self->frame + 1;
		else
		{
			const guint64 sum = checksum (&thing->shape);

			/* the number may say that something of a larger thing changed */
			if ((s->source != 0 && sum == s->checksum && s->source_vertices == thing->shape.n_vertices) ||
			    start_job (self, s, thing))
			{
				s->stamp = thing->revision;
				s->checksum = sum;
				s->later = 0;
			}
			else
				s->later = self->frame + TRY_AGAIN;
		}
	}
	if (s->mesh == NULL)
	{
		if (s->job != NULL || s->later == self->frame + 1)
			self->stats.waiting++;
		return FALSE;
	}
	if (thing->deforms && s->mesh->corners != NULL && s->stamp != thing->revision &&
	    s->mesh->n_vertices == thing->shape.n_vertices)
	{
		refit (s->mesh, &thing->shape);
		upload_rows (self, s->row, s->mesh->texels, mesh_texels (s->mesh));
		s->stamp = thing->revision;
	}

	memset (&t, 0, sizeof t);
	t.shape = s;
	if (!lrg_math3d_invert (thing->world, t.inverse))
		return FALSE;
	find_before (self, thing, t.inverse, t.back);
	for (k = 0; k < 3; k++)
	{
		box[k] = box[3 + k] = thing->world[12 + k];
		scale = MAX (scale, sqrtf (thing->world[k * 4] * thing->world[k * 4] + thing->world[k * 4 + 1] * thing->world[k * 4 + 1] +
		                           thing->world[k * 4 + 2] * thing->world[k * 4 + 2]));
		for (c = 0; c < 3; c++)
		{
			gfloat a = thing->world[c * 4 + k] * s->mesh->bounds[c], b = thing->world[c * 4 + k] * s->mesh->bounds[3 + c];

			box[k] += MIN (a, b);
			box[3 + k] += MAX (a, b);
		}
	}
	if (!isfinite (box[0] + box[1] + box[2] + box[3] + box[4] + box[5]))
		return FALSE;
	t.slack = s->mesh->slack * scale;
	t.material = thing->material;
	t.one_sided = thing->one_sided;
	t.layer = get_layer (self, thing->material.albedo, thing->material.cutoff > 0.0f ? 0 : thing->material.orm,
	                     thing->material.cutoff > 0.0f ? 0 : thing->material.metallic_gloss, thing->material.cutoff > 0.0f);
	t.glow = get_layer (self, thing->material.emission_map, 0, 0, TRUE);
	t.plain = self->layers_texture == 0 || thing->material.albedo == rlGetTextureIdDefault ();
	t.mapped = t.layer >= 0 && thing->material.cutoff <= 0.0f;
	g_array_append_val (self->things, t);
	g_array_append_vals (self->boxes, box, 1);
	return TRUE;
}

/* One row of an affine matrix. */
static void
put_row (gfloat       *out,
         const gfloat *m,
         guint         row)
{
	out[0] = m[row];
	out[1] = m[4 + row];
	out[2] = m[8 + row];
	out[3] = m[12 + row];
}

void
_lrg_ray_scene_end (LrgRayScene *self)
{
	g_autofree BvhNode *tree = NULL;
	guint               n = self->things->len, i, k, first, texels;
	GHashTableIter      iter;
	gpointer            value;

	self->n_nodes = 0;
	self->stats.things = n;
	self->stats.meshes = self->stats.triangles = 0;
	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (((Shape *) value)->mesh != NULL)
		{
			self->stats.meshes++;
			self->stats.triangles += ((Shape *) value)->mesh->n_triangles;
		}
	if (n == 0)
		return;
	if (self->texels == NULL)
		self->texels = g_new (gfloat, FRAME_TEXELS * 4);
	g_clear_pointer (&self->order, g_free);
	tree = _lrg_bake_bvh_build_boxes ((const gfloat *) (gpointer) self->boxes->data, n, &self->order);
	self->n_nodes = pack_nodes (tree, self->texels);
	first = self->n_nodes * 4;
	for (i = 0; i < n; i++)
	{
		const Thing   *t = &g_array_index (self->things, Thing, self->order[i]);
		const RayMesh *m = t->shape->mesh;
		gfloat        *out = self->texels + ((gsize) first + (gsize) i * LRG_RAY_THING_TEXELS) * 4u;
		gint           at = t->shape->row * LRG_RAY_GEOMETRY_WIDTH;

		for (k = 0; k < 3; k++)
		{
			put_row (out + k * 4, t->inverse, k);
			put_row (out + 16 + k * 4, t->back, k);
			/* a map without a copy so far: neither white nor black */
			out[28 + k] = t->material.color[k] * (t->layer < 0 && t->material.albedo != 0 && !t->plain ? 0.5f : 1.0f);
			out[36 + k] = t->material.emission[k];
		}
		out[12] = (gfloat) at;
		out[13] = (gfloat) (at + (gint) m->n_nodes * 4);
		out[14] = t->slack;
		out[15] = t->one_sided ? 2.0f : t->material.cutoff > 0.0f && t->layer >= 0 ? 1.0f : 0.0f;
		out[31] = t->material.cutoff;
		out[32] = t->material.roughness;
		out[33] = t->material.metallic;
		out[34] = t->material.coat;
		out[35] = t->material.coat_roughness;
		out[39] = (gfloat) (at + (gint) (m->n_nodes * 4 + m->n_triangles * 3));
		out[40] = (gfloat) t->layer;
		out[41] = (gfloat) t->glow;
		out[42] = t->mapped ? 1.0f : 0.0f;
		out[43] = 0.0f;
		memset (out + 44, 0, 4 * sizeof (gfloat));
	}
	if (self->geometry == 0)
		return;
	/* what is drawn into a texture now and then shows, a layer at a time */
	if (self->frame % 8 == 0)
	{
		Layer *l = &self->layers[self->frame / 8 % N_LAYERS];

		if (l->drawn && l->seen == self->frame)
			draw_layer (self, self->frame / 8 % N_LAYERS);
	}
	texels = first + n * LRG_RAY_THING_TEXELS;
	rlUpdateTexture (self->frames[self->frame % N_FRAMES], 0, 0, LRG_RAY_FRAME_WIDTH,
	                 (gint) ((texels + LRG_RAY_FRAME_WIDTH - 1) / LRG_RAY_FRAME_WIDTH),
	                 RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, self->texels);
}

gboolean
_lrg_ray_scene_wait (LrgRayScene *self,
                     guint        milliseconds)
{
	const gint64   until = g_get_monotonic_time () + (gint64) milliseconds * 1000;
	GHashTableIter iter;
	gpointer       value;
	gboolean       all = TRUE;

	g_mutex_lock (&self->lock);
	g_hash_table_iter_init (&iter, self->shapes);
	while (all && g_hash_table_iter_next (&iter, NULL, &value))
	{
		const Shape *s = (const Shape *) value;

		while (all && s->job != NULL && g_atomic_int_get (&s->job->state) == 0)
			all = g_cond_wait_until (&self->done, &self->lock, until);
	}
	g_mutex_unlock (&self->lock);
	return all;
}

void
_lrg_ray_scene_bind (LrgRayScene *self,
                     guint        program,
                     gint         unit)
{
	const guint  textures[2] = { self->geometry, self->frames[self->frame % N_FRAMES] };
	const gchar *const names[3] = { "lrgRayGeometry", "lrgRayFrame", "lrgRayTextures" };
	gfloat       scene[4] = { (gfloat) self->n_nodes * 4.0f, 0.0f, 0.0f, LAYER_SIZE };
	gint         i;

	rlEnableShader (program);
	for (i = 0; i < 3; i++)
	{
		gint at = unit + i;

		rlActiveTextureSlot (at);
		if (i < 2)
			rlEnableTexture (textures[i]);
		else
			self->bind_texture (GL_TEXTURE_2D_ARRAY_, self->layers_texture);
		rlSetUniform (rlGetLocationUniform (program, names[i]), &at, RL_SHADER_UNIFORM_INT, 1);
	}
	rlActiveTextureSlot (0);
	if (self->geometry != 0 && self->n_nodes > 0)
		scene[1] = (gfloat) self->things->len;
	rlSetUniform (rlGetLocationUniform (program, "lrgRayScene"), scene, RL_SHADER_UNIFORM_VEC4, 1);
}

void
_lrg_ray_scene_unbind (LrgRayScene *self,
                       gint         unit)
{
	rlActiveTextureSlot (unit + 2);
	self->bind_texture (GL_TEXTURE_2D_ARRAY_, 0);
	rlActiveTextureSlot (unit + 1);
	rlDisableTexture ();
	rlActiveTextureSlot (unit);
	rlDisableTexture ();
	rlActiveTextureSlot (0);
}

void
_lrg_ray_scene_get_stats (LrgRayScene      *self,
                          LrgRaySceneStats *out)
{
	*out = self->stats;
	out->bytes = 0;
	if (self->geometry != 0)
		out->bytes = ((gsize) LRG_RAY_GEOMETRY_WIDTH * (gsize) self->height +
		              (gsize) N_FRAMES * LRG_RAY_FRAME_WIDTH * (gsize) self->frame_height) * 16u +
		             (gsize) N_LAYERS * LAYER_SIZE * LAYER_SIZE * 4u * 4u / 3u;
}

/* ==========================================================================
 * The search on the processor
 * ========================================================================== */

static gfloat
enter_box (const gfloat *half,
           const gfloat *o,
           const gfloat *d,
           gfloat        longest)
{
	gfloat near = 0.0f, far = longest;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		gfloat inv = 1.0f / (fabsf (d[k]) < 1e-9f ? 1e-9f : d[k]);
		gfloat a = (half[k] - o[k]) * inv, b = (half[4 + k] - o[k]) * inv;

		near = MAX (near, MIN (a, b));
		far = MIN (far, MAX (a, b));
	}
	return near <= far ? near : G_MAXFLOAT;
}

static void
trace_nodes (const gfloat *nodes,
             const gfloat *tris,
             const gfloat *o,
             const gfloat *d,
             gfloat        slack,
             gboolean      one_sided,
             gfloat       *t,
             gboolean     *hit)
{
	gint stack[LRG_RAY_STACK * 2];
	gint sp = 0;

	stack[sp++] = 0;
	while (sp > 0)
	{
		gint  cur = stack[--sp], i;
		guint side;

		if (cur >= 0)
		{
			for (side = 0; side < 2; side++)
			{
				const gfloat *half = nodes + (gsize) cur * 16u + side * 8;

				if (enter_box (half, o, d, *t) < G_MAXFLOAT && sp < (gint) G_N_ELEMENTS (stack))
					stack[sp++] = (gint) half[3];
			}
			continue;
		}
		for (i = 0; i <= ((-cur - 1) & 3); i++)
		{
			const gfloat *tri = tris + (gsize) (((-cur - 1) >> 2) + i) * 12u;
			gfloat        q[3], w[3], s[3], det, u, v, at;
			guint         k;

			q[0] = d[1] * tri[10] - d[2] * tri[9];
			q[1] = d[2] * tri[8] - d[0] * tri[10];
			q[2] = d[0] * tri[9] - d[1] * tri[8];
			det = tri[4] * q[0] + tri[5] * q[1] + tri[6] * q[2];
			if (det == 0.0f || (one_sided && det < 0.0f))
				continue;
			for (k = 0; k < 3; k++)
				s[k] = o[k] - tri[k];
			u = (s[0] * q[0] + s[1] * q[1] + s[2] * q[2]) / det;
			w[0] = s[1] * tri[6] - s[2] * tri[5];
			w[1] = s[2] * tri[4] - s[0] * tri[6];
			w[2] = s[0] * tri[5] - s[1] * tri[4];
			v = (d[0] * w[0] + d[1] * w[1] + d[2] * w[2]) / det;
			at = (tri[8] * w[0] + tri[9] * w[1] + tri[10] * w[2]) / det;
			if (u < 0.0f || v < 0.0f || u + v > 1.0f || at <= slack || at >= *t)
				continue;
			*t = at;
			*hit = TRUE;
		}
	}
}

gboolean
_lrg_ray_scene_trace_cpu (LrgRayScene  *self,
                          const gfloat *origin,
                          const gfloat *direction,
                          gfloat        longest,
                          gfloat       *out_t,
                          guint        *out_thing)
{
	gint     stack[LRG_RAY_STACK * 2];
	gint     sp = 0;
	gboolean found = FALSE;

	*out_t = longest;
	*out_thing = 0;
	if (self->n_nodes == 0)
		return FALSE;
	stack[sp++] = 0;
	while (sp > 0)
	{
		gint  cur = stack[--sp], i;
		guint side, k;

		if (cur >= 0)
		{
			for (side = 0; side < 2; side++)
			{
				const gfloat *half = self->texels + (gsize) cur * 16u + side * 8;

				if (enter_box (half, origin, direction, *out_t) < G_MAXFLOAT && sp < (gint) G_N_ELEMENTS (stack))
					stack[sp++] = (gint) half[3];
			}
			continue;
		}
		for (i = 0; i <= ((-cur - 1) & 3); i++)
		{
			guint          which = (guint) ((-cur - 1) >> 2) + (guint) i;
			const gfloat  *t = self->texels + ((gsize) self->n_nodes * 4u + (gsize) which * LRG_RAY_THING_TEXELS) * 4u;
			const RayMesh *m = g_array_index (self->things, Thing, self->order[which]).shape->mesh;
			gfloat         o[3], d[3];
			gboolean       hit = FALSE;

			for (k = 0; k < 3; k++)
			{
				const gfloat *r = t + k * 4;

				o[k] = r[0] * origin[0] + r[1] * origin[1] + r[2] * origin[2] + r[3];
				d[k] = r[0] * direction[0] + r[1] * direction[1] + r[2] * direction[2];
			}
			trace_nodes (m->texels, m->texels + (gsize) m->n_nodes * 16u, o, d, t[14], t[15] > 1.5f, out_t, &hit);
			if (hit)
			{
				found = TRUE;
				*out_thing = self->order[which];
			}
		}
	}
	return found;
}
