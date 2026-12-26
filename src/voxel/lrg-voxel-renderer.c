/* lrg-voxel-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Per-chunk voxel drawing. CPU meshes come from the renderer's own
 * mesher (automatic meshing) or from outside; GPU parts are created on
 * the first draw after a change. Culling reads the current 3D mode's
 * view and projection, so the same calls work for the main camera and
 * for shadow cascades.
 *
 * Camera-relative rendering: meshes are chunk-local, so a chunk is placed
 * by its model matrix alone. The renderer keeps a double-precision render
 * origin and translates each chunk by (chunk corner - origin), computed
 * in double and only then cast to float. The 3D mode's view (and so the
 * eye recovered from it) is in that same render space, so culling, the
 * view distance and depth sorting use chunk boxes shifted by the origin.
 * Far from the world origin the floats the GPU sees stay small and keep
 * their precision; the default origin (0, 0, 0) draws exactly as before.
 *
 * Shadow sky culling (0.23): each mesh pass also records whether the
 * chunk holds any sky light (from the same chunk copy it meshed, so a
 * relight, which marks chunks dirty, refreshes it). draw_casters() can
 * then skip chunks that no sky light reaches: the chunk and its six face
 * neighbours all known to be dark. Such a chunk sits inside the rock mass
 * or in a sealed cave, and its shadow could only fall on unlit surfaces.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-voxel-renderer.h"
#include "lrg-voxel-volume.h"
#include "lrg-voxel-streamer.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-wetness-private.h"
#include "lrg-voxel-surface-glsl-private.h"
#include "lrg-voxel-grid-private.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-light-set.h"
#include "../graphics/lrg-light-set-private.h"
#include "../core/lrg-prewarmable.h"
#include "../core/lrg-prewarm.h"
#include "../debug/lrg-profiler.h"
#include "../lrg-log.h"

typedef struct
{
	gint              c[3];
	LrgVoxelMeshData *opaque;
	LrgVoxelMeshData *transparent;
	GPtrArray        *gpu_opaque;       /* GrlMesh parts */
	GPtrArray        *gpu_transparent;
	gboolean          gpu_stale;
	gdouble           lo[3];            /* world-space box (double: far chunks) */
	gdouble           hi[3];
	gfloat            sort_depth;
	guint             lod;              /* 0.22.1: the level of detail of the meshes */
} ChunkEntry;

/* the mesher settings a worker mesher mirrors */
typedef struct
{
	gboolean greedy;
	gboolean ao;
	gfloat   ao_strength;
	gboolean smooth;
	gboolean face_shading;
	gfloat   min_light;
	gboolean texture_array;
	gboolean glow;
} MesherSettings;

/* one chunk meshed off the world's thread */
typedef struct
{
	gint64            key;
	gint              c[3];
	guint             generation;
	guint64           conn;         /* out: face connectivity (connectivity()) */
	guint             sky;          /* out: SKY_* of the meshed chunk (sky_state()) */
	guint             lod;          /* 0: from the snapshot; n: 2^n voxels become one */
	LrgVoxelWorld    *snapshot;     /* the chunk and its 26 neighbours (lod > 0: its 6), copied */
	LrgVoxelMesher   *mesher;       /* (owned ref) shared, read-only while meshing */
	LrgVoxelMeshData *opaque;
	LrgVoxelMeshData *transparent;
	GAsyncQueue      *results;      /* (owned ref) */
} MeshJob;

/* the uniforms of LRG_VOXEL_SURFACE_GLSL */
enum
{
	SURFACE_ON,
	SURFACE_MAP,
	SURFACE_STATE,
	SURFACE_PLACE,
	SURFACE_SIZE,
	SURFACE_ZENITH,
	SURFACE_HORIZON,
	SURFACE_N_LOCS
};

struct _LrgVoxelRenderer
{
	GObject           parent_instance;

	LrgVoxelWorld    *world;
	gulong            unloaded_id;
	LrgVoxelMesher   *mesher;
	GHashTable       *chunks;    /* gint64* key -> ChunkEntry */
	GHashTable       *pending;   /* gint64* key set */
	gboolean          auto_mesh;
	guint             budget;
	gfloat            view_distance;
	gdouble           origin[3];        /* render origin, world units */
	GrlShader        *shader;
	guint64           registry_revision;

	/* GPU state */
	gboolean          material_ready;
	Material          material;
	Shader            default_shader;
	GrlTexture       *atlas;
	gchar            *atlas_path;

	/* texture-array mode (0.20): the atlas cut into GL_TEXTURE_2D_ARRAY
	 * layers, one per tile plus a white one; array_id 0 = not loaded */
	gboolean          texture_array;
	guint             array_id;
	gchar            *array_path;
	gboolean          array_failed;     /* this GL cannot: atlas mode */
	gboolean          array_shader_ready;
	Shader            array_shader;     /* used while no shader is set */
	gboolean          array_warned;     /* a set shader lacks albedoArray */
	gdouble           animation_time;   /* 0.27: the scroll clock, NAN: the window's */
	gfloat            alpha_cutoff;     /* 0.30: the opaque pass discards texels below this */
	guint             cutoff_shader;    /* the shader cutoff_loc was looked up in (0: none yet) */
	gint              cutoff_loc;       /* its alphaCutoff uniform, -1: it has none */

	/* 0.36: blocks that shine and surfaces in the rain */
	gfloat            glow;             /* 0: off */
	LrgVoxelWetness  *wetness;          /* (owned ref) (nullable) */
	guint             surface_shader;   /* the shader surface_locs were looked up in */
	gint              surface_locs[SURFACE_N_LOCS];

	/* async meshing (0.21): snapshots meshed on a pool, applied in update */
	guint             workers;          /* 0: mesh inside update */
	GThreadPool      *pool;
	GAsyncQueue      *results;          /* MeshJob*, finished */
	GHashTable       *inflight;         /* gint64* key -> GUINT generation */
	guint             generation;
	LrgVoxelMesher   *worker_mesher;    /* registry copy + self->mesher's settings */
	MesherSettings    worker_settings;
	LrgVoxelBlockRegistry *worker_registry_source;
	guint64           worker_registry_revision;

	/* visibility culling (0.22) */
	gboolean          occlusion;
	GHashTable       *conn;             /* gint64* key -> guint64* face connectivity */
	GHashTable       *visible;          /* gint64* key set: this pass's chunks (NULL: no culling) */
	guint64           drawn_triangles;  /* by the last draw() */

	/* shadow sky culling (0.23) */
	gboolean          sky_culling;
	GHashTable       *sky;              /* gint64* key -> GUINT SKY_DARK / SKY_LIT; absent: unknown */
	guint             sky_lit;          /* entries that are SKY_LIT */

	/* level of detail (0.22.1) */
	guint             lod_levels;
	guint             lod_ring;         /* chunks */
	gint              lod_eye[3];       /* the eye's chunk the levels were last checked from */
	gboolean          lod_eye_valid;

	LrgVoxelRendererStats stats;
};

static void lrg_voxel_renderer_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVoxelRenderer, lrg_voxel_renderer, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE,
                                                      lrg_voxel_renderer_prewarmable_init))

/* ==========================================================================
 * Chunk entries
 * ========================================================================== */

static void
entry_release_gpu (ChunkEntry *e)
{
	g_clear_pointer (&e->gpu_opaque, g_ptr_array_unref);
	g_clear_pointer (&e->gpu_transparent, g_ptr_array_unref);
	e->gpu_stale = TRUE;
}

static void
entry_free (gpointer data)
{
	ChunkEntry *e = data;

	entry_release_gpu (e);
	g_clear_object (&e->opaque);
	g_clear_object (&e->transparent);
	g_free (e);
}

/* entry_bounds:
 * World-space box of a chunk's meshes (the chunk's box when unknown). */
static void
entry_bounds (LrgVoxelRenderer *self,
              ChunkEntry       *e)
{
	gdouble s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	gfloat lo[3];
	gfloat hi[3];
	gfloat tlo[3];
	gfloat thi[3];
	gboolean any = FALSE;
	guint a;

	for (a = 0; a < 3; a++)
	{
		lo[a] = G_MAXFLOAT;
		hi[a] = -G_MAXFLOAT;
	}
	if (e->opaque != NULL && lrg_voxel_mesh_data_get_bounds (e->opaque, tlo, thi))
	{
		for (a = 0; a < 3; a++)
		{
			lo[a] = MIN (lo[a], tlo[a]);
			hi[a] = MAX (hi[a], thi[a]);
		}
		any = TRUE;
	}
	if (e->transparent != NULL && lrg_voxel_mesh_data_get_bounds (e->transparent, tlo, thi))
	{
		for (a = 0; a < 3; a++)
		{
			lo[a] = MIN (lo[a], tlo[a]);
			hi[a] = MAX (hi[a], thi[a]);
		}
		any = TRUE;
	}
	for (a = 0; a < 3; a++)
	{
		gdouble base = (gdouble) e->c[a] * (gdouble) LRG_VOXEL_CHUNK_SIZE;

		if (!any)
		{
			lo[a] = 0.0f;
			hi[a] = (gfloat) LRG_VOXEL_CHUNK_SIZE;
		}
		e->lo[a] = (base + (gdouble) lo[a]) * s;
		e->hi[a] = (base + (gdouble) hi[a]) * s;
	}
}

/* store_mesh:
 * Installs (or removes, when both are empty) a chunk's meshes. */
static void
store_mesh (LrgVoxelRenderer *self,
            gint              cx,
            gint              cy,
            gint              cz,
            LrgVoxelMeshData *opaque,
            LrgVoxelMeshData *transparent,
            guint             lod)
{
	gint64      key = lrg_voxel_chunk_key (cx, cy, cz);
	ChunkEntry *e;

	if ((opaque == NULL || lrg_voxel_mesh_data_is_empty (opaque)) &&
	    (transparent == NULL || lrg_voxel_mesh_data_is_empty (transparent)))
	{
		g_hash_table_remove (self->chunks, &key);
		return;
	}
	e = g_hash_table_lookup (self->chunks, &key);
	if (e == NULL)
	{
		gint64 *k = g_new (gint64, 1);

		*k = key;
		e = g_new0 (ChunkEntry, 1);
		e->c[0] = cx;
		e->c[1] = cy;
		e->c[2] = cz;
		g_hash_table_insert (self->chunks, k, e);
	}
	entry_release_gpu (e);
	if (opaque != NULL && lrg_voxel_mesh_data_is_empty (opaque))
		opaque = NULL;
	if (transparent != NULL && lrg_voxel_mesh_data_is_empty (transparent))
		transparent = NULL;
	g_set_object (&e->opaque, opaque);
	g_set_object (&e->transparent, transparent);
	e->lod = lod;
	entry_bounds (self, e);
}

/* queue:
 * Adds a chunk to the meshing queue. */
static void
queue (LrgVoxelRenderer *self,
       gint64            key)
{
	gint64 *k;

	if (g_hash_table_contains (self->pending, &key))
		return;
	k = g_new (gint64, 1);
	*k = key;
	g_hash_table_add (self->pending, k);
}

/* ==========================================================================
 * Async meshing (0.21)
 * ========================================================================== */

static void
mesh_job_free (MeshJob *job)
{
	g_clear_object (&job->snapshot);
	g_clear_object (&job->mesher);
	g_clear_object (&job->opaque);
	g_clear_object (&job->transparent);
	g_clear_pointer (&job->results, g_async_queue_unref);
	g_free (job);
}

/* ==========================================================================
 * Visibility culling (0.22)
 * ========================================================================== */

/* face order: -x +x -y +y -z +z; opposite (f) = f ^ 1 */
static const gint face_dir[6][3] = {
	{ -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }
};

#define CONN_ALL (G_GUINT64_CONSTANT (0xfffffffff))   /* all 36 face pairs */

/* connectivity:
 * Which faces of a chunk see each other through it: bit (a * 6 + b) is
 * set when an open cell region touches face a and face b. A cell is
 * closed when its block is opaque, not smooth and a cube (exactly
 * what hides a neighbour's face). A flood fill over the open cells; a uniform chunk is
 * all open or all closed at once. Any thread: reads the chunk and the
 * block table only. */
static guint64
connectivity (LrgVoxelChunk            *chunk,
              const LrgVoxelBlockEntry *blocks,
              guint                     n_blocks)
{
	const guint N = LRG_VOXEL_CHUNK_SIZE;
	g_autofree guint16 *ids = NULL;
	g_autofree guint8  *seen = NULL;
	g_autofree guint32 *stack = NULL;
	guint64 conn = 0;
	guint16 uniform;
	guint   i;

	if (chunk == NULL)
		return CONN_ALL;
	if (lrg_voxel_chunk_is_uniform (chunk, &uniform))
	{
		gboolean closed = uniform < n_blocks && blocks[uniform].mode == LRG_VOXEL_RENDER_OPAQUE &&
		                  !blocks[uniform].smooth && blocks[uniform].shape == LRG_VOXEL_SHAPE_CUBE;

		return closed ? 0 : CONN_ALL;
	}
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (chunk, ids);
	/* seen: 1 = closed or visited */
	seen = g_new0 (guint8, LRG_VOXEL_CHUNK_VOLUME);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		seen[i] = (ids[i] < n_blocks && blocks[ids[i]].mode == LRG_VOXEL_RENDER_OPAQUE && !blocks[ids[i]].smooth &&
		           blocks[ids[i]].shape == LRG_VOXEL_SHAPE_CUBE) ? 1 : 0;
	stack = g_new (guint32, LRG_VOXEL_CHUNK_VOLUME);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint top = 0;
		guint faces = 0;
		guint a;
		guint b;

		if (seen[i])
			continue;
		seen[i] = 1;
		stack[top++] = i;
		while (top > 0)
		{
			guint32 cell = stack[--top];
			guint   x = cell % N;
			guint   y = (cell / N) % N;
			guint   z = cell / (N * N);
			guint   d;

			if (x == 0) faces |= 1u << 0;
			if (x == N - 1) faces |= 1u << 1;
			if (y == 0) faces |= 1u << 2;
			if (y == N - 1) faces |= 1u << 3;
			if (z == 0) faces |= 1u << 4;
			if (z == N - 1) faces |= 1u << 5;
			for (d = 0; d < 6; d++)
			{
				gint nx = (gint) x + face_dir[d][0];
				gint ny = (gint) y + face_dir[d][1];
				gint nz = (gint) z + face_dir[d][2];
				guint ni;

				if (nx < 0 || ny < 0 || nz < 0 || nx >= (gint) N || ny >= (gint) N || nz >= (gint) N)
					continue;
				ni = lrg_voxel_chunk_index ((guint) nx, (guint) ny, (guint) nz);
				if (seen[ni])
					continue;
				seen[ni] = 1;
				stack[top++] = ni;
			}
		}
		for (a = 0; a < 6; a++)
			if (faces & (1u << a))
				for (b = 0; b < 6; b++)
					if (faces & (1u << b))
						conn |= G_GUINT64_CONSTANT (1) << (a * 6 + b);
		if (conn == CONN_ALL)
			break;
	}
	return conn;
}

/* store_conn:
 * Remembers a chunk's connectivity. */
static void
store_conn (LrgVoxelRenderer *self,
            gint64            key,
            guint64           conn)
{
	gint64  *k = g_new (gint64, 1);
	guint64 *v = g_new (guint64, 1);

	*k = key;
	*v = conn;
	g_hash_table_replace (self->conn, k, v);
}

/* ==========================================================================
 * Shadow sky culling (0.23)
 * ========================================================================== */

/* what a mesh pass learnt about a chunk's sky light */
#define SKY_UNKNOWN (0)   /* no light channel (not lit yet, or no lighting) */
#define SKY_DARK    (1)   /* lit, and no cell has sky light */
#define SKY_LIT     (2)   /* some cell has sky light */

/* sky_state:
 * Whether any cell of @chunk has sky light (the high 4 bits of its light
 * byte). A chunk without a light channel is unknown, which culling reads
 * as lit. Any thread: reads a chunk nobody writes (a snapshot copy, or
 * the world's own on the world's thread); never allocates the channel. */
static guint
sky_state (LrgVoxelChunk *chunk)
{
	const guint8 *light;
	guint8        any = 0;
	guint         i;

	if (chunk == NULL || !lrg_voxel_chunk_has_light (chunk))
		return SKY_UNKNOWN;
	light = lrg_voxel_chunk_get_light_data (chunk);
	/* OR everything: a branch-free scan the compiler vectorises */
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		any |= light[i];
	return (any & 0xf0) ? SKY_LIT : SKY_DARK;
}

/* store_sky:
 * Remembers (or, for SKY_UNKNOWN, forgets) a chunk's sky state, keeping
 * the count of lit chunks that tells whether the world has sky light. */
static void
store_sky (LrgVoxelRenderer *self,
           gint64            key,
           guint             state)
{
	guint old = GPOINTER_TO_UINT (g_hash_table_lookup (self->sky, &key));

	if (old == SKY_LIT)
		self->sky_lit--;
	if (state == SKY_LIT)
		self->sky_lit++;
	if (state == SKY_UNKNOWN)
	{
		g_hash_table_remove (self->sky, &key);
		return;
	}
	if (old == SKY_UNKNOWN)
		g_hash_table_insert (self->sky, g_memdup2 (&key, sizeof (key)), GUINT_TO_POINTER (state));
	else
		g_hash_table_replace (self->sky, g_memdup2 (&key, sizeof (key)), GUINT_TO_POINTER (state));
}

/* chunk_sky_dark:
 * Whether no sky light reaches near chunk @c: it and its six face
 * neighbours are all known to be dark. Unknown chunks (not meshed, not
 * loaded, not lit yet) count as lit; a world in which no chunk has sky
 * light (no lighting, or no sun) culls nothing. */
static gboolean
chunk_sky_dark (LrgVoxelRenderer *self,
                const gint       *c)
{
	gint64 key;
	guint  f;

	if (self->sky_lit == 0)
		return FALSE;
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	if (GPOINTER_TO_UINT (g_hash_table_lookup (self->sky, &key)) != SKY_DARK)
		return FALSE;
	for (f = 0; f < 6; f++)
	{
		key = lrg_voxel_chunk_key (c[0] + face_dir[f][0], c[1] + face_dir[f][1], c[2] + face_dir[f][2]);
		if (GPOINTER_TO_UINT (g_hash_table_lookup (self->sky, &key)) != SKY_DARK)
			return FALSE;
	}
	return TRUE;
}

/* what a coarse cell becomes */
typedef enum
{
	COARSE_AIR,
	COARSE_SOLID,
	COARSE_FLUID
} CoarseKind;

/* the full-detail blocks a coarse mesh is made from: a chunk and a border
 * one coarse cell wide around it, x fastest. Plants, posts and other boxes
 * and what is invisible are air in @ids */
typedef struct
{
	LrgVoxelWorld            *world;
	const LrgVoxelBlockEntry *blocks;
	guint                     n_blocks;
	guint16                  *ids;
	guint8                   *light;
	gint                      base[3];   /* the world voxel of @ids[0] */
	guint                     side;      /* CHUNK_SIZE + 2 * factor */
	guint                     factor;
} CoarseSource;

/* most_common:
 * The id that occurs most among the @n in @ids (air does not count); equal
 * counts: the smaller id. At most 64 ids: the columns of a coarse cell. */
static guint16
most_common (const guint16 *ids,
             guint          n)
{
	guint16 best = LRG_VOXEL_AIR;
	guint   best_n = 0;
	guint   i;
	guint   j;

	for (i = 0; i < n; i++)
	{
		guint count = 0;

		if (ids[i] == LRG_VOXEL_AIR || ids[i] == best)
			continue;
		for (j = 0; j < n; j++)
			count += (ids[j] == ids[i]) ? 1 : 0;
		if (count > best_n || (count == best_n && ids[i] < best))
		{
			best_n = count;
			best = ids[i];
		}
	}
	return best;
}

/* coarse_cell:
 * What the factor^3 voxels of coarse cell (@x, @y, @z) of @src become,
 * judged by what is on top of each of its columns, which is what is seen
 * from afar: fluid when at least half the columns end in it (a sheet of
 * water one voxel deep stays water), else solid when half the voxels are.
 *
 * @carry holds, per column, the block of a layer in the cell above that was
 * too thin to be kept (0: none): this cell shows it instead of what it
 * covers, so grass and ice do not turn into the dirt and water below. The
 * cell leaves its own there when it is not kept. A thin layer with nothing
 * right under it (a roof) is kept, thicker, as nothing else would show it. NULL: no such layers.
 *
 * @out_state: the fluid's level, from the mean height of its surface. */
static CoarseKind
coarse_cell (const CoarseSource *src,
             guint               x,
             guint               y,
             guint               z,
             guint16            *carry,
             guint16            *out_id,
             guint16            *out_state)
{
	guint    f = src->factor;
	guint16  solid_top[64];
	guint16  own_top[64];
	guint16  fluid_top[64];
	guint    hanging = 0;    /* columns with air right under the cell */
	guint    n_solid = 0;    /* voxels */
	guint    n_fluid = 0;
	guint    solid_cols = 0;
	guint    fluid_cols = 0;
	gdouble  height = 0.0;
	guint    i;
	guint    j;
	guint    k;
	CoarseKind kind = COARSE_AIR;

	*out_id = LRG_VOXEL_AIR;
	*out_state = 0;
	for (k = 0; k < f; k++)
		for (i = 0; i < f; i++)
		{
			guint    col = k * f + i;
			gboolean topped = FALSE;

			solid_top[col] = (carry != NULL) ? carry[col] : LRG_VOXEL_AIR;
			fluid_top[col] = LRG_VOXEL_AIR;
			own_top[col] = LRG_VOXEL_AIR;
			if (y > 0 && src->ids[x * f + i + src->side * (y * f - 1 + (gsize) src->side * (z * f + k))] == LRG_VOXEL_AIR)
				hanging++;
			if (solid_top[col] != LRG_VOXEL_AIR)
			{
				solid_cols++;
				topped = TRUE;
			}
			for (j = f; j > 0; j--)
			{
				guint   vx = x * f + i;
				guint   vy = y * f + j - 1;
				guint   vz = z * f + k;
				guint16 id = src->ids[vx + src->side * (vy + (gsize) src->side * vz)];

				if (id == LRG_VOXEL_AIR)
					continue;
				if (id < src->n_blocks && src->blocks[id].fluid)
				{
					n_fluid++;
					if (!topped)
					{
						guint16 state = 0;

						/* (a waterlogged cell's state is its fluid's) */
						lrg_voxel_world_get_fluid (src->world, src->base[0] + (gint) vx, src->base[1] + (gint) vy,
						                           src->base[2] + (gint) vz, NULL, &state);
						fluid_top[col] = id;
						fluid_cols++;
						height += (gdouble) (j - 1) + MIN (lrg_voxel_fluid_state_get_level (state), 0.92);
						topped = TRUE;
					}
					continue;
				}
				n_solid++;
				if (own_top[col] == LRG_VOXEL_AIR)
					own_top[col] = id;
				if (!topped)
				{
					solid_top[col] = id;
					solid_cols++;
					topped = TRUE;
				}
			}
		}
	if (fluid_cols * 2 >= f * f && fluid_cols >= solid_cols)
	{
		kind = COARSE_FLUID;
		*out_id = most_common (fluid_top, f * f);
		*out_state = lrg_voxel_fluid_state_new ((guint) lround (height / (gdouble) (fluid_cols * f) * LRG_VOXEL_FLUID_FULL),
		                                        LRG_VOXEL_FLUID_FLOW_NONE, FALSE);
	}
	else if (n_solid * 2 >= f * f * f ||
	         /* a thin layer over fluid: a frozen lake */
	         (carry != NULL && solid_cols * 2 >= f * f && n_fluid * 2 >= f * f * f) ||
	         /* a thin layer with nothing under it that could show it: a roof */
	         (n_solid > 0 && solid_cols * 2 >= f * f && hanging * 2 > f * f))
	{
		kind = COARSE_SOLID;
		*out_id = most_common (solid_top, f * f);
	}
	if (carry != NULL)
		for (i = 0; i < f * f; i++)
			carry[i] = (kind == COARSE_AIR) ? own_top[i] : LRG_VOXEL_AIR;
	return kind;
}

/* coarse_light:
 * The brightest light in the open voxels of a coarse cell, sky and blocks
 * each on their own; full sky light in a cell without any (the faces
 * towards it are only seen where rings of levels do not quite meet). A cell
 * that became fluid has the light in its fluid: at the surface the
 * brightest, @deep under more of it the dimmest, which is what lights the
 * bed. Else far water is brighter than near water, in steps. */
static guint8
coarse_light (const CoarseSource *src,
              guint               x,
              guint               y,
              guint               z,
              gboolean            fluid,
              gboolean            deep)
{
	guint  f = src->factor;
	guint8 sky = 0;
	guint8 lamp = 0;
	gboolean open = FALSE;
	guint  i;
	guint  j;
	guint  k;

	for (k = 0; k < f; k++)
		for (j = 0; j < f; j++)
			for (i = 0; i < f; i++)
			{
				gsize   at = (x * f + i) + src->side * ((y * f + j) + (gsize) src->side * (z * f + k));
				guint16 id = src->ids[at];

				if (id != LRG_VOXEL_AIR && id < src->n_blocks && src->blocks[id].mode == LRG_VOXEL_RENDER_OPAQUE &&
				    !src->blocks[id].fluid)
					continue;
				if (fluid && (id >= src->n_blocks || !src->blocks[id].fluid))
					continue;
				sky = (open && deep) ? MIN (sky, src->light[at] & 0xf0) : MAX (sky, src->light[at] & 0xf0);
				lamp = (open && deep) ? MIN (lamp, src->light[at] & 0x0f) : MAX (lamp, src->light[at] & 0x0f);
				open = TRUE;
			}
	return open ? (guint8) (sky | lamp) : 0xf0;
}

/* mesh_lod:
 * A chunk's meshes downsampled: 2^@lod voxels per side become one
 * (coarse_cell()), scaled back to chunk units. @world holds the chunk and,
 * when they are loaded, its neighbours.
 *
 * Solid blocks are meshed with closed borders, so rings of levels never
 * show holes. What is seen through (0.36.4: water, glass, ice) goes on into
 * the next chunk: closed borders would be walls across a lake. Block states
 * other than a fluid's level, and density, are left out. Any thread. */
static void
mesh_lod (LrgVoxelMesher   *mesher,
          LrgVoxelWorld    *world,
          const gint       *c,
          guint             lod,
          LrgVoxelMeshData *opaque,
          LrgVoxelMeshData *transparent)
{
	g_autoptr(LrgVoxelWorld) coarse = NULL;
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	g_autofree guint16 *ids = NULL;
	g_autofree guint8  *light = NULL;
	g_autofree guint16 *cell_ids = NULL;
	g_autofree guint16 *cell_states = NULL;
	CoarseSource src;
	guint8  *cell_light;
	guint    f = 1u << lod;
	guint    n = LRG_VOXEL_CHUNK_SIZE / f;
	gsize    total;
	gsize    i;
	guint    x;
	guint    y;
	guint    z;
	guint16  uniform;
	guint    a;

	/* nothing to see: the sky, most of the world */
	if (lrg_voxel_chunk_is_uniform (lrg_voxel_world_get_chunk (world, c[0], c[1], c[2]), &uniform) &&
	    uniform == LRG_VOXEL_AIR)
		return;

	src.world = world;
	src.blocks = lrg_voxel_block_registry_peek_entries (lrg_voxel_mesher_get_registry (mesher), &src.n_blocks);
	src.factor = f;
	src.side = LRG_VOXEL_CHUNK_SIZE + 2 * f;
	for (a = 0; a < 3; a++)
		src.base[a] = c[a] * LRG_VOXEL_CHUNK_SIZE - (gint) f;
	total = (gsize) src.side * src.side * src.side;
	ids = g_new (guint16, total);
	light = g_new (guint8, total);
	lrg_voxel_source_copy_region (LRG_VOXEL_SOURCE (world), src.base[0], src.base[1], src.base[2],
	                              src.side, src.side, src.side, ids);
	lrg_voxel_world_copy_channels (world, src.base[0], src.base[1], src.base[2], src.side, src.side, src.side,
	                               light, NULL);
	/* 0.23: plants (cross blocks) are too thin to survive downsampling:
	 * they become air instead of growing into cubes; so do box blocks
	 * (0.31: posts, lamps, rails), or the water they stand in */
	for (i = 0; i < total; i++)
	{
		const LrgVoxelBlockEntry *e;

		if (ids[i] == LRG_VOXEL_AIR || ids[i] >= src.n_blocks)
			continue;
		e = &src.blocks[ids[i]];
		if (e->fluid || (e->shape == LRG_VOXEL_SHAPE_CUBE && e->mode != LRG_VOXEL_RENDER_INVISIBLE))
			continue;
		ids[i] = LRG_VOXEL_AIR;
		if (e->shape == LRG_VOXEL_SHAPE_BOXES)
			lrg_voxel_world_get_fluid (world, src.base[0] + (gint) (i % src.side),
			                           src.base[1] + (gint) (i / src.side % src.side),
			                           src.base[2] + (gint) (i / src.side / src.side), &ids[i], NULL);
	}
	src.ids = ids;
	src.light = light;

	/* the coarse cells and a border of one, at 0 .. n + 1 of one chunk
	 * (n is at most 16) */
	cell_ids = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	cell_states = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	chunk = lrg_voxel_chunk_new ();
	cell_light = lrg_voxel_chunk_get_light_data (chunk);
	for (z = 0; z < n + 2; z++)
		for (x = 0; x < n + 2; x++)
		{
			guint16    carry[64] = { 0 };
			CoarseKind above = COARSE_AIR;

			/* from the top down: thin layers are handed to the cell below */
			for (y = n + 2; y > 0; y--)
			{
				guint    at = lrg_voxel_chunk_index (x, y - 1, z);
				guint16  id;
				guint16  state;
				CoarseKind kind = coarse_cell (&src, x, y - 1, z, carry, &id, &state);
				gboolean border = x == 0 || z == 0 || y == 1 || x == n + 1 || z == n + 1 || y == n + 2;

				cell_light[at] = coarse_light (&src, x, y - 1, z, kind == COARSE_FLUID,
				                               kind == COARSE_FLUID && above == COARSE_FLUID);
				above = kind;
				if (kind == COARSE_AIR || (border && id < src.n_blocks &&
				                           src.blocks[id].mode != LRG_VOXEL_RENDER_TRANSPARENT &&
				                           src.blocks[id].mode != LRG_VOXEL_RENDER_LIQUID))
					continue;
				cell_ids[at] = id;
				cell_states[at] = state;
			}
		}
	lrg_voxel_chunk_set_ids (chunk, cell_ids);
	lrg_voxel_chunk_set_states (chunk, cell_states);
	coarse = lrg_voxel_world_new ();
	lrg_voxel_world_insert_chunk (coarse, 0, 0, 0, chunk);
	lrg_voxel_mesher_mesh_region (mesher, LRG_VOXEL_SOURCE (coarse), 1, 1, 1, n, n, n, opaque, transparent);
	lrg_voxel_mesh_data_transform (opaque, (gfloat) f, 0.0f, 0.0f, 0.0f);
	lrg_voxel_mesh_data_transform (transparent, (gfloat) f, 0.0f, 0.0f, 0.0f);
}

/* lod_for:
 * The level a chunk should be meshed at: 0 within one ring of the eye's
 * chunk (horizontally), 1 beyond it, 2 beyond two rings, ... up to the
 * levels set. */
static guint
lod_for (LrgVoxelRenderer *self,
         const gint       *c)
{
	gdouble dx;
	gdouble dz;
	guint   lod;
	gdouble h;

	if (self->lod_levels == 0 || self->lod_ring == 0 || !self->lod_eye_valid)
		return 0;
	dx = (gdouble) (c[0] - self->lod_eye[0]);
	dz = (gdouble) (c[2] - self->lod_eye[2]);
	h = sqrt (dx * dx + dz * dz);
	if (h <= (gdouble) self->lod_ring)
		return 0;
	lod = (guint) floor (h / (gdouble) self->lod_ring);
	return MIN (lod, self->lod_levels);
}

/* update_lod_eye:
 * Remembers the eye's chunk; when it moved, every chunk whose mesh is at
 * another level than it should be now is queued again. */
static void
update_lod_eye (LrgVoxelRenderer *self,
                gdouble           eye_x,
                gdouble           eye_y,
                gdouble           eye_z)
{
	gdouble        s = (gdouble) lrg_voxel_world_get_voxel_size (self->world) * LRG_VOXEL_CHUNK_SIZE;
	gint           e[3];
	GHashTableIter iter;
	gpointer       value;

	if (self->lod_levels == 0)
		return;
	e[0] = (gint) floor (eye_x / s);
	e[1] = (gint) floor (eye_y / s);
	e[2] = (gint) floor (eye_z / s);
	if (self->lod_eye_valid && memcmp (e, self->lod_eye, sizeof (e)) == 0)
		return;
	memcpy (self->lod_eye, e, sizeof (e));
	self->lod_eye_valid = TRUE;
	g_hash_table_iter_init (&iter, self->chunks);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		ChunkEntry *entry = value;

		if (lod_for (self, entry->c) != entry->lod)
			queue (self, lrg_voxel_chunk_key (entry->c[0], entry->c[1], entry->c[2]));
	}
}

/* mesh_worker:
 * A pool thread meshes one snapshot. Everything it touches is its own:
 * the snapshot world, and a mesher whose registry copy and settings no
 * thread changes while jobs use it. */
static void
mesh_worker (gpointer data,
             gpointer user_data)
{
	MeshJob *job = data;

	(void) user_data;
	job->opaque = lrg_voxel_mesh_data_new ();
	job->transparent = lrg_voxel_mesh_data_new ();
	{
		guint n;
		const LrgVoxelBlockEntry *blocks =
			lrg_voxel_block_registry_peek_entries (lrg_voxel_mesher_get_registry (job->mesher), &n);

		if (job->lod > 0)
			mesh_lod (job->mesher, job->snapshot, job->c, job->lod, job->opaque, job->transparent);
		else
			lrg_voxel_mesher_mesh_chunk (job->mesher, job->snapshot, job->c[0], job->c[1], job->c[2],
			                             job->opaque, job->transparent);
		job->conn = connectivity (lrg_voxel_world_get_chunk (job->snapshot, job->c[0], job->c[1], job->c[2]),
		                          blocks, n);
		job->sky = sky_state (lrg_voxel_world_get_chunk (job->snapshot, job->c[0], job->c[1], job->c[2]));
	}
	/* the copies are not needed any more: free them on this thread */
	g_clear_object (&job->snapshot);
	g_async_queue_push (job->results, job);
}

/* settings_of:
 * The settings of @mesher that change what a mesh looks like. */
static void
settings_of (LrgVoxelMesher *mesher,
             MesherSettings *out)
{
	memset (out, 0, sizeof (*out));
	out->greedy = lrg_voxel_mesher_get_greedy (mesher);
	out->ao = lrg_voxel_mesher_get_ambient_occlusion (mesher);
	out->ao_strength = lrg_voxel_mesher_get_ao_strength (mesher);
	out->smooth = lrg_voxel_mesher_get_smooth_lighting (mesher);
	out->face_shading = lrg_voxel_mesher_get_face_shading (mesher);
	out->min_light = lrg_voxel_mesher_get_min_light (mesher);
	out->texture_array = lrg_voxel_mesher_get_texture_array (mesher);
	out->glow = lrg_voxel_mesher_get_glow (mesher);
}

/* ensure_worker_mesher:
 * The mesher jobs use: a copy of the world's registry (the world's own
 * may change on this thread at any time) with the renderer's mesher
 * settings. Rebuilt when either changes; jobs in flight keep the old one
 * alive through their reference. */
static void
ensure_worker_mesher (LrgVoxelRenderer *self)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (self->world);
	MesherSettings now;

	settings_of (self->mesher, &now);
	if (self->worker_mesher != NULL && reg == self->worker_registry_source &&
	    lrg_voxel_block_registry_get_revision (reg) == self->worker_registry_revision &&
	    memcmp (&now, &self->worker_settings, sizeof (now)) == 0)
		return;
	{
		g_autoptr(LrgVoxelBlockRegistry) copy = lrg_voxel_block_registry_copy (reg);

		g_clear_object (&self->worker_mesher);
		self->worker_mesher = lrg_voxel_mesher_new (copy);
	}
	lrg_voxel_mesher_set_greedy (self->worker_mesher, now.greedy);
	lrg_voxel_mesher_set_ambient_occlusion (self->worker_mesher, now.ao);
	lrg_voxel_mesher_set_ao_strength (self->worker_mesher, now.ao_strength);
	lrg_voxel_mesher_set_smooth_lighting (self->worker_mesher, now.smooth);
	lrg_voxel_mesher_set_face_shading (self->worker_mesher, now.face_shading);
	lrg_voxel_mesher_set_min_light (self->worker_mesher, now.min_light);
	lrg_voxel_mesher_set_texture_array (self->worker_mesher, now.texture_array);
	lrg_voxel_mesher_set_glow (self->worker_mesher, now.glow);
	self->worker_settings = now;
	self->worker_registry_source = reg;
	self->worker_registry_revision = lrg_voxel_block_registry_get_revision (reg);
}

/* make_snapshot:
 * A private world holding copies of a chunk and its 26 neighbours (exact
 * borders, light and states included), or with @faces_only the six it
 * shares a face with. @copies (gint64* key -> chunk)
 * shares one copy of each chunk among the snapshots of one update: the
 * copies are never written, so several workers may read one at once. */
static LrgVoxelWorld *
make_snapshot (LrgVoxelRenderer *self,
               const gint       *c,
               gboolean          faces_only,
               GHashTable       *copies)
{
	LrgVoxelWorld *snap = lrg_voxel_world_new ();
	gint dx;
	gint dy;
	gint dz;

	for (dz = -1; dz <= 1; dz++)
		for (dy = -1; dy <= 1; dy++)
			for (dx = -1; dx <= 1; dx++)
			{
				gint64         key = lrg_voxel_chunk_key (c[0] + dx, c[1] + dy, c[2] + dz);
				LrgVoxelChunk *copy;

				if (faces_only && ABS (dx) + ABS (dy) + ABS (dz) > 1)
					continue;
				copy = g_hash_table_lookup (copies, &key);
				if (copy == NULL)
				{
					LrgVoxelChunk *src = lrg_voxel_world_get_chunk (self->world, c[0] + dx, c[1] + dy, c[2] + dz);

					if (src == NULL)
						continue;
					copy = lrg_voxel_chunk_copy (src);
					g_hash_table_insert (copies, g_memdup2 (&key, sizeof (key)), copy);
				}
				lrg_voxel_world_insert_chunk (snap, c[0] + dx, c[1] + dy, c[2] + dz, copy);
			}
	return snap;
}

/* stop_workers:
 * Waits for the pool to finish every job it was given, frees every result
 * and queues the chunks that were in flight again. The pool is not freed
 * with immediate TRUE: GLib then drops jobs without running or freeing
 * them (the queued ones, and one a thread took just before the stop, which
 * no item free function sees), and each job owns its snapshot. At most two
 * jobs per worker are in flight, so the wait is short. */
static void
stop_workers (LrgVoxelRenderer *self)
{
	MeshJob *job;

	if (self->pool != NULL)
		g_thread_pool_free (g_steal_pointer (&self->pool), FALSE, TRUE);
	if (self->results != NULL)
	{
		while ((job = g_async_queue_try_pop (self->results)) != NULL)
			mesh_job_free (job);
	}
	if (self->inflight != NULL)
	{
		GHashTableIter iter;
		gpointer       k;

		g_hash_table_iter_init (&iter, self->inflight);
		while (g_hash_table_iter_next (&iter, &k, NULL))
			if (self->pending != NULL)
				queue (self, *(gint64 *) k);
		g_hash_table_remove_all (self->inflight);
	}
}

static void
on_chunk_unloaded (LrgVoxelWorld *world,
                   gint           cx,
                   gint           cy,
                   gint           cz,
                   gpointer       user_data)
{
	LrgVoxelRenderer *self = user_data;
	gint64            key = lrg_voxel_chunk_key (cx, cy, cz);

	g_hash_table_remove (self->chunks, &key);
	g_hash_table_remove (self->pending, &key);
	if (self->conn != NULL)
		g_hash_table_remove (self->conn, &key);
	if (self->sky != NULL)
		store_sky (self, key, SKY_UNKNOWN);
	/* a result still on its way is dropped when it lands */
	if (self->inflight != NULL)
		g_hash_table_remove (self->inflight, &key);
}

/* ==========================================================================
 * GPU resources
 * ========================================================================== */

/* ensure_material:
 * The raylib material chunks draw with (needs a context). */
static gboolean
ensure_material (LrgVoxelRenderer *self)
{
	if (self->material_ready)
		return TRUE;
	if (!IsWindowReady ())
		return FALSE;
	self->material = LoadMaterialDefault ();
	self->default_shader = self->material.shader;
	self->material_ready = TRUE;
	return TRUE;
}

/* ensure_atlas:
 * Loads the registry's atlas with one white tile row appended (the tile
 * untextured faces sample), or drops it when the registry has none. */
static void
ensure_atlas (LrgVoxelRenderer *self)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (self->world);
	const gchar *path;
	guint tx;
	guint ty;

	path = lrg_voxel_block_registry_get_atlas (reg, &tx, &ty);
	if (g_strcmp0 (path, self->atlas_path) == 0)
		return;
	g_clear_object (&self->atlas);
	g_free (self->atlas_path);
	self->atlas_path = g_strdup (path);
	if (path == NULL)
		return;
	{
		g_autoptr(GrlImage) image = grl_image_new_from_file (path);
		g_autoptr(GrlColor) white = grl_color_new (255, 255, 255, 255);
		gint w;
		gint h;

		if (image == NULL || !grl_image_is_valid (image))
		{
			lrg_debug (LRG_LOG_DOMAIN_VOXEL, "voxel atlas '%s' could not be loaded", path);
			return;
		}
		w = grl_image_get_width (image);
		h = grl_image_get_height (image);
		grl_image_resize_canvas (image, w, h + h / (gint) MAX (ty, 1u), 0, 0, white);
		self->atlas = grl_texture_new_from_image (image);
		if (self->atlas != NULL)
			grl_texture_set_filter (self->atlas, GRL_TEXTURE_FILTER_POINT);
	}
}

/* ==========================================================================
 * Texture arrays (0.20)
 * ========================================================================== */

/* GL entry points and enums the array path needs; raylib's rlgl does not
 * wrap 3D textures, so they are resolved with rlGetProcAddress() as
 * lrg-gpu-timer.c does. */
#define VOX_GL_TEXTURE_2D_ARRAY         (0x8C1A)
#define VOX_GL_TEXTURE0                 (0x84C0)
#define VOX_GL_RGBA8                    (0x8058)
#define VOX_GL_RGBA                     (0x1908)
#define VOX_GL_UNSIGNED_BYTE            (0x1401)
#define VOX_GL_TEXTURE_MAG_FILTER       (0x2800)
#define VOX_GL_TEXTURE_MIN_FILTER       (0x2801)
#define VOX_GL_TEXTURE_WRAP_S           (0x2802)
#define VOX_GL_TEXTURE_WRAP_T           (0x2803)
#define VOX_GL_NEAREST                  (0x2600)
#define VOX_GL_REPEAT                   (0x2901)
#define VOX_GL_TEXTURE_MAX_LEVEL        (0x813D)
#define VOX_GL_UNPACK_ALIGNMENT         (0x0CF5)
#define VOX_GL_MAX_ARRAY_TEXTURE_LAYERS (0x88FF)

typedef void (*VoxGenTextures)    (gint n, guint *ids);
typedef void (*VoxDeleteTextures) (gint n, const guint *ids);
typedef void (*VoxBindTexture)    (guint target, guint id);
typedef void (*VoxActiveTexture)  (guint unit);
typedef void (*VoxTexParameteri)  (guint target, guint pname, gint value);
typedef void (*VoxPixelStorei)    (guint pname, gint value);
typedef void (*VoxGetIntegerv)    (guint pname, gint *value);
typedef void (*VoxTexImage3D)     (guint target, gint level, gint internal_format, gint width,
                                   gint height, gint depth, gint border, guint format, guint type,
                                   const void *pixels);

typedef struct
{
	gboolean          resolved;
	VoxGenTextures    gen_textures;
	VoxDeleteTextures delete_textures;
	VoxBindTexture    bind_texture;
	VoxActiveTexture  active_texture;
	VoxTexParameteri  tex_parameteri;
	VoxPixelStorei    pixel_storei;
	VoxGetIntegerv    get_integerv;
	VoxTexImage3D     tex_image_3d;
} VoxGl;

static VoxGl vox_gl;

/* vox_gl_resolve:
 * Resolves the entry points once (main thread, with a context).
 * Returns FALSE when any is missing (GL without texture arrays). */
static gboolean
vox_gl_resolve (void)
{
	if (!vox_gl.resolved)
	{
		vox_gl.gen_textures = (VoxGenTextures) rlGetProcAddress ("glGenTextures");
		vox_gl.delete_textures = (VoxDeleteTextures) rlGetProcAddress ("glDeleteTextures");
		vox_gl.bind_texture = (VoxBindTexture) rlGetProcAddress ("glBindTexture");
		vox_gl.active_texture = (VoxActiveTexture) rlGetProcAddress ("glActiveTexture");
		vox_gl.tex_parameteri = (VoxTexParameteri) rlGetProcAddress ("glTexParameteri");
		vox_gl.pixel_storei = (VoxPixelStorei) rlGetProcAddress ("glPixelStorei");
		vox_gl.get_integerv = (VoxGetIntegerv) rlGetProcAddress ("glGetIntegerv");
		vox_gl.tex_image_3d = (VoxTexImage3D) rlGetProcAddress ("glTexImage3D");
		vox_gl.resolved = TRUE;
	}
	return vox_gl.gen_textures != NULL && vox_gl.delete_textures != NULL &&
	       vox_gl.bind_texture != NULL && vox_gl.active_texture != NULL &&
	       vox_gl.tex_parameteri != NULL && vox_gl.pixel_storei != NULL &&
	       vox_gl.get_integerv != NULL && vox_gl.tex_image_3d != NULL;
}

/* the built-in array shader: raylib's default (vertex colour x texture)
 * with the layer from texcoord2.x, and (0.27) the texture scrolled along
 * V by texcoord2.y tiles per second (flowing fluid) */
static const gchar array_vs[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"in vec2 vertexTexCoord;\n"
	"in vec2 vertexTexCoord2;\n"
	"in vec4 vertexColor;\n"
	"uniform mat4 mvp;\n"
	"uniform float lrgScrollTime;\n"
	"out vec2 fragTexCoord;\n"
	"out float fragLayer;\n"
	"out vec4 fragColor;\n"
	"void main() {\n"
	"    fragTexCoord = vertexTexCoord + vec2(0.0, vertexTexCoord2.y * lrgScrollTime);\n"
	"    fragLayer = vertexTexCoord2.x;\n"
	"    fragColor = vertexColor;\n"
	"    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
	"}\n";

static const gchar array_fs[] =
	LRG_GLSL_HEADER
	"in vec2 fragTexCoord;\n"
	"in float fragLayer;\n"
	"in vec4 fragColor;\n"
	"uniform sampler2DArray albedoArray;\n"
	"uniform vec4 colDiffuse;\n"
	"uniform float alphaCutoff;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	/* (0.36: a layer above 65536 marks a block that shines) */
	"    finalColor = texture(albedoArray, vec3(fragTexCoord, mod(floor(fragLayer + 0.5), 65536.0)))\n"
	"                 * colDiffuse * fragColor;\n"
	"    if (finalColor.a < alphaCutoff) discard;\n"
	"}\n";

/* release_array:
 * Drops the array texture and the built-in array shader (main thread). */
static void
release_array (LrgVoxelRenderer *self)
{
	if (self->array_id != 0 && vox_gl_resolve () && IsWindowReady ())
		vox_gl.delete_textures (1, &self->array_id);
	self->array_id = 0;
	g_clear_pointer (&self->array_path, g_free);
	if (self->array_shader_ready)
	{
		if (IsWindowReady ())
			UnloadShader (self->array_shader);
		self->array_shader_ready = FALSE;
	}
}

/* array_fail:
 * This GL cannot draw the array (or the atlas cannot be cut into one):
 * mesh with atlas tiles again, once. */
static void
array_fail (LrgVoxelRenderer *self,
            const gchar      *why)
{
	lrg_warning (LRG_LOG_DOMAIN_VOXEL, "voxel texture array unavailable (%s); drawing with the atlas", why);
	self->array_failed = TRUE;
	lrg_voxel_mesher_set_texture_array (self->mesher, FALSE);
	lrg_voxel_renderer_remesh_all (self);
}

/* ensure_array:
 * In texture-array mode, cuts the registry's atlas into a
 * GL_TEXTURE_2D_ARRAY: layer i is tile i (row-major, tiles-x across),
 * the last layer is white for untextured faces. Point filtered and
 * repeating, so a merged face of w blocks repeats its tile w times.
 * Reloaded when the atlas path changes. */
static void
ensure_array (LrgVoxelRenderer *self)
{
	LrgVoxelBlockRegistry *reg;
	const gchar *path;
	guint tx;
	guint ty;

	if (!self->texture_array || self->array_failed)
		return;
	reg = lrg_voxel_world_get_registry (self->world);
	path = lrg_voxel_block_registry_get_atlas (reg, &tx, &ty);
	if (g_strcmp0 (path, self->array_path) == 0 && (path == NULL || self->array_id != 0))
		return;
	if (self->array_id != 0 && vox_gl_resolve ())
		vox_gl.delete_textures (1, &self->array_id);
	self->array_id = 0;
	g_free (self->array_path);
	self->array_path = g_strdup (path);
	if (path == NULL)
		return;
	if (!vox_gl_resolve ())
	{
		array_fail (self, "no glTexImage3D");
		return;
	}
	{
		g_autoptr(GrlImage) image = grl_image_new_from_file (path);
		g_autofree guint8 *layers = NULL;
		Image   *img;
		guint8  *px;
		gint     max_layers = 0;
		gint     tw;
		gint     th;
		guint    n;
		guint    t;
		gint     row;

		if (image == NULL || !grl_image_is_valid (image))
		{
			array_fail (self, "atlas could not be loaded");
			return;
		}
		img = (Image *) grl_image_get_handle (image);
		ImageFormat (img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		tw = img->width / (gint) MAX (tx, 1u);
		th = img->height / (gint) MAX (ty, 1u);
		n = tx * ty + 1;
		vox_gl.get_integerv (VOX_GL_MAX_ARRAY_TEXTURE_LAYERS, &max_layers);
		if (tw <= 0 || th <= 0 || (gint) n > max_layers)
		{
			array_fail (self, "too many tiles for this GL");
			return;
		}

		/* tile t -> layer t, rows copied top-down as the image stores them */
		px = (guint8 *) img->data;
		layers = g_malloc ((gsize) tw * (gsize) th * 4 * n);
		for (t = 0; t + 1 < n; t++)
		{
			gint ox = (gint) (t % tx) * tw;
			gint oy = (gint) (t / tx) * th;

			for (row = 0; row < th; row++)
				memcpy (layers + ((gsize) t * (gsize) th + (gsize) row) * (gsize) tw * 4,
				        px + ((gsize) (oy + row) * (gsize) img->width + (gsize) ox) * 4,
				        (gsize) tw * 4);
		}
		memset (layers + (gsize) (n - 1) * (gsize) tw * (gsize) th * 4, 255, (gsize) tw * (gsize) th * 4);

		vox_gl.gen_textures (1, &self->array_id);
		vox_gl.active_texture (VOX_GL_TEXTURE0 + LRG_LIGHT_SET_ALBEDO_ARRAY_UNIT);
		vox_gl.bind_texture (VOX_GL_TEXTURE_2D_ARRAY, self->array_id);
		vox_gl.pixel_storei (VOX_GL_UNPACK_ALIGNMENT, 1);
		vox_gl.tex_image_3d (VOX_GL_TEXTURE_2D_ARRAY, 0, VOX_GL_RGBA8, tw, th, (gint) n, 0,
		                     VOX_GL_RGBA, VOX_GL_UNSIGNED_BYTE, layers);
		vox_gl.pixel_storei (VOX_GL_UNPACK_ALIGNMENT, 4);
		vox_gl.tex_parameteri (VOX_GL_TEXTURE_2D_ARRAY, VOX_GL_TEXTURE_MIN_FILTER, VOX_GL_NEAREST);
		vox_gl.tex_parameteri (VOX_GL_TEXTURE_2D_ARRAY, VOX_GL_TEXTURE_MAG_FILTER, VOX_GL_NEAREST);
		vox_gl.tex_parameteri (VOX_GL_TEXTURE_2D_ARRAY, VOX_GL_TEXTURE_WRAP_S, VOX_GL_REPEAT);
		vox_gl.tex_parameteri (VOX_GL_TEXTURE_2D_ARRAY, VOX_GL_TEXTURE_WRAP_T, VOX_GL_REPEAT);
		vox_gl.tex_parameteri (VOX_GL_TEXTURE_2D_ARRAY, VOX_GL_TEXTURE_MAX_LEVEL, 0);
		vox_gl.active_texture (VOX_GL_TEXTURE0);
		lrg_debug (LRG_LOG_DOMAIN_VOXEL, "voxel texture array: %u layers of %dx%d", n, tw, th);
	}
	if (!self->array_shader_ready)
	{
		self->array_shader = lrg_glsl_load_shader (array_vs, array_fs);
		self->array_shader_ready = self->array_shader.id != 0 &&
		                           self->array_shader.id != rlGetShaderIdDefault ();
		if (!self->array_shader_ready)
			array_fail (self, "array shader did not compile");
		else
		{
			gint unit = LRG_LIGHT_SET_ALBEDO_ARRAY_UNIT;

			/* never unit 0: texture0 (a sampler2D) lives there */
			SetShaderValue (self->array_shader, GetShaderLocation (self->array_shader, "albedoArray"),
			                &unit, SHADER_UNIFORM_INT);
		}
	}
}

/* set_cutoff:
 * Sets the shader's alphaCutoff uniform, when it has one (the light set's
 * shader and the built-in array shader do; raylib's default is skipped).
 * The location is looked up once per shader, so a custom shader without
 * the uniform costs raylib's one warning, not one a frame. */
static void
set_cutoff (LrgVoxelRenderer *self,
            Shader            shader,
            gfloat            cutoff)
{
	if (shader.id == 0 || shader.id == rlGetShaderIdDefault ())
		return;
	if (self->cutoff_shader != shader.id)
	{
		self->cutoff_loc = GetShaderLocation (shader, "alphaCutoff");
		self->cutoff_shader = shader.id;
	}
	if (self->cutoff_loc >= 0)
		SetShaderValue (shader, self->cutoff_loc, &cutoff, SHADER_UNIFORM_FLOAT);
}

/* array_active:
 * Whether this draw samples the texture array. */
static gboolean
array_active (LrgVoxelRenderer *self)
{
	return self->texture_array && !self->array_failed && self->array_id != 0;
}

/* array_begin:
 * Binds the array to its unit and points the shader at it; the light
 * set's shader also gets albedoArrayOn = 1 (its other draws keep 0). */
static void
array_begin (LrgVoxelRenderer *self,
             Shader            shader)
{
	gint unit = LRG_LIGHT_SET_ALBEDO_ARRAY_UNIT;
	gint on = 1;
	gint loc_sampler;
	gint loc_on;
	gint loc_time;
	gfloat t;

	loc_sampler = GetShaderLocation (shader, "albedoArray");
	loc_on = GetShaderLocation (shader, "albedoArrayOn");
	loc_time = GetShaderLocation (shader, "lrgScrollTime");
	if (loc_sampler < 0 && !self->array_warned)
	{
		lrg_warning (LRG_LOG_DOMAIN_VOXEL,
		             "voxel texture array: the shader has no 'albedoArray' sampler; tiles draw wrong");
		self->array_warned = TRUE;
	}
	rlDrawRenderBatchActive ();
	vox_gl.active_texture (VOX_GL_TEXTURE0 + LRG_LIGHT_SET_ALBEDO_ARRAY_UNIT);
	vox_gl.bind_texture (VOX_GL_TEXTURE_2D_ARRAY, self->array_id);
	vox_gl.active_texture (VOX_GL_TEXTURE0);
	if (loc_sampler >= 0)
		SetShaderValue (shader, loc_sampler, &unit, SHADER_UNIFORM_INT);
	if (loc_on >= 0)
		SetShaderValue (shader, loc_on, &on, SHADER_UNIFORM_INT);
	/* the scroll clock wraps every 256 s: scrolls are sixteenths of a tile
	 * per second, so every surface is where it started (no seam) */
	t = (gfloat) fmod (isnan (self->animation_time) ? GetTime () : self->animation_time, 256.0);
	if (loc_time >= 0)
		SetShaderValue (shader, loc_time, &t, SHADER_UNIFORM_FLOAT);
}

/* array_end:
 * Turns albedoArrayOn back off so the shader's other draws sample
 * texture0 again. */
static void
array_end (LrgVoxelRenderer *self,
           Shader            shader)
{
	gint off = 0;
	gint loc_on;

	(void) self;
	loc_on = GetShaderLocation (shader, "albedoArrayOn");
	rlDrawRenderBatchActive ();
	if (loc_on >= 0)
		SetShaderValue (shader, loc_on, &off, SHADER_UNIFORM_INT);
}

/* surface_begin:
 * Turns on what LRG_VOXEL_SURFACE_GLSL adds, for this draw: the glow of
 * blocks that emit light and, when @wet, the rain on the others.  Returns
 * whether it did, for surface_end().  A shader without the uniforms (one of
 * the game's own, the unlit ones) is left alone, and so is every shader
 * while there is nothing to show. */
static gboolean
surface_begin (LrgVoxelRenderer *self,
               Shader            shader,
               gboolean          wet)
{
	static const gchar *const names[SURFACE_N_LOCS] = {
		"lrgVoxOn", "lrgVoxMap", "lrgVoxState", "lrgVoxPlace", "lrgVoxSize", "lrgVoxZenith", "lrgVoxHorizon"
	};
	LrgVoxelWetnessView view;
	const gint *loc = self->surface_locs;
	gfloat      state[4];
	gint        on = 0;
	guint       i;

	memset (&view, 0, sizeof (view));
	/* the marks and the layers are in texture-array meshes only */
	if (shader.id == 0 || !array_active (self))
		return FALSE;
	wet = wet && self->wetness != NULL && lrg_light_set_has_all_units_private () &&
	      _lrg_voxel_wetness_get_view (self->wetness, &view);
	if (!wet && self->glow <= 0.0f)
		return FALSE;
	if (self->surface_shader != shader.id)
	{
		for (i = 0; i < SURFACE_N_LOCS; i++)
			self->surface_locs[i] = rlGetLocationUniform (shader.id, names[i]);
		self->surface_shader = shader.id;
	}
	if (loc[SURFACE_ON] < 0)
		return FALSE;

	rlDrawRenderBatchActive ();
	if (self->glow > 0.0f)
		on |= LRG_VOXEL_SURFACE_GLOW;
	state[0] = self->glow;
	state[1] = view.wetness;
	state[2] = view.puddles;
	state[3] = view.rain;
	SetShaderValue (shader, loc[SURFACE_STATE], state, SHADER_UNIFORM_VEC4);
	if (wet)
	{
		gdouble per = 1.0 / (gdouble) lrg_voxel_world_get_voxel_size (self->world);
		gfloat  place[4];
		gfloat  size[4];
		gint    unit = LRG_VOXEL_SURFACE_UNIT;

		on |= (gint) view.on;
		/* the voxel at the render origin; x and z folded where the map and
		 * the noise repeat, so they keep their fractions far out */
		place[0] = (gfloat) (self->origin[0] * per - 1024.0 * floor (self->origin[0] * per / 1024.0));
		place[1] = (gfloat) (self->origin[1] * per);
		place[2] = (gfloat) (self->origin[2] * per - 1024.0 * floor (self->origin[2] * per / 1024.0));
		place[3] = (gfloat) per;
		size[0] = view.side;
		size[1] = view.reach;
		size[2] = view.seconds;
		size[3] = 0.9f;
		SetShaderValue (shader, loc[SURFACE_PLACE], place, SHADER_UNIFORM_VEC4);
		SetShaderValue (shader, loc[SURFACE_SIZE], size, SHADER_UNIFORM_VEC4);
		SetShaderValue (shader, loc[SURFACE_ZENITH], view.zenith, SHADER_UNIFORM_VEC3);
		SetShaderValue (shader, loc[SURFACE_HORIZON], view.horizon, SHADER_UNIFORM_VEC3);
		SetShaderValue (shader, loc[SURFACE_MAP], &unit, SHADER_UNIFORM_INT);
		rlActiveTextureSlot (LRG_VOXEL_SURFACE_UNIT);
		rlEnableTexture (view.texture);
		rlActiveTextureSlot (0);
	}
	SetShaderValue (shader, loc[SURFACE_ON], &on, SHADER_UNIFORM_INT);
	return TRUE;
}

/* surface_end:
 * Nothing else drawn with @shader shines or gets wet. */
static void
surface_end (LrgVoxelRenderer *self,
             Shader            shader)
{
	gint off = 0;

	rlDrawRenderBatchActive ();
	SetShaderValue (shader, self->surface_locs[SURFACE_ON], &off, SHADER_UNIFORM_INT);
	rlActiveTextureSlot (LRG_VOXEL_SURFACE_UNIT);
	rlDisableTexture ();
	rlActiveTextureSlot (0);
}

/* upload_parts:
 * GPU parts of one CPU mesh. */
static GPtrArray *
upload_parts (LrgVoxelMeshData *data)
{
	g_autoptr(GPtrArray) parts = NULL;
	GPtrArray *gpu;
	guint i;

	gpu = g_ptr_array_new_with_free_func (g_object_unref);
	if (data == NULL)
		return gpu;
	parts = lrg_voxel_mesh_data_split (data, LRG_VOXEL_MESH_MAX_PART_VERTICES);
	for (i = 0; i < parts->len; i++)
	{
		GrlMesh *mesh = lrg_voxel_mesh_data_create_grl_mesh (g_ptr_array_index (parts, i));

		if (mesh != NULL)
			g_ptr_array_add (gpu, mesh);
	}
	return gpu;
}

/* ensure_uploaded:
 * Creates a chunk's GPU parts after a change. */
static void
ensure_uploaded (ChunkEntry *e)
{
	if (!e->gpu_stale && e->gpu_opaque != NULL)
		return;
	entry_release_gpu (e);
	e->gpu_opaque = upload_parts (e->opaque);
	e->gpu_transparent = upload_parts (e->transparent);
	e->gpu_stale = FALSE;
}

/* ==========================================================================
 * Culling
 * ========================================================================== */

typedef struct
{
	Matrix  mv;
	Matrix  p;
	gfloat  eye[3];
} View;

/* xform:
 * raylib column-vector transform: out = m * in. */
static void
xform (const Matrix *m,
       const gfloat *in,
       gfloat       *out)
{
	out[0] = m->m0 * in[0] + m->m4 * in[1] + m->m8 * in[2] + m->m12 * in[3];
	out[1] = m->m1 * in[0] + m->m5 * in[1] + m->m9 * in[2] + m->m13 * in[3];
	out[2] = m->m2 * in[0] + m->m6 * in[1] + m->m10 * in[2] + m->m14 * in[3];
	out[3] = m->m3 * in[0] + m->m7 * in[1] + m->m11 * in[2] + m->m15 * in[3];
}

/* current_view:
 * The active 3D mode's matrices and the eye recovered from the view. */
static void
current_view (View *v)
{
	const Matrix *m = &v->mv;

	v->mv = rlGetMatrixModelview ();
	v->p = rlGetMatrixProjection ();
	/* eye = -R^T t for a rigid view matrix [R t] */
	v->eye[0] = -(m->m0 * m->m12 + m->m1 * m->m13 + m->m2 * m->m14);
	v->eye[1] = -(m->m4 * m->m12 + m->m5 * m->m13 + m->m6 * m->m14);
	v->eye[2] = -(m->m8 * m->m12 + m->m9 * m->m13 + m->m10 * m->m14);
}

/* entry_render_box:
 * A chunk's box in render space (world minus the render origin). The
 * subtraction is done in double so a far chunk's box is exact before it
 * becomes the small float the view matrix works with. */
static void
entry_render_box (LrgVoxelRenderer *self,
                  const ChunkEntry *e,
                  gfloat           *lo,
                  gfloat           *hi)
{
	guint a;

	for (a = 0; a < 3; a++)
	{
		lo[a] = (gfloat) (e->lo[a] - self->origin[a]);
		hi[a] = (gfloat) (e->hi[a] - self->origin[a]);
	}
}

/* box_visible:
 * Whether a chunk's box survives the frustum and distance tests. The
 * view (and the eye) are in render space, so the box is shifted by the
 * render origin first. */
static gboolean
box_visible (LrgVoxelRenderer *self,
             const View       *v,
             const ChunkEntry *e)
{
	guint  outside[6] = { 0, 0, 0, 0, 0, 0 };
	guint  k;
	gfloat lo[3];
	gfloat hi[3];

	entry_render_box (self, e, lo, hi);
	if (self->view_distance > 0.0f)
	{
		gfloat d2 = 0.0f;
		guint  a;

		for (a = 0; a < 3; a++)
		{
			gfloat q = CLAMP (v->eye[a], lo[a], hi[a]) - v->eye[a];

			d2 += q * q;
		}
		if (d2 > self->view_distance * self->view_distance)
			return FALSE;
	}

	/* the box is culled when all eight corners are outside one clip plane */
	for (k = 0; k < 8; k++)
	{
		gfloat w[4];
		gfloat ve[4];
		gfloat c[4];

		w[0] = (k & 1) ? hi[0] : lo[0];
		w[1] = (k & 2) ? hi[1] : lo[1];
		w[2] = (k & 4) ? hi[2] : lo[2];
		w[3] = 1.0f;
		xform (&v->mv, w, ve);
		xform (&v->p, ve, c);
		if (c[0] < -c[3]) outside[0]++;
		if (c[0] > c[3]) outside[1]++;
		if (c[1] < -c[3]) outside[2]++;
		if (c[1] > c[3]) outside[3]++;
		if (c[2] < -c[3]) outside[4]++;
		if (c[2] > c[3]) outside[5]++;
	}
	for (k = 0; k < 6; k++)
		if (outside[k] == 8)
			return FALSE;
	return TRUE;
}

/* chunk_offset:
 * The translation that places chunk (cx, cy, cz) in render space: its
 * corner in world units minus the render origin. Everything is double
 * until the final cast, so the float is the correctly rounded small
 * difference rather than the difference of two rounded large numbers.
 * With the origin at 0 this is bit-identical to the old float product
 * (gfloat) (c * CHUNK_SIZE) * s wherever that integer was exact in a
 * float: the double product of two 24-bit mantissas is exact and rounds
 * once, to the same float. */
static void
chunk_offset (LrgVoxelRenderer *self,
              const gint       *c,
              gfloat           *out)
{
	gdouble s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	guint   a;

	for (a = 0; a < 3; a++)
		out[a] = (gfloat) ((gdouble) c[a] * (gdouble) LRG_VOXEL_CHUNK_SIZE * s - self->origin[a]);
}

/* chunk_matrix:
 * Scale by the voxel size, translate to the chunk's corner in render
 * space. */
static Matrix
chunk_matrix (LrgVoxelRenderer *self,
              const ChunkEntry *e)
{
	gfloat s = lrg_voxel_world_get_voxel_size (self->world);
	gfloat t[3];
	Matrix m;

	chunk_offset (self, e->c, t);
	memset (&m, 0, sizeof (m));
	m.m0 = s;
	m.m5 = s;
	m.m10 = s;
	m.m15 = 1.0f;
	m.m12 = t[0];
	m.m13 = t[1];
	m.m14 = t[2];
	return m;
}

/* bind_material:
 * Points the material at @shader (or the default) and the atlas. */
static void
bind_material (LrgVoxelRenderer *self,
               GrlShader        *shader)
{
	if (shader != NULL)
		self->material.shader = *(Shader *) grl_shader_get_handle (shader);
	else if (array_active (self))
		self->material.shader = self->array_shader;
	else
		self->material.shader = self->default_shader;
	/* array meshes carry tile-unit UVs: texture0 must read white */
	if (self->atlas != NULL && !array_active (self))
		self->material.maps[MATERIAL_MAP_ALBEDO].texture = *(Texture2D *) grl_texture_get_handle (self->atlas);
	else
	{
		Texture2D white;

		white.id = rlGetTextureIdDefault ();
		white.width = 1;
		white.height = 1;
		white.mipmaps = 1;
		white.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		self->material.maps[MATERIAL_MAP_ALBEDO].texture = white;
	}
}

/* draw_parts:
 * Draws every GPU part of a list with the chunk's matrix. */
static void
draw_parts (LrgVoxelRenderer *self,
            const ChunkEntry *e,
            GPtrArray        *parts)
{
	Matrix m;
	guint  i;

	if (parts == NULL || parts->len == 0)
		return;
	m = chunk_matrix (self, e);
	for (i = 0; i < parts->len; i++)
	{
		Mesh *mesh = (Mesh *) grl_mesh_get_handle (g_ptr_array_index (parts, i));

		DrawMesh (*mesh, self->material, m);
		self->drawn_triangles += (guint64) mesh->triangleCount;
	}
	self->stats.drawn++;
}

/* collect_visible:
 * The visible entries with meshes of the wanted kind. */
/* chunk_box_visible:
 * The frustum and distance tests for any chunk (loaded or not). */
static gboolean
chunk_box_visible (LrgVoxelRenderer *self,
                   const View       *v,
                   const gint       *c)
{
	ChunkEntry box;
	gdouble    s = (gdouble) lrg_voxel_world_get_voxel_size (self->world) * LRG_VOXEL_CHUNK_SIZE;
	guint      a;

	memset (&box, 0, sizeof (box));
	for (a = 0; a < 3; a++)
	{
		box.lo[a] = (gdouble) c[a] * s;
		box.hi[a] = box.lo[a] + s;
	}
	return box_visible (self, v, &box);
}

typedef struct
{
	gint  c[3];
	gint  from;    /* the face it was entered through, -1 at the start */
	guint dirs;    /* directions travelled so far (never back towards the eye) */
} VisNode;

/* compute_visible:
 * The chunks the eye can see through open cells: a breadth-first walk from
 * the eye's chunk that leaves a chunk through face d only when the face it
 * came in by connects to d inside it, never turns back towards the eye
 * (the directions travelled), and stays in the frustum and view distance.
 * Chunks not meshed yet (unknown connectivity) and unloaded ones are open.
 * Stores the set in self->visible (NULL when culling is off). */
static void
compute_visible (LrgVoxelRenderer *self,
                 const View       *v)
{
	g_autoptr(GArray) queue = NULL;
	gdouble s;
	gint    start[3];
	gint    reach;
	guint   head = 0;
	guint   a;
	VisNode n;

	g_clear_pointer (&self->visible, g_hash_table_unref);
	if (!self->occlusion)
		return;
	self->visible = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world) * LRG_VOXEL_CHUNK_SIZE;
	for (a = 0; a < 3; a++)
		start[a] = (gint) floor (((gdouble) v->eye[a] + self->origin[a]) / s);
	/* the walk never goes further than the view distance (16 chunks without one) */
	reach = (self->view_distance > 0.0f) ? (gint) ceil ((gdouble) self->view_distance / s) + 1 : 16;
	queue = g_array_new (FALSE, FALSE, sizeof (VisNode));
	memcpy (n.c, start, sizeof (start));
	n.from = -1;
	n.dirs = 0;
	g_array_append_val (queue, n);
	{
		gint64 *k = g_new (gint64, 1);

		*k = lrg_voxel_chunk_key (start[0], start[1], start[2]);
		g_hash_table_add (self->visible, k);
	}
	while (head < queue->len)
	{
		VisNode  cur = g_array_index (queue, VisNode, head++);
		gint64   key = lrg_voxel_chunk_key (cur.c[0], cur.c[1], cur.c[2]);
		guint64 *cp = g_hash_table_lookup (self->conn, &key);
		guint64  conn = (cp != NULL) ? *cp : CONN_ALL;
		guint    d;

		for (d = 0; d < 6; d++)
		{
			VisNode next;
			gint64  nkey;

			/* never back towards the eye */
			if (cur.dirs & (1u << (d ^ 1)))
				continue;
			/* through the chunk: the entry face must see the exit face */
			if (cur.from >= 0 && !(conn & (G_GUINT64_CONSTANT (1) << (cur.from * 6 + (gint) d))))
				continue;
			for (a = 0; a < 3; a++)
				next.c[a] = cur.c[a] + face_dir[d][a];
			if (!lrg_voxel_chunk_coord_is_valid (next.c[0], next.c[1], next.c[2]) ||
			    ABS (next.c[0] - start[0]) > reach || ABS (next.c[1] - start[1]) > reach ||
			    ABS (next.c[2] - start[2]) > reach)
				continue;
			nkey = lrg_voxel_chunk_key (next.c[0], next.c[1], next.c[2]);
			if (g_hash_table_contains (self->visible, &nkey) || !chunk_box_visible (self, v, next.c))
				continue;
			next.from = (gint) (d ^ 1);
			next.dirs = cur.dirs | (1u << d);
			{
				gint64 *k = g_new (gint64, 1);

				*k = nkey;
				g_hash_table_add (self->visible, k);
			}
			g_array_append_val (queue, next);
		}
	}
}

static GPtrArray *
collect_visible (LrgVoxelRenderer *self,
                 const View       *v,
                 gboolean          transparent)
{
	GPtrArray     *list;
	GHashTableIter iter;
	gpointer       value;

	list = g_ptr_array_new ();
	g_hash_table_iter_init (&iter, self->chunks);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		ChunkEntry *e = value;

		if ((transparent ? e->transparent : e->opaque) == NULL)
			continue;
		if (self->visible != NULL)
		{
			gint64 key = lrg_voxel_chunk_key (e->c[0], e->c[1], e->c[2]);

			if (!g_hash_table_contains (self->visible, &key))
			{
				self->stats.culled++;
				continue;
			}
		}
		if (!box_visible (self, v, e))
		{
			self->stats.culled++;
			continue;
		}
		g_ptr_array_add (list, e);
	}
	return list;
}

/* compare_depth_far_first:
 * Back-to-front order for blending; equal depths by coordinate. */
static gint
compare_depth_far_first (gconstpointer a,
                         gconstpointer b)
{
	const ChunkEntry *ea = *(ChunkEntry * const *) a;
	const ChunkEntry *eb = *(ChunkEntry * const *) b;

	if (ea->sort_depth != eb->sort_depth)
		return (ea->sort_depth > eb->sort_depth) ? -1 : 1;
	return memcmp (ea->c, eb->c, sizeof (ea->c));
}

/* compare_coord:
 * Stable coordinate order for the opaque pass. */
static gint
compare_coord (gconstpointer a,
               gconstpointer b)
{
	const ChunkEntry *ea = *(ChunkEntry * const *) a;
	const ChunkEntry *eb = *(ChunkEntry * const *) b;
	guint k;

	for (k = 3; k > 0; k--)
		if (ea->c[k - 1] != eb->c[k - 1])
			return (ea->c[k - 1] < eb->c[k - 1]) ? -1 : 1;
	return 0;
}

/* ==========================================================================
 * LrgPrewarmable
 * ========================================================================== */

static gboolean
renderer_prewarm (LrgPrewarmable *prewarmable)
{
	LrgVoxelRenderer *self = LRG_VOXEL_RENDERER (prewarmable);
	GHashTableIter    iter;
	gpointer          value;

	/* the material, the atlas and every pending upload, nothing drawn */
	if (!ensure_material (self))
		return FALSE;
	ensure_atlas (self);
	ensure_array (self);
	g_hash_table_iter_init (&iter, self->chunks);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		ensure_uploaded (value);
	return TRUE;
}

static void
lrg_voxel_renderer_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = renderer_prewarm;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_renderer_dispose (GObject *object)
{
	LrgVoxelRenderer *self = LRG_VOXEL_RENDERER (object);

	if (self->world != NULL && self->unloaded_id != 0)
		g_signal_handler_disconnect (self->world, self->unloaded_id);
	self->unloaded_id = 0;
	stop_workers (self);
	lrg_voxel_renderer_release_gpu (self);
	g_clear_object (&self->world);
	g_clear_object (&self->mesher);
	g_clear_object (&self->worker_mesher);
	g_clear_object (&self->shader);
	g_clear_object (&self->wetness);

	G_OBJECT_CLASS (lrg_voxel_renderer_parent_class)->dispose (object);
}

static void
lrg_voxel_renderer_finalize (GObject *object)
{
	LrgVoxelRenderer *self = LRG_VOXEL_RENDERER (object);

	g_clear_pointer (&self->chunks, g_hash_table_unref);
	g_clear_pointer (&self->pending, g_hash_table_unref);
	g_clear_pointer (&self->inflight, g_hash_table_unref);
	g_clear_pointer (&self->conn, g_hash_table_unref);
	g_clear_pointer (&self->sky, g_hash_table_unref);
	g_clear_pointer (&self->visible, g_hash_table_unref);
	g_clear_pointer (&self->results, g_async_queue_unref);
	g_free (self->atlas_path);
	g_free (self->array_path);

	G_OBJECT_CLASS (lrg_voxel_renderer_parent_class)->finalize (object);
}

static void
lrg_voxel_renderer_class_init (LrgVoxelRendererClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_voxel_renderer_dispose;
	object_class->finalize = lrg_voxel_renderer_finalize;
}

static void
lrg_voxel_renderer_init (LrgVoxelRenderer *self)
{
	self->animation_time = NAN;
	self->alpha_cutoff = 0.5f;
	self->cutoff_loc = -1;
	self->chunks = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, entry_free);
	self->pending = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->inflight = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->conn = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	self->sky = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->results = g_async_queue_new ();
	self->auto_mesh = TRUE;
	self->budget = 8;
	/* GPU work (material, atlas, uploads) can run in the loading screen */
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelRenderer *
lrg_voxel_renderer_new (LrgVoxelWorld *world)
{
	LrgVoxelRenderer *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_RENDERER, NULL);
	self->world = g_object_ref (world);
	self->mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (world));
	self->registry_revision = lrg_voxel_block_registry_get_revision (lrg_voxel_world_get_registry (world));
	self->unloaded_id = g_signal_connect (world, "chunk-unloaded", G_CALLBACK (on_chunk_unloaded), self);
	return self;
}

LrgVoxelWorld *
lrg_voxel_renderer_get_world (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), NULL);

	return self->world;
}

LrgVoxelMesher *
lrg_voxel_renderer_get_mesher (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), NULL);

	return self->mesher;
}

void
lrg_voxel_renderer_set_auto_mesh (LrgVoxelRenderer *self,
                                  gboolean          auto_mesh)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->auto_mesh = auto_mesh ? TRUE : FALSE;
}

gboolean
lrg_voxel_renderer_get_auto_mesh (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	return self->auto_mesh;
}

void
lrg_voxel_renderer_set_mesh_budget (LrgVoxelRenderer *self,
                                    guint             chunks)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->budget = MAX (chunks, 1u);
}

guint
lrg_voxel_renderer_get_mesh_budget (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	return self->budget;
}

void
lrg_voxel_renderer_set_view_distance (LrgVoxelRenderer *self,
                                      gfloat            distance)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->view_distance = (isfinite (distance) && distance > 0.0f) ? distance : 0.0f;
}

gfloat
lrg_voxel_renderer_get_view_distance (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0.0f);

	return self->view_distance;
}

void
lrg_voxel_renderer_set_origin (LrgVoxelRenderer *self,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));

	/* nothing cached depends on it: matrices and render-space boxes are
	 * derived from it on every draw */
	self->origin[0] = x;
	self->origin[1] = y;
	self->origin[2] = z;
}

void
lrg_voxel_renderer_get_origin (LrgVoxelRenderer *self,
                               gdouble          *out_x,
                               gdouble          *out_y,
                               gdouble          *out_z)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (out_x != NULL)
		*out_x = self->origin[0];
	if (out_y != NULL)
		*out_y = self->origin[1];
	if (out_z != NULL)
		*out_z = self->origin[2];
}

void
lrg_voxel_renderer_get_chunk_offset (LrgVoxelRenderer *self,
                                     gint              cx,
                                     gint              cy,
                                     gint              cz,
                                     gfloat           *out_offset)
{
	gint c[3];

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (out_offset != NULL);

	c[0] = cx;
	c[1] = cy;
	c[2] = cz;
	chunk_offset (self, c, out_offset);
}

void
lrg_voxel_renderer_set_shader (LrgVoxelRenderer *self,
                               GrlShader        *shader)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	g_set_object (&self->shader, shader);
}

void
lrg_voxel_renderer_set_alpha_cutoff (LrgVoxelRenderer *self,
                                     gfloat            cutoff)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->alpha_cutoff = isfinite (cutoff) ? CLAMP (cutoff, 0.0f, 1.0f) : 0.5f;
}

gfloat
lrg_voxel_renderer_get_alpha_cutoff (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0.0f);

	return self->alpha_cutoff;
}

void
lrg_voxel_renderer_set_animation_time (LrgVoxelRenderer *self,
                                       gdouble           seconds)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->animation_time = isfinite (seconds) ? seconds : NAN;
}

gdouble
lrg_voxel_renderer_get_animation_time (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0.0);

	return isnan (self->animation_time) ? GetTime () : self->animation_time;
}

/* collect_mesh_emitters:
 * Appends the emitters of @mesh (chunk-local, chunk @c) within @r2 (squared
 * voxels) of @p to @out, in voxel space. */
static void
collect_mesh_emitters (LrgVoxelMeshData *mesh,
                       const gint       *c,
                       const gdouble    *p,
                       gdouble           r2,
                       GArray           *out)
{
	const LrgVoxelFluidEmitter *list;
	guint n = 0;
	guint i;

	if (mesh == NULL)
		return;
	list = lrg_voxel_mesh_data_get_fluid_emitters (mesh, &n);
	for (i = 0; i < n; i++)
	{
		LrgVoxelFluidEmitter em = list[i];
		gdouble dx;
		gdouble dy;
		gdouble dz;

		em.x += (gdouble) c[0] * (gdouble) LRG_VOXEL_CHUNK_SIZE;
		em.y += (gdouble) c[1] * (gdouble) LRG_VOXEL_CHUNK_SIZE;
		em.z += (gdouble) c[2] * (gdouble) LRG_VOXEL_CHUNK_SIZE;
		dx = em.x - p[0];
		dy = em.y - p[1];
		dz = em.z - p[2];
		if (dx * dx + dy * dy + dz * dz <= r2)
			g_array_append_val (out, em);
	}
}

GArray *
lrg_voxel_renderer_collect_fluid_emitters (LrgVoxelRenderer *self,
                                           gdouble           x,
                                           gdouble           y,
                                           gdouble           z,
                                           gdouble           radius)
{
	GArray        *out;
	GHashTableIter it;
	gpointer       value;
	gdouble        p[3];
	gdouble        r2;
	gdouble        reach;

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidEmitter));
	if (!isfinite (x) || !isfinite (y) || !isfinite (z) || !isfinite (radius) || radius <= 0.0)
		return out;
	p[0] = x;
	p[1] = y;
	p[2] = z;
	r2 = radius * radius;
	/* a chunk can hold an emitter within radius only if its centre is
	 * within radius plus half its diagonal */
	reach = radius + (gdouble) LRG_VOXEL_CHUNK_SIZE * 0.8660254 + 1.0;
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		ChunkEntry *e = value;
		gdouble     d2 = 0.0;
		guint       a;

		if (e->lod != 0)
			continue;
		for (a = 0; a < 3; a++)
		{
			gdouble mid = ((gdouble) e->c[a] + 0.5) * (gdouble) LRG_VOXEL_CHUNK_SIZE - p[a];

			d2 += mid * mid;
		}
		if (d2 > reach * reach)
			continue;
		collect_mesh_emitters (e->opaque, e->c, p, r2, out);
		collect_mesh_emitters (e->transparent, e->c, p, r2, out);
	}
	return out;
}

void
lrg_voxel_renderer_set_texture_array (LrgVoxelRenderer *self,
                                      gboolean          texture_array)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	texture_array = texture_array ? TRUE : FALSE;
	if (texture_array == self->texture_array)
		return;
	self->texture_array = texture_array;
	self->array_failed = FALSE;
	self->array_warned = FALSE;
	if (!texture_array)
		release_array (self);
	/* the meshes change shape (UV units, layers, merging): mesh again */
	lrg_voxel_mesher_set_texture_array (self->mesher, texture_array);
	lrg_voxel_renderer_remesh_all (self);
}

void
lrg_voxel_renderer_set_glow (LrgVoxelRenderer *self,
                             gfloat            glow)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	self->glow = isfinite (glow) ? CLAMP (glow, 0.0f, 64.0f) : 0.0f;
	/* the marks are in the meshes: mesh again when they come, not to be rid
	 * of them (without a glow the shaders pass over them) */
	if (self->glow <= 0.0f || lrg_voxel_mesher_get_glow (self->mesher))
		return;
	lrg_voxel_mesher_set_glow (self->mesher, TRUE);
	if (self->texture_array)
		lrg_voxel_renderer_remesh_all (self);
}

gfloat
lrg_voxel_renderer_get_glow (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0.0f);

	return self->glow;
}

void
lrg_voxel_renderer_set_wetness (LrgVoxelRenderer *self,
                                LrgVoxelWetness  *wetness)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (wetness == NULL || LRG_IS_VOXEL_WETNESS (wetness));

	g_set_object (&self->wetness, wetness);
}

LrgVoxelWetness *
lrg_voxel_renderer_get_wetness (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), NULL);

	return self->wetness;
}

gboolean
lrg_voxel_renderer_get_texture_array (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	return self->texture_array && !self->array_failed;
}

GrlShader *
lrg_voxel_renderer_get_shader (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), NULL);

	return self->shader;
}

void
lrg_voxel_renderer_remesh_all (LrgVoxelRenderer *self)
{
	g_autoptr(GArray) coords = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	coords = lrg_voxel_world_get_chunk_coords (self->world);
	for (i = 0; i + 2 < coords->len; i += 3)
		queue (self, lrg_voxel_chunk_key (g_array_index (coords, gint, i),
		                                  g_array_index (coords, gint, i + 1),
		                                  g_array_index (coords, gint, i + 2)));
}

typedef struct
{
	gint64  key;
	gdouble dist;
} Candidate;

static gint
compare_candidate (gconstpointer a,
                   gconstpointer b)
{
	const Candidate *ca = a;
	const Candidate *cb = b;

	if (ca->dist != cb->dist)
		return (ca->dist < cb->dist) ? -1 : 1;
	return (ca->key < cb->key) ? -1 : (ca->key > cb->key) ? 1 : 0;
}

guint
lrg_voxel_renderer_update (LrgVoxelRenderer *self,
                           gfloat            eye_x,
                           gfloat            eye_y,
                           gfloat            eye_z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	return lrg_voxel_renderer_update_d (self, (gdouble) eye_x, (gdouble) eye_y, (gdouble) eye_z);
}

/* update_async:
 * Applies finished meshes (up to the budget: each costs a GPU upload at
 * the next draw), then hands the nearest pending chunks to the pool, at
 * most two per worker in flight. A chunk edited again while its mesh is
 * on its way is dispatched again with a newer generation; the older
 * result is dropped when it lands. Returns the meshes applied. */
static guint
update_async (LrgVoxelRenderer *self,
              GArray           *candidates)
{
	g_autoptr(GHashTable) copies = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_object_unref);
	MeshJob *job;
	guint    applied = 0;
	guint    cap = self->workers * 2;
	guint    i;

	while (applied < self->budget && (job = g_async_queue_try_pop (self->results)) != NULL)
	{
		gpointer gen = g_hash_table_lookup (self->inflight, &job->key);

		if (gen != NULL && GPOINTER_TO_UINT (gen) == job->generation &&
		    lrg_voxel_world_has_chunk (self->world, job->c[0], job->c[1], job->c[2]))
		{
			g_hash_table_remove (self->inflight, &job->key);
			store_mesh (self, job->c[0], job->c[1], job->c[2], job->opaque, job->transparent, job->lod);
			store_conn (self, job->key, job->conn);
			store_sky (self, job->key, job->sky);
			applied++;
		}
		mesh_job_free (job);
	}

	if (candidates->len > 0)
		ensure_worker_mesher (self);
	for (i = 0; i < candidates->len && g_hash_table_size (self->inflight) < cap; i++)
	{
		gint64 key = g_array_index (candidates, Candidate, i).key;
		gint64 *k;

		g_hash_table_remove (self->pending, &key);
		job = g_new0 (MeshJob, 1);
		job->key = key;
		lrg_voxel_chunk_key_unpack (key, &job->c[0], &job->c[1], &job->c[2]);
		if (!lrg_voxel_world_has_chunk (self->world, job->c[0], job->c[1], job->c[2]))
		{
			g_hash_table_remove (self->chunks, &key);
			g_free (job);
			continue;
		}
		/* generation 0 is "none" in the table: skip it on wrap-around */
		if (++self->generation == 0)
			self->generation = 1;
		job->generation = self->generation;
		job->lod = lod_for (self, job->c);
		job->snapshot = make_snapshot (self, job->c, job->lod > 0, copies);
		job->mesher = g_object_ref (self->worker_mesher);
		job->results = g_async_queue_ref (self->results);
		k = g_new (gint64, 1);
		*k = key;
		g_hash_table_replace (self->inflight, k, GUINT_TO_POINTER (job->generation));
		g_thread_pool_push (self->pool, job, NULL);
	}
	self->stats.meshed_last_update = applied;
	return applied;
}

guint
lrg_voxel_renderer_update_d (LrgVoxelRenderer *self,
                             gdouble           eye_x,
                             gdouble           eye_y,
                             gdouble           eye_z)
{
	g_autoptr(GArray) candidates = NULL;
	LrgVoxelBlockRegistry *reg;
	GHashTableIter iter;
	gpointer       k;
	gdouble        s;
	guint          meshed = 0;
	guint          i;

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	/* registry swapped or edited: everything looks different */
	reg = lrg_voxel_world_get_registry (self->world);
	if (lrg_voxel_mesher_get_registry (self->mesher) != reg ||
	    lrg_voxel_block_registry_get_revision (reg) != self->registry_revision)
	{
		lrg_voxel_mesher_set_registry (self->mesher, reg);
		self->registry_revision = lrg_voxel_block_registry_get_revision (reg);
		if (self->auto_mesh)
			lrg_voxel_renderer_remesh_all (self);
	}

	if (self->auto_mesh)
	{
		g_autoptr(GArray) dirty = lrg_voxel_world_take_dirty_chunks (self->world);

		for (i = 0; i + 2 < dirty->len; i += 3)
			queue (self, lrg_voxel_chunk_key (g_array_index (dirty, gint, i),
			                                  g_array_index (dirty, gint, i + 1),
			                                  g_array_index (dirty, gint, i + 2)));
	}

	update_lod_eye (self, eye_x, eye_y, eye_z);

	/* nearest pending chunks first, up to the budget */
	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	candidates = g_array_new (FALSE, FALSE, sizeof (Candidate));
	g_hash_table_iter_init (&iter, self->pending);
	while (g_hash_table_iter_next (&iter, &k, NULL))
	{
		Candidate cand;
		gint c[3];
		gdouble d[3];
		guint a;

		cand.key = *(gint64 *) k;
		lrg_voxel_chunk_key_unpack (cand.key, &c[0], &c[1], &c[2]);
		cand.dist = 0.0;
		for (a = 0; a < 3; a++)
		{
			gdouble centre = ((gdouble) c[a] + 0.5) * LRG_VOXEL_CHUNK_SIZE * s;

			d[a] = centre - ((a == 0) ? eye_x : (a == 1) ? eye_y : eye_z);
			cand.dist += d[a] * d[a];
		}
		g_array_append_val (candidates, cand);
	}
	g_array_sort (candidates, compare_candidate);
	if (self->workers > 0)
		return update_async (self, candidates);
	for (i = 0; i < candidates->len && meshed < self->budget; i++)
	{
		gint64 key = g_array_index (candidates, Candidate, i).key;
		gint   c[3];

		g_hash_table_remove (self->pending, &key);
		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		if (!lrg_voxel_world_has_chunk (self->world, c[0], c[1], c[2]))
		{
			g_hash_table_remove (self->chunks, &key);
			continue;
		}
		{
			g_autoptr(LrgVoxelMeshData) opaque = lrg_voxel_mesh_data_new ();
			g_autoptr(LrgVoxelMeshData) transparent = lrg_voxel_mesh_data_new ();

			guint lod = lod_for (self, c);

			if (lod > 0)
				mesh_lod (self->mesher, self->world, c, lod, opaque, transparent);
			else
				lrg_voxel_mesher_mesh_chunk (self->mesher, self->world, c[0], c[1], c[2], opaque, transparent);
			store_mesh (self, c[0], c[1], c[2], opaque, transparent, lod);
			store_sky (self, key, sky_state (lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2])));
			if (self->occlusion)
			{
				guint n;
				const LrgVoxelBlockEntry *blocks = lrg_voxel_block_registry_peek_entries (reg, &n);

				store_conn (self, key, connectivity (lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2]),
				                                     blocks, n));
			}
		}
		meshed++;
	}
	self->stats.meshed_last_update = meshed;
	return meshed;
}

void
lrg_voxel_renderer_set_mesh_workers (LrgVoxelRenderer *self,
                                     guint             workers)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	workers = MIN (workers, 64u);
	if (workers == self->workers)
		return;
	stop_workers (self);
	self->workers = workers;
	if (workers > 0)
		self->pool = g_thread_pool_new (mesh_worker, NULL, (gint) workers, FALSE, NULL);
}

guint
lrg_voxel_renderer_get_mesh_workers (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	return self->workers;
}

void
lrg_voxel_renderer_set_occlusion_culling (LrgVoxelRenderer *self,
                                          gboolean          culling)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	culling = culling ? TRUE : FALSE;
	if (culling == self->occlusion)
		return;
	self->occlusion = culling;
	if (!culling)
		g_clear_pointer (&self->visible, g_hash_table_unref);
	/* connectivity comes with meshes: mesh everything again to learn it */
	if (culling && self->workers == 0)
		lrg_voxel_renderer_remesh_all (self);
}

void
lrg_voxel_renderer_set_lod (LrgVoxelRenderer *self,
                            guint             levels,
                            guint             ring)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	levels = MIN (levels, (guint) LRG_VOXEL_RENDERER_MAX_LOD);
	if (levels == self->lod_levels && ring == self->lod_ring)
		return;
	self->lod_levels = levels;
	self->lod_ring = ring;
	/* the next update checks every chunk's level from the eye again */
	self->lod_eye_valid = FALSE;
	if (levels == 0 || ring == 0)
	{
		GHashTableIter iter;
		gpointer       value;

		g_hash_table_iter_init (&iter, self->chunks);
		while (g_hash_table_iter_next (&iter, NULL, &value))
		{
			ChunkEntry *e = value;

			if (e->lod != 0)
				queue (self, lrg_voxel_chunk_key (e->c[0], e->c[1], e->c[2]));
		}
	}
}

void
lrg_voxel_renderer_get_lod (LrgVoxelRenderer *self,
                            guint            *out_levels,
                            guint            *out_ring)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (out_levels != NULL)
		*out_levels = self->lod_levels;
	if (out_ring != NULL)
		*out_ring = self->lod_ring;
}

guint
lrg_voxel_renderer_get_chunk_lod (LrgVoxelRenderer *self,
                                  gint              cx,
                                  gint              cy,
                                  gint              cz)
{
	gint64      key;
	ChunkEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	e = g_hash_table_lookup (self->chunks, &key);
	return (e != NULL) ? e->lod : 0;
}

guint64
lrg_voxel_renderer_get_drawn_triangles (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), 0);

	return self->drawn_triangles;
}

gboolean
lrg_voxel_renderer_get_occlusion_culling (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	return self->occlusion;
}

void
lrg_voxel_renderer_set_shadow_sky_culling (LrgVoxelRenderer *self,
                                           gboolean          enabled)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	/* the sky states are recorded by every mesh pass, on or off: turning
	 * it on needs no remeshing */
	self->sky_culling = enabled ? TRUE : FALSE;
}

gboolean
lrg_voxel_renderer_get_shadow_sky_culling (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	return self->sky_culling;
}

gboolean
lrg_voxel_renderer_is_chunk_sky_dark (LrgVoxelRenderer *self,
                                      gint              cx,
                                      gint              cy,
                                      gint              cz)
{
	gint c[3];

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	c[0] = cx;
	c[1] = cy;
	c[2] = cz;
	return chunk_sky_dark (self, c);
}

gboolean
lrg_voxel_renderer_is_chunk_visible (LrgVoxelRenderer *self,
                                     gint              cx,
                                     gint              cy,
                                     gint              cz)
{
	gint64 key;

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), TRUE);

	if (self->visible == NULL)
		return TRUE;
	key = lrg_voxel_chunk_key (cx, cy, cz);
	return g_hash_table_contains (self->visible, &key);
}

gboolean
lrg_voxel_renderer_is_meshing_idle (LrgVoxelRenderer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), TRUE);

	return g_hash_table_size (self->pending) == 0 && g_hash_table_size (self->inflight) == 0 &&
	       g_async_queue_length (self->results) <= 0 &&
	       lrg_voxel_world_get_dirty_count (self->world) == 0;
}

void
lrg_voxel_renderer_set_chunk_mesh (LrgVoxelRenderer *self,
                                   gint              cx,
                                   gint              cy,
                                   gint              cz,
                                   LrgVoxelMeshData *opaque,
                                   LrgVoxelMeshData *transparent)
{
	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (opaque == NULL || LRG_IS_VOXEL_MESH_DATA (opaque));
	g_return_if_fail (transparent == NULL || LRG_IS_VOXEL_MESH_DATA (transparent));

	store_mesh (self, cx, cy, cz, opaque, transparent, 0);
}

gboolean
lrg_voxel_renderer_get_chunk_mesh (LrgVoxelRenderer  *self,
                                   gint               cx,
                                   gint               cy,
                                   gint               cz,
                                   LrgVoxelMeshData **out_opaque,
                                   LrgVoxelMeshData **out_transparent)
{
	gint64      key;
	ChunkEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_RENDERER (self), FALSE);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	e = g_hash_table_lookup (self->chunks, &key);
	if (out_opaque != NULL)
		*out_opaque = (e != NULL) ? e->opaque : NULL;
	if (out_transparent != NULL)
		*out_transparent = (e != NULL) ? e->transparent : NULL;
	return e != NULL;
}

void
lrg_voxel_renderer_draw_opaque (LrgVoxelRenderer *self)
{
	g_autoptr(GPtrArray) list = NULL;
	View  v;
	guint i;
	gboolean surface;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (!ensure_material (self))
		return;
	ensure_atlas (self);
	ensure_array (self);
	current_view (&v);
	compute_visible (self, &v);
	list = collect_visible (self, &v, FALSE);
	g_ptr_array_sort (list, compare_coord);
	bind_material (self, self->shader);
	if (array_active (self))
		array_begin (self, self->material.shader);
	/* cutout blocks (leaves, plants) draw here: their clear texels must
	 * not write depth, or whatever is drawn later behind them is hidden */
	set_cutoff (self, self->material.shader, self->alpha_cutoff);
	surface = surface_begin (self, self->material.shader, TRUE);
	for (i = 0; i < list->len; i++)
	{
		ChunkEntry *e = g_ptr_array_index (list, i);

		ensure_uploaded (e);
		draw_parts (self, e, e->gpu_opaque);
	}
	if (surface)
		surface_end (self, self->material.shader);
	set_cutoff (self, self->material.shader, 0.0f);
	if (array_active (self))
		array_end (self, self->material.shader);
}

void
lrg_voxel_renderer_draw_transparent (LrgVoxelRenderer *self)
{
	g_autoptr(GPtrArray) list = NULL;
	View  v;
	guint i;
	gboolean surface;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (!ensure_material (self))
		return;
	ensure_atlas (self);
	ensure_array (self);
	current_view (&v);
	compute_visible (self, &v);
	list = collect_visible (self, &v, TRUE);
	if (list->len == 0)
		return;
	for (i = 0; i < list->len; i++)
	{
		ChunkEntry *e = g_ptr_array_index (list, i);
		gfloat d2 = 0.0f;
		gfloat lo[3];
		gfloat hi[3];
		guint  a;

		/* the eye is in render space: compare with the shifted box */
		entry_render_box (self, e, lo, hi);
		for (a = 0; a < 3; a++)
		{
			gfloat q = 0.5f * (lo[a] + hi[a]) - v.eye[a];

			d2 += q * q;
		}
		e->sort_depth = d2;
	}
	g_ptr_array_sort (list, compare_depth_far_first);
	bind_material (self, self->shader);
	if (array_active (self))
		array_begin (self, self->material.shader);

	/* glass and water do not get wet; lava shines */
	surface = surface_begin (self, self->material.shader, FALSE);

	/* blended, depth tested but not written */
	rlDrawRenderBatchActive ();
	rlDisableDepthMask ();
	for (i = 0; i < list->len; i++)
	{
		ChunkEntry *e = g_ptr_array_index (list, i);

		ensure_uploaded (e);
		draw_parts (self, e, e->gpu_transparent);
	}
	rlDrawRenderBatchActive ();
	rlEnableDepthMask ();
	if (surface)
		surface_end (self, self->material.shader);
	if (array_active (self))
		array_end (self, self->material.shader);
}

void
lrg_voxel_renderer_draw (LrgVoxelRenderer *self)
{
	LrgProfiler *profiler;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	profiler = lrg_profiler_get_default ();
	lrg_profiler_begin_section (profiler, "voxel-draw");
	self->stats.drawn = 0;
	self->stats.culled = 0;
	self->drawn_triangles = 0;
	lrg_voxel_renderer_draw_opaque (self);
	lrg_voxel_renderer_draw_transparent (self);
	lrg_profiler_end_section (profiler, "voxel-draw");
}

void
lrg_voxel_renderer_draw_casters (LrgVoxelRenderer *self,
                                 GrlShader        *shader)
{
	g_autoptr(GPtrArray) list = NULL;
	View  v;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (!ensure_material (self))
		return;
	current_view (&v);
	/* the sun sees what the eye does not: no visibility culling here */
	g_clear_pointer (&self->visible, g_hash_table_unref);
	list = collect_visible (self, &v, FALSE);
	g_ptr_array_sort (list, compare_coord);
	bind_material (self, (shader != NULL) ? shader : self->shader);
	for (i = 0; i < list->len; i++)
	{
		ChunkEntry *e = g_ptr_array_index (list, i);

		/* 0.23: no sky light near it, so its shadow falls nowhere lit */
		if (self->sky_culling && chunk_sky_dark (self, e->c))
		{
			self->stats.culled++;
			continue;
		}
		ensure_uploaded (e);
		draw_parts (self, e, e->gpu_opaque);
	}
}

void
lrg_voxel_renderer_release_gpu (LrgVoxelRenderer *self)
{
	GHashTableIter iter;
	gpointer       value;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));

	if (self->chunks != NULL)
	{
		g_hash_table_iter_init (&iter, self->chunks);
		while (g_hash_table_iter_next (&iter, NULL, &value))
			entry_release_gpu (value);
	}
	g_clear_object (&self->atlas);
	g_clear_pointer (&self->atlas_path, g_free);
	release_array (self);
	if (self->wetness != NULL)
		_lrg_voxel_wetness_release_gpu (self->wetness);
	if (self->material_ready)
	{
		/* the maps array only: the shader and textures are borrowed */
		MemFree (self->material.maps);
		self->material.maps = NULL;
		self->material_ready = FALSE;
	}
}

void
lrg_voxel_renderer_get_stats (LrgVoxelRenderer      *self,
                              LrgVoxelRendererStats *out_stats)
{
	GHashTableIter iter;
	gpointer       value;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (out_stats != NULL);

	*out_stats = self->stats;
	out_stats->chunks = g_hash_table_size (self->chunks);
	out_stats->pending = g_hash_table_size (self->pending);
	out_stats->vertices = 0;
	out_stats->triangles = 0;
	out_stats->gpu_meshes = 0;
	g_hash_table_iter_init (&iter, self->chunks);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		ChunkEntry *e = value;

		if (e->opaque != NULL)
		{
			out_stats->vertices += lrg_voxel_mesh_data_get_vertex_count (e->opaque);
			out_stats->triangles += lrg_voxel_mesh_data_get_index_count (e->opaque) / 3;
		}
		if (e->transparent != NULL)
		{
			out_stats->vertices += lrg_voxel_mesh_data_get_vertex_count (e->transparent);
			out_stats->triangles += lrg_voxel_mesh_data_get_index_count (e->transparent) / 3;
		}
		out_stats->gpu_meshes += (e->gpu_opaque != NULL) ? e->gpu_opaque->len : 0;
		out_stats->gpu_meshes += (e->gpu_transparent != NULL) ? e->gpu_transparent->len : 0;
	}
}

static gint
compare_entry_keys (gconstpointer a,
                    gconstpointer b)
{
	gint64 x = **(gint64 * const *) a;
	gint64 y = **(gint64 * const *) b;

	return (x > y) - (x < y);
}

void
lrg_voxel_renderer_foreach_mesh (LrgVoxelRenderer         *self,
                                 LrgVoxelRendererMeshFunc  func,
                                 gpointer                  user_data)
{
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter it;
	gpointer       key;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (func != NULL);

	if (!IsWindowReady ())
		return;
	keys = g_ptr_array_new ();
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, &key, NULL))
		g_ptr_array_add (keys, key);
	g_ptr_array_sort (keys, compare_entry_keys);
	for (i = 0; i < keys->len; i++)
	{
		ChunkEntry *e = g_hash_table_lookup (self->chunks, g_ptr_array_index (keys, i));
		Matrix      m = chunk_matrix (self, e);
		gfloat      mat[16];
		gfloat      lo[3];
		gfloat      hi[3];
		guint       k;

		/* raylib's Matrix by name into column-major order (never memcpy:
		 * its fields are declared in row order) */
		mat[0] = m.m0;   mat[1] = m.m1;   mat[2] = m.m2;   mat[3] = m.m3;
		mat[4] = m.m4;   mat[5] = m.m5;   mat[6] = m.m6;   mat[7] = m.m7;
		mat[8] = m.m8;   mat[9] = m.m9;   mat[10] = m.m10; mat[11] = m.m11;
		mat[12] = m.m12; mat[13] = m.m13; mat[14] = m.m14; mat[15] = m.m15;
		/* the box and the matrix both in render space */
		entry_render_box (self, e, lo, hi);
		ensure_uploaded (e);
		for (k = 0; e->gpu_opaque != NULL && k < e->gpu_opaque->len; k++)
			func (g_ptr_array_index (e->gpu_opaque, k), FALSE, mat, lo, hi, user_data);
		for (k = 0; e->gpu_transparent != NULL && k < e->gpu_transparent->len; k++)
			func (g_ptr_array_index (e->gpu_transparent, k), TRUE, mat, lo, hi, user_data);
	}
}


/* ==========================================================================
 * Moving grids (0.34)
 * ========================================================================== */

/* grid_ensure_meshed:
 * Re-meshes and re-uploads a grid whose cells changed. */
static void
grid_ensure_meshed (LrgVoxelRenderer *self,
                    LrgVoxelGrid     *grid)
{
	LrgVoxelGridGpu *gpu = lrg_voxel_grid_peek_gpu (grid);
	g_autoptr(LrgVoxelMeshData) opaque = NULL;
	g_autoptr(LrgVoxelMeshData) transparent = NULL;
	guint serial = lrg_voxel_grid_get_serial (grid);

	if (gpu->valid && gpu->serial == serial)
		return;
	opaque = lrg_voxel_mesh_data_new ();
	transparent = lrg_voxel_mesh_data_new ();
	if (!lrg_voxel_grid_mesh (grid, self->mesher, opaque, transparent))
		return;
	g_clear_pointer (&gpu->opaque, g_ptr_array_unref);
	g_clear_pointer (&gpu->transparent, g_ptr_array_unref);
	gpu->opaque = upload_parts (opaque);
	gpu->transparent = upload_parts (transparent);
	gpu->serial = serial;
	gpu->valid = TRUE;
}

void
lrg_voxel_renderer_draw_grid (LrgVoxelRenderer *self,
                              LrgVoxelGrid     *grid,
                              gboolean          transparent)
{
	LrgVoxelGridGpu *gpu;
	GPtrArray *parts;
	gboolean   surface;
	gfloat     f[16];
	Matrix     m;
	guint      i;

	g_return_if_fail (LRG_IS_VOXEL_RENDERER (self));
	g_return_if_fail (LRG_IS_VOXEL_GRID (grid));

	if (!ensure_material (self))
		return;
	ensure_atlas (self);
	ensure_array (self);
	grid_ensure_meshed (self, grid);
	gpu = lrg_voxel_grid_peek_gpu (grid);
	parts = transparent ? gpu->transparent : gpu->opaque;
	if (parts == NULL || parts->len == 0)
		return;

	/* the grid's model matrix, relative to the render origin */
	lrg_voxel_grid_get_model_matrix (grid, self->origin, f);
	m.m0 = f[0];  m.m1 = f[1];  m.m2 = f[2];   m.m3 = f[3];
	m.m4 = f[4];  m.m5 = f[5];  m.m6 = f[6];   m.m7 = f[7];
	m.m8 = f[8];  m.m9 = f[9];  m.m10 = f[10]; m.m11 = f[11];
	m.m12 = f[12]; m.m13 = f[13]; m.m14 = f[14]; m.m15 = f[15];

	bind_material (self, self->shader);
	if (array_active (self))
		array_begin (self, self->material.shader);
	if (transparent)
	{
		/* blended, depth tested but not written, as the world's pass */
		rlDrawRenderBatchActive ();
		rlDisableDepthMask ();
	}
	else
		set_cutoff (self, self->material.shader, self->alpha_cutoff);
	/* a grid's lamps shine; the map of open columns does not know grids, so
	 * they stay dry */
	surface = surface_begin (self, self->material.shader, FALSE);
	for (i = 0; i < parts->len; i++)
	{
		Mesh *mesh = (Mesh *) grl_mesh_get_handle (g_ptr_array_index (parts, i));

		DrawMesh (*mesh, self->material, m);
		self->drawn_triangles += (guint64) mesh->triangleCount;
	}
	if (surface)
		surface_end (self, self->material.shader);
	if (transparent)
	{
		rlDrawRenderBatchActive ();
		rlEnableDepthMask ();
	}
	else
		set_cutoff (self, self->material.shader, 0.0f);
	if (array_active (self))
		array_end (self, self->material.shader);
}
