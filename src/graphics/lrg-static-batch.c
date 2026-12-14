/* lrg-static-batch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Static mesh batching. Meshes are transformed on the CPU and appended to
 * per-(material, layer) chunks limited to 16-bit indices. Chunks keep
 * their CPU arrays; upload() hands raylib borrowed pointers, uploads, and
 * immediately clears them from the raylib Mesh so UnloadMesh() only ever
 * releases GPU objects.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <gio/gio.h>
#include <raylib.h>
#include <rlgl.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "graphics/lrg-static-batch.h"
#include "graphics/lrg-draw-cull-private.h"
#include "graphics/lrg-camera.h"

/* Transforms with a smaller |determinant| are treated as singular. */
#define BATCH_SINGULAR_EPSILON (1e-12)
/* raylib binds up to MAX_MATERIAL_MAPS (12) maps; keep headroom. */
#define BATCH_MATERIAL_MAPS    (16)

typedef struct
{
    guint    material;
    guint    layer;
    GArray  *positions;   /* gfloat x3 */
    GArray  *normals;     /* gfloat x3 */
    GArray  *texcoords;   /* gfloat x2 */
    GArray  *colors;      /* guint8 x4 */
    GArray  *indices;     /* guint16 */
    GArray  *aux_uv[7];   /* independent gfloat x2 streams */
    guint    aux_vbo[7];
    gfloat   min[3];
    gfloat   max[3];
    Mesh     mesh;        /* GPU handles only */
    gboolean uploaded;
    gboolean dirty;
    gboolean item_group;  /* holds items (0.16), never plain meshes */
} Chunk;

/* An item (0.16): a mesh kept in world space so its group can be
 * re-merged without it. */
typedef struct
{
    guint    id;
    guint    material;
    guint    layer;
    gboolean mirror;
    gboolean visible;
    guint    n_vertices;
    guint    n_indices;
    gfloat  *positions;
    gfloat  *normals;
    gfloat  *texcoords;   /* nullable */
    guint8  *colors;      /* nullable */
    guint32 *indices;     /* nullable */
} Item;

typedef struct
{
    GrlTexture *owned;    /* nullable: set_material_texture() reference */
    Texture2D   texture;
} MaterialTexture;

struct _LrgStaticBatch
{
    GObject     parent_instance;

    GPtrArray  *chunks;          /* Chunk* */
    GPtrArray  *items;           /* Item*, ascending id */
    guint       next_item;
    gboolean    merging_items;   /* chunk_new / open_chunk work on item chunks */
    guint       max_vertices;
    GHashTable *textures;        /* GUINT_TO_POINTER (material) -> MaterialTexture* */
    GHashTable *emissions;       /* GUINT_TO_POINTER (material) -> MaterialTexture* */
    guint       no_emission;     /* 1x1 black GL texture, 0 = none yet */
    GHashTable *normals;         /* material -> MaterialTexture*, tangent-space normal maps */
    GHashTable *metallics;       /* material -> MaterialTexture*, metallic (r) gloss (a) maps */
    GHashTable *heights;         /* material -> MaterialTexture*, height (r) maps */
    GHashTable *emission_colors; /* material -> gfloat[4] (rgb x strength, w = 1), own emission */
    GHashTable *assets;          /* material -> LrgMaterial* (0.9.0), wins over the per-id maps */
    Color       tints[LRG_STATIC_BATCH_MAX_LAYERS];
    GrlShader  *shader;

    /* uniform locations of the shader above, looked up once per program
     * (loc_shader_id 0: not looked up yet) */
    guint       loc_shader_id;
    gint        loc_map_flags;
    gint        loc_emission_own;
};

G_DEFINE_TYPE (LrgStaticBatch, lrg_static_batch, G_TYPE_OBJECT)

/* ------------------------------------------------------------------------ */
/* Chunks                                                                   */
/* ------------------------------------------------------------------------ */

/* chunk_unload_gpu:
 * Releases the chunk's GPU objects. Without a context only the CPU-side
 * VBO id array can be released. */
static void
chunk_unload_gpu (Chunk *chunk)
{
    guint channel;

    if (!chunk->uploaded)
        return;
    if (IsWindowReady ())
    {
        for (channel = 0; channel < G_N_ELEMENTS (chunk->aux_vbo); channel++)
            if (chunk->aux_vbo[channel] != 0)
                rlUnloadVertexBuffer (chunk->aux_vbo[channel]);
        UnloadMesh (chunk->mesh);
    }
    else
        RL_FREE (chunk->mesh.vboId);
    memset (&chunk->mesh, 0, sizeof chunk->mesh);
    memset (chunk->aux_vbo, 0, sizeof chunk->aux_vbo);
    chunk->uploaded = FALSE;
    chunk->dirty = TRUE;
}

static void
chunk_free (gpointer data)
{
    Chunk *chunk = data;
    guint channel;

    chunk_unload_gpu (chunk);
    g_array_unref (chunk->positions);
    g_array_unref (chunk->normals);
    g_array_unref (chunk->texcoords);
    g_array_unref (chunk->colors);
    g_array_unref (chunk->indices);
    for (channel = 0; channel < G_N_ELEMENTS (chunk->aux_uv); channel++)
        g_clear_pointer (&chunk->aux_uv[channel], g_array_unref);
    g_free (chunk);
}

static Chunk *
chunk_new (LrgStaticBatch *self,
           guint           material,
           guint           layer)
{
    Chunk *chunk = g_new0 (Chunk, 1);

    chunk->material = material;
    chunk->layer = layer;
    chunk->positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
    chunk->normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
    chunk->texcoords = g_array_new (FALSE, FALSE, sizeof (gfloat));
    chunk->colors = g_array_new (FALSE, FALSE, sizeof (guint8));
    chunk->indices = g_array_new (FALSE, FALSE, sizeof (guint16));
    chunk->min[0] = chunk->min[1] = chunk->min[2] = G_MAXFLOAT;
    chunk->max[0] = chunk->max[1] = chunk->max[2] = -G_MAXFLOAT;
    chunk->dirty = TRUE;
    chunk->item_group = self->merging_items;
    g_ptr_array_add (self->chunks, chunk);
    return chunk;
}

static guint
chunk_vertex_count (const Chunk *chunk)
{
    return chunk->positions->len / 3;
}

/* open_chunk:
 * The most recent chunk for (material, layer), or NULL. */
static Chunk *
open_chunk (LrgStaticBatch *self,
            guint           material,
            guint           layer)
{
    guint i;

    for (i = self->chunks->len; i > 0; i--)
    {
        Chunk *chunk = g_ptr_array_index (self->chunks, i - 1);

        if (chunk->material == material && chunk->layer == layer && chunk->item_group == self->merging_items)
            return chunk;
    }
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Transform                                                                */
/* ------------------------------------------------------------------------ */

/* Prepared transform: the 4x4 in raylib field form plus the normal matrix
 * (cofactor of the upper 3x3, sign-corrected, i.e. proportional to the
 * inverse transpose) and whether it mirrors. */
typedef struct
{
    Matrix   m;
    gdouble  normal[3][3];
    gboolean mirror;
} BatchTransform;

static Matrix
matrix_identity (void)
{
    Matrix m;

    memset (&m, 0, sizeof m);
    m.m0 = m.m5 = m.m10 = m.m15 = 1.0f;
    return m;
}

static Matrix
matrix_from_grl (const GrlMatrix *matrix)
{
    Matrix m;

    if (matrix == NULL)
        return matrix_identity ();
    m.m0 = matrix->m0;   m.m4 = matrix->m4;   m.m8 = matrix->m8;   m.m12 = matrix->m12;
    m.m1 = matrix->m1;   m.m5 = matrix->m5;   m.m9 = matrix->m9;   m.m13 = matrix->m13;
    m.m2 = matrix->m2;   m.m6 = matrix->m6;   m.m10 = matrix->m10; m.m14 = matrix->m14;
    m.m3 = matrix->m3;   m.m7 = matrix->m7;   m.m11 = matrix->m11; m.m15 = matrix->m15;
    return m;
}

/* matrix_multiply:
 * raymath MatrixMultiply(left, right): @left applies first. Fields mK
 * are column-major element K. */
static Matrix
matrix_multiply (Matrix left,
                 Matrix right)
{
    const gfloat *l = &left.m0;
    const gfloat *r = &right.m0;
    gfloat        la[16], ra[16], out[16];
    Matrix        result;
    gint          c, row, k;
    static const gint field_of[16] = {
        /* storage position of mK inside Matrix (row-major field order) */
        0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15
    };
    gfloat       *res = &result.m0;

    for (k = 0; k < 16; k++)
    {
        la[k] = l[field_of[k]];
        ra[k] = r[field_of[k]];
    }
    for (c = 0; c < 4; c++)
        for (row = 0; row < 4; row++)
        {
            gfloat sum = 0.0f;

            for (k = 0; k < 4; k++)
                sum += la[c * 4 + k] * ra[k * 4 + row];
            out[c * 4 + row] = sum;
        }
    for (k = 0; k < 16; k++)
        res[field_of[k]] = out[k];
    return result;
}

/* prepare_transform:
 * Validates @m and derives the normal matrix. Fails for non-finite or
 * singular matrices. */
static gboolean
prepare_transform (Matrix          m,
                   BatchTransform *out,
                   GError        **error)
{
    gdouble a = m.m0, b = m.m4, c = m.m8;
    gdouble d = m.m1, e = m.m5, f = m.m9;
    gdouble g = m.m2, h = m.m6, i = m.m10;
    gdouble det;
    gdouble sign;
    const gfloat *fields = &m.m0;
    gint    k;

    for (k = 0; k < 16; k++)
    {
        if (!isfinite (fields[k]))
        {
            g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                 "Batch transform is not finite");
            return FALSE;
        }
    }
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!isfinite (det) || fabs (det) < BATCH_SINGULAR_EPSILON)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                             "Batch transform is singular");
        return FALSE;
    }

    /* Cofactor matrix = det * inverse transpose. Multiplying by sign(det)
     * keeps normals pointing outward under mirroring. */
    sign = det < 0 ? -1.0 : 1.0;
    out->normal[0][0] = sign * (e * i - f * h);
    out->normal[0][1] = sign * -(d * i - f * g);
    out->normal[0][2] = sign * (d * h - e * g);
    out->normal[1][0] = sign * -(b * i - c * h);
    out->normal[1][1] = sign * (a * i - c * g);
    out->normal[1][2] = sign * -(a * h - b * g);
    out->normal[2][0] = sign * (b * f - c * e);
    out->normal[2][1] = sign * -(a * f - c * d);
    out->normal[2][2] = sign * (a * e - b * d);
    out->m = m;
    out->mirror = det < 0;
    return TRUE;
}

static void
transform_position (const BatchTransform *t,
                    const gfloat         *in,
                    gfloat               *out)
{
    const Matrix *m = &t->m;

    out[0] = m->m0 * in[0] + m->m4 * in[1] + m->m8 * in[2] + m->m12;
    out[1] = m->m1 * in[0] + m->m5 * in[1] + m->m9 * in[2] + m->m13;
    out[2] = m->m2 * in[0] + m->m6 * in[1] + m->m10 * in[2] + m->m14;
}

/* transform_normal:
 * Normal matrix times @in, normalized; degenerate normals become +Y. The
 * cofactor rows correspond to output components. */
static void
transform_normal (const BatchTransform *t,
                  const gfloat         *in,
                  gfloat               *out)
{
    gdouble n[3];
    gdouble length;
    gint    r;

    for (r = 0; r < 3; r++)
        n[r] = t->normal[r][0] * in[0] + t->normal[r][1] * in[1] + t->normal[r][2] * in[2];
    length = sqrt (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!isfinite (length) || length < 1e-20)
    {
        out[0] = 0.0f;
        out[1] = 1.0f;
        out[2] = 0.0f;
        return;
    }
    out[0] = (gfloat)(n[0] / length);
    out[1] = (gfloat)(n[1] / length);
    out[2] = (gfloat)(n[2] / length);
}

/* ------------------------------------------------------------------------ */
/* Merge                                                                    */
/* ------------------------------------------------------------------------ */

/*
 * Source:
 *
 * One mesh being merged, already transformed into world space.
 */
typedef struct
{
    const gfloat  *positions;   /* world, 3 per vertex */
    const gfloat  *normals;     /* world, 3 per vertex */
    const gfloat  *texcoords;   /* nullable */
    const guint8  *colors;      /* nullable */
} Source;

/* append_vertex:
 * Copies source vertex @v into @chunk and grows its bounds. */
static void
append_vertex (Chunk        *chunk,
               const Source *source,
               guint         v)
{
    static const gfloat zero_uv[2] = { 0.0f, 0.0f };
    static const guint8 white[4] = { 255, 255, 255, 255 };
    const gfloat       *p = source->positions + v * 3;
    gint                k;

    g_array_append_vals (chunk->positions, p, 3);
    g_array_append_vals (chunk->normals, source->normals + v * 3, 3);
    g_array_append_vals (chunk->texcoords, source->texcoords != NULL ? source->texcoords + v * 2 : zero_uv, 2);
    g_array_append_vals (chunk->colors, source->colors != NULL ? source->colors + v * 4 : white, 4);
    for (k = 0; k < 3; k++)
    {
        chunk->min[k] = MIN (chunk->min[k], p[k]);
        chunk->max[k] = MAX (chunk->max[k], p[k]);
    }
    chunk->dirty = TRUE;
}

static void
append_triangle (Chunk    *chunk,
                 guint16   i0,
                 guint16   i1,
                 guint16   i2,
                 gboolean  mirror)
{
    guint16 tri[3];

    tri[0] = i0;
    tri[1] = mirror ? i2 : i1;
    tri[2] = mirror ? i1 : i2;
    g_array_append_vals (chunk->indices, tri, 3);
}

static guint32
source_index (const guint32 *indices,
              guint          position)
{
    return indices != NULL ? indices[position] : position;
}

/* merge:
 * Bulk-appends the whole mesh when it fits in one chunk; otherwise walks
 * triangles, remapping vertices per chunk (duplicating the ones shared
 * across a split) and opening a new chunk whenever the next triangle's
 * new vertices would overflow the limit. */
static void
merge (LrgStaticBatch *self,
       const Source   *source,
       guint           n_vertices,
       const guint32  *indices,
       guint           n_indices,
       gboolean        mirror,
       guint           material,
       guint           layer)
{
    Chunk   *chunk = open_chunk (self, material, layer);
    guint    t;
    guint    n_triangles = n_indices / 3;

    if (n_vertices <= self->max_vertices)
    {
        guint base;
        guint v;

        if (chunk == NULL || chunk_vertex_count (chunk) + n_vertices > self->max_vertices)
            chunk = chunk_new (self, material, layer);
        base = chunk_vertex_count (chunk);
        for (v = 0; v < n_vertices; v++)
            append_vertex (chunk, source, v);
        for (t = 0; t < n_triangles; t++)
            append_triangle (chunk,
                             (guint16)(base + source_index (indices, t * 3)),
                             (guint16)(base + source_index (indices, t * 3 + 1)),
                             (guint16)(base + source_index (indices, t * 3 + 2)),
                             mirror);
        return;
    }

    {
        g_autofree guint32 *remap = g_new (guint32, n_vertices);
        g_autofree guint32 *stamp = g_new0 (guint32, n_vertices);
        guint32             generation = 1;

        if (chunk == NULL)
            chunk = chunk_new (self, material, layer);

        for (t = 0; t < n_triangles; t++)
        {
            guint32 v[3];
            guint   needed = 0;
            gint    k;

            for (k = 0; k < 3; k++)
            {
                gint j;
                gboolean repeat = FALSE;

                v[k] = source_index (indices, t * 3 + (guint)k);
                for (j = 0; j < k; j++)
                    repeat = repeat || v[j] == v[k];
                if (stamp[v[k]] != generation && !repeat)
                    needed++;
            }
            if (chunk_vertex_count (chunk) + needed > self->max_vertices)
            {
                chunk = chunk_new (self, material, layer);
                generation++;
            }
            for (k = 0; k < 3; k++)
            {
                if (stamp[v[k]] != generation)
                {
                    stamp[v[k]] = generation;
                    remap[v[k]] = chunk_vertex_count (chunk);
                    append_vertex (chunk, source, v[k]);
                }
            }
            append_triangle (chunk, (guint16)remap[v[0]], (guint16)remap[v[1]],
                             (guint16)remap[v[2]], mirror);
        }
    }
}

/* ------------------------------------------------------------------------ */
/* GObject                                                                  */
/* ------------------------------------------------------------------------ */

static void
material_texture_free (gpointer data)
{
    MaterialTexture *entry = data;

    g_clear_object (&entry->owned);
    g_free (entry);
}

static void
item_free (gpointer data)
{
    Item *item = data;

    g_free (item->positions);
    g_free (item->normals);
    g_free (item->texcoords);
    g_free (item->colors);
    g_free (item->indices);
    g_free (item);
}

static void
lrg_static_batch_finalize (GObject *object)
{
    LrgStaticBatch *self = LRG_STATIC_BATCH (object);

    g_clear_pointer (&self->chunks, g_ptr_array_unref);
    g_clear_pointer (&self->items, g_ptr_array_unref);
    g_clear_pointer (&self->textures, g_hash_table_unref);
    g_clear_pointer (&self->emissions, g_hash_table_unref);
    g_clear_pointer (&self->normals, g_hash_table_unref);
    g_clear_pointer (&self->metallics, g_hash_table_unref);
    g_clear_pointer (&self->heights, g_hash_table_unref);
    g_clear_pointer (&self->emission_colors, g_hash_table_unref);
    g_clear_pointer (&self->assets, g_hash_table_unref);
    g_clear_object (&self->shader);
    if (self->no_emission != 0 && IsWindowReady ())
        rlUnloadTexture (self->no_emission);
    self->no_emission = 0;

    G_OBJECT_CLASS (lrg_static_batch_parent_class)->finalize (object);
}

static void
lrg_static_batch_class_init (LrgStaticBatchClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = lrg_static_batch_finalize;
}

static void
lrg_static_batch_init (LrgStaticBatch *self)
{
    guint i;

    self->chunks = g_ptr_array_new_with_free_func (chunk_free);
    self->items = g_ptr_array_new_with_free_func (item_free);
    self->textures = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                            material_texture_free);
    self->emissions = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                             material_texture_free);
    self->normals = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                           material_texture_free);
    self->metallics = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                             material_texture_free);
    self->heights = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                           material_texture_free);
    self->emission_colors = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
    self->assets = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_object_unref);
    self->max_vertices = LRG_STATIC_BATCH_MAX_VERTICES;
    for (i = 0; i < LRG_STATIC_BATCH_MAX_LAYERS; i++)
        self->tints[i] = (Color) { 255, 255, 255, 255 };
}

LrgStaticBatch *
lrg_static_batch_new (void)
{
    return g_object_new (LRG_TYPE_STATIC_BATCH, NULL);
}

void
lrg_static_batch_set_max_chunk_vertices (LrgStaticBatch *self,
                                         guint           max_vertices)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    self->max_vertices = CLAMP (max_vertices, 3u, (guint)LRG_STATIC_BATCH_MAX_VERTICES);
}

guint
lrg_static_batch_get_max_chunk_vertices (LrgStaticBatch *self)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    return self->max_vertices;
}

/* ------------------------------------------------------------------------ */
/* Adding meshes                                                            */
/* ------------------------------------------------------------------------ */

/* add_mesh_matrix:
 * Shared validation and merge for every add_* entry point. */
static gboolean
add_mesh_matrix (LrgStaticBatch  *self,
                 const gfloat    *positions,
                 const gfloat    *normals,
                 const gfloat    *texcoords,
                 const guint8    *colors,
                 guint            n_vertices,
                 const guint32   *indices,
                 guint            n_indices,
                 Matrix           matrix,
                 guint            material,
                 guint            layer,
                 Item           **capture,
                 GError         **error)
{
    BatchTransform      transform;
    g_autofree gfloat  *world_positions = NULL;
    g_autofree gfloat  *world_normals = NULL;
    Source              source;
    guint               v;
    guint               k;

    if (layer >= LRG_STATIC_BATCH_MAX_LAYERS)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "Batch layer %u is out of range (0..31)", layer);
        return FALSE;
    }
    if (n_vertices == 0)
        return TRUE;
    if (positions == NULL)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                             "Batch mesh has no positions");
        return FALSE;
    }
    if (indices == NULL)
        n_indices = n_vertices;
    if (n_indices % 3 != 0)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "Batch mesh index count %u is not a multiple of 3", n_indices);
        return FALSE;
    }
    for (k = 0; indices != NULL && k < n_indices; k++)
    {
        if (indices[k] >= n_vertices)
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                         "Batch mesh index %u (%u) is out of range", k, indices[k]);
            return FALSE;
        }
    }
    for (k = 0; k < n_vertices * 3; k++)
    {
        if (!isfinite (positions[k]))
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                         "Batch mesh vertex %u is not finite", k / 3);
            return FALSE;
        }
    }
    if (!prepare_transform (matrix, &transform, error))
        return FALSE;

    /* Transform once, merge afterwards (split meshes revisit vertices). */
    world_positions = g_new (gfloat, (gsize)n_vertices * 3);
    world_normals = g_new (gfloat, (gsize)n_vertices * 3);
    for (v = 0; v < n_vertices; v++)
    {
        static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

        transform_position (&transform, positions + v * 3, world_positions + v * 3);
        transform_normal (&transform, normals != NULL ? normals + v * 3 : up, world_normals + v * 3);
    }

    if (capture != NULL)
    {
        Item *item = g_new0 (Item, 1);

        item->material = material;
        item->layer = layer;
        item->mirror = transform.mirror;
        item->visible = TRUE;
        item->n_vertices = n_vertices;
        item->n_indices = n_indices;
        item->positions = g_steal_pointer (&world_positions);
        item->normals = g_steal_pointer (&world_normals);
        item->texcoords = texcoords != NULL ? g_memdup2 (texcoords, sizeof (gfloat) * 2 * n_vertices) : NULL;
        item->colors = colors != NULL ? g_memdup2 (colors, 4 * (gsize) n_vertices) : NULL;
        item->indices = indices != NULL ? g_memdup2 (indices, sizeof (guint32) * n_indices) : NULL;
        *capture = item;
        return TRUE;
    }
    source.positions = world_positions;
    source.normals = world_normals;
    source.texcoords = texcoords;
    source.colors = colors;
    merge (self, &source, n_vertices, indices, n_indices, transform.mirror, material, layer);
    return TRUE;
}

gboolean
lrg_static_batch_add_mesh (LrgStaticBatch  *self,
                           const gfloat    *positions,
                           const gfloat    *normals,
                           const gfloat    *texcoords,
                           const guint8    *colors,
                           guint            n_vertices,
                           const guint32   *indices,
                           guint            n_indices,
                           const GrlMatrix *transform,
                           guint            material,
                           guint            layer,
                           GError         **error)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    return add_mesh_matrix (self, positions, normals, texcoords, colors, n_vertices,
                            indices, n_indices, matrix_from_grl (transform),
                            material, layer, NULL, error);
}

/* add_raylib_mesh:
 * Widens a raylib Mesh's 16-bit indices and forwards its CPU arrays.
 * @tint (nullable) is a material base colour multiplied into the vertex
 * colours (opaque white when the mesh has none); chunks are keyed by
 * texture only, so the colour must travel with the vertices. */
static gboolean
add_raylib_mesh (LrgStaticBatch  *self,
                 const Mesh      *mesh,
                 Matrix           matrix,
                 guint            material,
                 guint            layer,
                 const Color     *tint,
                 GError         **error)
{
    g_autofree guint32 *indices = NULL;
    g_autofree guint8  *colors = NULL;
    guint               n_indices = 0;
    guint               k;

    if (mesh->vertexCount > 0 && mesh->vertices == NULL)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                             "Mesh has no CPU-side vertex data");
        return FALSE;
    }
    if (mesh->indices != NULL)
    {
        n_indices = (guint)mesh->triangleCount * 3;
        indices = g_new (guint32, MAX (1u, n_indices));
        for (k = 0; k < n_indices; k++)
            indices[k] = mesh->indices[k];
    }
    if (tint != NULL && mesh->vertexCount > 0 &&
        (tint->r != 255 || tint->g != 255 || tint->b != 255 || tint->a != 255))
    {
        const guint8 factor[4] = { tint->r, tint->g, tint->b, tint->a };
        gsize        n = (gsize)mesh->vertexCount * 4;
        gsize        c;

        colors = g_new (guint8, n);
        for (c = 0; c < n; c++)
        {
            guint base = mesh->colors != NULL ? mesh->colors[c] : 255;

            colors[c] = (guint8)((base * factor[c % 4] + 127) / 255);
        }
    }
    return add_mesh_matrix (self, mesh->vertices, mesh->normals, mesh->texcoords,
                            colors != NULL ? colors : mesh->colors,
                            (guint)MAX (0, mesh->vertexCount),
                            indices, n_indices, matrix, material, layer, NULL, error);
}

gboolean
lrg_static_batch_add_grl_mesh (LrgStaticBatch  *self,
                               GrlMesh         *mesh,
                               const GrlMatrix *transform,
                               guint            material,
                               guint            layer,
                               GError         **error)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
    g_return_val_if_fail (GRL_IS_MESH (mesh), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    return add_raylib_mesh (self, grl_mesh_get_handle (mesh), matrix_from_grl (transform),
                            material, layer, NULL, error);
}

gboolean
lrg_static_batch_add_model (LrgStaticBatch  *self,
                            GrlModel        *model,
                            const GrlMatrix *transform,
                            guint            layer,
                            GError         **error)
{
    Model  *raw;
    Matrix  matrix;
    gint    i;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
    g_return_val_if_fail (GRL_IS_MODEL (model), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    if (!grl_model_is_valid (model))
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                             "Model is not valid");
        return FALSE;
    }
    raw = grl_model_get_handle (model);
    matrix = matrix_multiply (raw->transform, matrix_from_grl (transform));

    for (i = 0; i < raw->meshCount; i++)
    {
        Texture2D texture = { 0, 0, 0, 0, 0 };
        Color     color = { 255, 255, 255, 255 };
        guint     material;

        if (raw->materials != NULL && raw->meshMaterial != NULL &&
            raw->materials[raw->meshMaterial[i]].maps != NULL)
        {
            texture = raw->materials[raw->meshMaterial[i]].maps[MATERIAL_MAP_ALBEDO].texture;
            /* glTF baseColorFactor lives here; the chunk only keeps the
             * texture, so bake the colour into the vertices. */
            color = raw->materials[raw->meshMaterial[i]].maps[MATERIAL_MAP_ALBEDO].color;
        }
        material = texture.id;

        /* Remember the borrowed texture unless the caller set one. */
        if (material != 0 && !g_hash_table_contains (self->textures, GUINT_TO_POINTER (material)))
        {
            MaterialTexture *entry = g_new0 (MaterialTexture, 1);

            entry->texture = texture;
            g_hash_table_insert (self->textures, GUINT_TO_POINTER (material), entry);
        }
        if (!add_raylib_mesh (self, &raw->meshes[i], matrix, material, layer, &color, error))
            return FALSE;
    }
    return TRUE;
}

void
lrg_static_batch_clear (LrgStaticBatch *self)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    g_ptr_array_set_size (self->chunks, 0);
    g_ptr_array_set_size (self->items, 0);
}

/* ------------------------------------------------------------------------ */
/* Items (0.16)                                                             */
/* ------------------------------------------------------------------------ */

/* remerge_group:
 * Drops the item chunks of (material, layer) and merges that group's
 * visible items again, in id order (plain chunks are untouched). */
static void
remerge_group (LrgStaticBatch *self,
               guint           material,
               guint           layer)
{
    guint i;

    for (i = self->chunks->len; i > 0; i--)
    {
        Chunk *chunk = g_ptr_array_index (self->chunks, i - 1);

        if (chunk->item_group && chunk->material == material && chunk->layer == layer)
            g_ptr_array_remove_index (self->chunks, i - 1);
    }
    self->merging_items = TRUE;
    for (i = 0; i < self->items->len; i++)
    {
        Item  *item = g_ptr_array_index (self->items, i);
        Source source;

        if (!item->visible || item->material != material || item->layer != layer)
            continue;
        source.positions = item->positions;
        source.normals = item->normals;
        source.texcoords = item->texcoords;
        source.colors = item->colors;
        merge (self, &source, item->n_vertices, item->indices, item->n_indices, item->mirror, material, layer);
    }
    self->merging_items = FALSE;
}

static Item *
find_item (LrgStaticBatch *self,
           guint           id,
           guint          *index)
{
    guint i;

    for (i = 0; i < self->items->len; i++)
    {
        Item *item = g_ptr_array_index (self->items, i);

        if (item->id == id)
        {
            if (index != NULL)
                *index = i;
            return item;
        }
    }
    return NULL;
}

guint
lrg_static_batch_add_mesh_item (LrgStaticBatch  *self,
                                const gfloat    *positions,
                                const gfloat    *normals,
                                const gfloat    *texcoords,
                                const guint8    *colors,
                                guint            n_vertices,
                                const guint32   *indices,
                                guint            n_indices,
                                const GrlMatrix *transform,
                                guint            material,
                                guint            layer,
                                GError         **error)
{
    Item *item = NULL;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);
    g_return_val_if_fail (error == NULL || *error == NULL, 0);

    if (n_vertices == 0)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "A batch item needs vertices");
        return 0;
    }
    if (!add_mesh_matrix (self, positions, normals, texcoords, colors, n_vertices, indices, n_indices,
                          matrix_from_grl (transform), material, layer, &item, error))
        return 0;
    item->id = ++self->next_item;
    g_ptr_array_add (self->items, item);
    /* the newest item merges last in a fresh merge too: append it to its
     * group's item chunks instead of re-merging the whole group */
    {
        Source source;

        source.positions = item->positions;
        source.normals = item->normals;
        source.texcoords = item->texcoords;
        source.colors = item->colors;
        self->merging_items = TRUE;
        merge (self, &source, item->n_vertices, item->indices, item->n_indices, item->mirror, material, layer);
        self->merging_items = FALSE;
    }
    return item->id;
}

gboolean
lrg_static_batch_remove_item (LrgStaticBatch *self,
                              guint           item)
{
    Item  *it;
    guint  index;
    guint  material;
    guint  layer;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);

    if ((it = find_item (self, item, &index)) == NULL)
        return FALSE;
    material = it->material;
    layer = it->layer;
    g_ptr_array_remove_index (self->items, index);
    remerge_group (self, material, layer);
    return TRUE;
}

gboolean
lrg_static_batch_set_item_visible (LrgStaticBatch *self,
                                   guint           item,
                                   gboolean        visible)
{
    Item *it;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);

    if ((it = find_item (self, item, NULL)) == NULL)
        return FALSE;
    visible = visible != FALSE;
    if (it->visible != visible)
    {
        it->visible = visible;
        remerge_group (self, it->material, it->layer);
    }
    return TRUE;
}

gboolean
lrg_static_batch_get_item_visible (LrgStaticBatch *self,
                                   guint           item)
{
    Item *it;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
    it = find_item (self, item, NULL);
    return it != NULL && it->visible;
}

guint
lrg_static_batch_get_item_count (LrgStaticBatch *self)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);
    return self->items->len;
}

/* ------------------------------------------------------------------------ */
/* Inspection                                                               */
/* ------------------------------------------------------------------------ */

static Chunk *
chunk_at (LrgStaticBatch *self,
          guint           chunk)
{
    return chunk < self->chunks->len ? g_ptr_array_index (self->chunks, chunk) : NULL;
}

guint
lrg_static_batch_get_chunk_count (LrgStaticBatch *self)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    return self->chunks->len;
}

guint
lrg_static_batch_get_vertex_count (LrgStaticBatch *self)
{
    guint total = 0;
    guint i;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    for (i = 0; i < self->chunks->len; i++)
        total += chunk_vertex_count (g_ptr_array_index (self->chunks, i));
    return total;
}

guint
lrg_static_batch_get_triangle_count (LrgStaticBatch *self)
{
    guint total = 0;
    guint i;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    for (i = 0; i < self->chunks->len; i++)
        total += ((Chunk *)g_ptr_array_index (self->chunks, i))->indices->len / 3;
    return total;
}

guint
lrg_static_batch_get_chunk_material (LrgStaticBatch *self,
                                     guint           chunk)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    entry = chunk_at (self, chunk);
    return entry != NULL ? entry->material : 0;
}

guint
lrg_static_batch_get_chunk_layer (LrgStaticBatch *self,
                                  guint           chunk)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    entry = chunk_at (self, chunk);
    return entry != NULL ? entry->layer : 0;
}

guint
lrg_static_batch_get_chunk_vertex_count (LrgStaticBatch *self,
                                         guint           chunk)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    entry = chunk_at (self, chunk);
    return entry != NULL ? chunk_vertex_count (entry) : 0;
}

guint
lrg_static_batch_get_chunk_index_count (LrgStaticBatch *self,
                                        guint           chunk)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);

    entry = chunk_at (self, chunk);
    return entry != NULL ? entry->indices->len : 0;
}

gboolean
lrg_static_batch_get_chunk_bounds (LrgStaticBatch *self,
                                   guint           chunk,
                                   gfloat         *min_x,
                                   gfloat         *min_y,
                                   gfloat         *min_z,
                                   gfloat         *max_x,
                                   gfloat         *max_y,
                                   gfloat         *max_z)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);

    entry = chunk_at (self, chunk);
    if (entry == NULL)
        return FALSE;
    if (min_x != NULL) *min_x = entry->min[0];
    if (min_y != NULL) *min_y = entry->min[1];
    if (min_z != NULL) *min_z = entry->min[2];
    if (max_x != NULL) *max_x = entry->max[0];
    if (max_y != NULL) *max_y = entry->max[1];
    if (max_z != NULL) *max_z = entry->max[2];
    return TRUE;
}

const gfloat *
lrg_static_batch_get_chunk_positions (LrgStaticBatch *self,
                                      guint           chunk,
                                      guint          *n_floats)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
    g_return_val_if_fail (n_floats != NULL, NULL);

    entry = chunk_at (self, chunk);
    *n_floats = entry != NULL ? entry->positions->len : 0;
    return entry != NULL ? (const gfloat *)entry->positions->data : NULL;
}

const gfloat *
lrg_static_batch_get_chunk_normals (LrgStaticBatch *self,
                                    guint           chunk,
                                    guint          *n_floats)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
    g_return_val_if_fail (n_floats != NULL, NULL);

    entry = chunk_at (self, chunk);
    *n_floats = entry != NULL ? entry->normals->len : 0;
    return entry != NULL ? (const gfloat *)entry->normals->data : NULL;
}

const guint8 *
lrg_static_batch_get_chunk_colors (LrgStaticBatch *self,
                                   guint           chunk,
                                   guint          *n_bytes)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
    g_return_val_if_fail (n_bytes != NULL, NULL);

    entry = chunk_at (self, chunk);
    *n_bytes = entry != NULL ? entry->colors->len : 0;
    return entry != NULL ? (const guint8 *)entry->colors->data : NULL;
}

const guint16 *
lrg_static_batch_get_chunk_indices (LrgStaticBatch *self,
                                    guint           chunk,
                                    guint          *n_indices)
{
    Chunk *entry;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
    g_return_val_if_fail (n_indices != NULL, NULL);

    entry = chunk_at (self, chunk);
    *n_indices = entry != NULL ? entry->indices->len : 0;
    return entry != NULL ? (const guint16 *)entry->indices->data : NULL;
}

/* ------------------------------------------------------------------------ */
/* Appearance                                                               */
/* ------------------------------------------------------------------------ */

void
lrg_static_batch_set_material_texture (LrgStaticBatch *self,
                                       guint           material,
                                       GrlTexture     *texture)
{
    MaterialTexture *entry;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));

    if (texture == NULL)
    {
        g_hash_table_remove (self->textures, GUINT_TO_POINTER (material));
        return;
    }
    entry = g_new0 (MaterialTexture, 1);
    entry->owned = g_object_ref (texture);
    entry->texture = *(Texture2D *)grl_texture_get_handle (texture);
    g_hash_table_replace (self->textures, GUINT_TO_POINTER (material), entry);
}

void
lrg_static_batch_set_material (LrgStaticBatch *self,
                               guint           material,
                               LrgMaterial    *asset)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (asset == NULL || LRG_IS_MATERIAL (asset));

    if (asset == NULL)
        g_hash_table_remove (self->assets, GUINT_TO_POINTER (material));
    else
        g_hash_table_replace (self->assets, GUINT_TO_POINTER (material), g_object_ref (asset));
}

LrgMaterial *
lrg_static_batch_get_material (LrgStaticBatch *self,
                               guint           material)
{
    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
    return g_hash_table_lookup (self->assets, GUINT_TO_POINTER (material));
}

void
lrg_static_batch_set_material_emission (LrgStaticBatch *self,
                                        guint           material,
                                        GrlTexture     *texture)
{
    MaterialTexture *entry;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));

    if (texture == NULL)
    {
        g_hash_table_remove (self->emissions, GUINT_TO_POINTER (material));
        return;
    }
    entry = g_new0 (MaterialTexture, 1);
    entry->owned = g_object_ref (texture);
    entry->texture = *(Texture2D *)grl_texture_get_handle (texture);
    g_hash_table_replace (self->emissions, GUINT_TO_POINTER (material), entry);
}

void
lrg_static_batch_set_material_emission_color (LrgStaticBatch *self,
                                              guint           material,
                                              const GrlColor *color,
                                              gfloat          strength)
{
    gfloat *own;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    if (color == NULL || !isfinite (strength) || strength <= 0.0f)
    {
        g_hash_table_remove (self->emission_colors, GUINT_TO_POINTER (material));
        return;
    }
    own = g_new (gfloat, 4);
    own[0] = (gfloat)color->r / 255.0f * strength;
    own[1] = (gfloat)color->g / 255.0f * strength;
    own[2] = (gfloat)color->b / 255.0f * strength;
    own[3] = 1.0f;
    g_hash_table_replace (self->emission_colors, GUINT_TO_POINTER (material), own);
}

gboolean
lrg_static_batch_get_material_emission_color (LrgStaticBatch *self,
                                              guint           material,
                                              gfloat         *out_rgb)
{
    const gfloat *own;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);

    own = g_hash_table_lookup (self->emission_colors, GUINT_TO_POINTER (material));
    if (own != NULL && out_rgb != NULL)
        memcpy (out_rgb, own, sizeof (gfloat) * 3);
    return own != NULL;
}

/* set_slot_map:
 * Shared body of the material-slot setters: stores (or removes) @texture
 * in @table for @material. */
static void
set_slot_map (GHashTable *table,
              guint       material,
              GrlTexture *texture)
{
    MaterialTexture *entry;

    if (texture == NULL)
    {
        g_hash_table_remove (table, GUINT_TO_POINTER (material));
        return;
    }
    entry = g_new0 (MaterialTexture, 1);
    entry->owned = g_object_ref (texture);
    entry->texture = *(Texture2D *)grl_texture_get_handle (texture);
    g_hash_table_replace (table, GUINT_TO_POINTER (material), entry);
}

void
lrg_static_batch_set_material_normal (LrgStaticBatch *self,
                                      guint           material,
                                      GrlTexture     *texture)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));
    set_slot_map (self->normals, material, texture);
}

void
lrg_static_batch_set_material_metallic (LrgStaticBatch *self,
                                       guint           material,
                                       GrlTexture     *texture)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));
    set_slot_map (self->metallics, material, texture);
}

void
lrg_static_batch_set_material_height (LrgStaticBatch *self,
                                      guint           material,
                                      GrlTexture     *texture)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));
    set_slot_map (self->heights, material, texture);
}

guint
lrg_static_batch_get_material_map_flags (LrgStaticBatch *self,
                                         guint           material)
{
    guint flags = 0;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), 0);
    if (g_hash_table_contains (self->normals, GUINT_TO_POINTER (material)))
        flags |= 1u;
    if (g_hash_table_contains (self->metallics, GUINT_TO_POINTER (material)))
        flags |= 2u;
    if (g_hash_table_contains (self->heights, GUINT_TO_POINTER (material)))
        flags |= 4u;
    return flags;
}

void
lrg_static_batch_set_layer_tint (LrgStaticBatch *self,
                                 guint           layer,
                                 const GrlColor *tint)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (layer < LRG_STATIC_BATCH_MAX_LAYERS);

    if (tint == NULL)
        self->tints[layer] = (Color) { 255, 255, 255, 255 };
    else
        self->tints[layer] = (Color) { tint->r, tint->g, tint->b, tint->a };
}

void
lrg_static_batch_set_shader (LrgStaticBatch *self,
                             GrlShader      *shader)
{
    g_return_if_fail (LRG_IS_STATIC_BATCH (self));
    g_return_if_fail (shader == NULL || GRL_IS_SHADER (shader));

    g_set_object (&self->shader, shader);
    /* a released program's id may come back for another one */
    self->loc_shader_id = 0;
}

/* ------------------------------------------------------------------------ */
/* GPU                                                                      */
/* ------------------------------------------------------------------------ */

/* Auxiliary streams are independent of the merging API: validate and copy
 * every component before invalidating existing GPU state. */
gboolean
lrg_static_batch_set_chunk_texcoords(
	LrgStaticBatch *self,
	guint chunk_index,
	guint channel,
	const gfloat *coordinates,
	guint n_coordinates,
	GError **error
)
{
	Chunk *chunk;
	GArray *candidate;
	guint i;

	g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (chunk_index >= self->chunks->len || channel < 1 || channel > 7 || coordinates == NULL) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		                     "Auxiliary UV stream requires an existing chunk and channel 1..7");
		return FALSE;
	}
	chunk = g_ptr_array_index (self->chunks, chunk_index);
	if (n_coordinates != chunk_vertex_count (chunk) * 2) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		                     "Auxiliary UV stream/chunk vertex counts differ");
		return FALSE;
	}
	for (i = 0; i < n_coordinates; i++) {
		if (!isfinite (coordinates[i]) || fabsf (coordinates[i]) > 1e9f) {
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			                     "Nonfinite or excessive auxiliary UV coordinate");
			return FALSE;
		}
	}
	candidate = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), n_coordinates);
	g_array_append_vals (candidate, coordinates, n_coordinates);
	chunk_unload_gpu (chunk);
	g_clear_pointer (&chunk->aux_uv[channel - 1], g_array_unref);
	chunk->aux_uv[channel - 1] = candidate;
	chunk->dirty = TRUE;
	return TRUE;
}

const gfloat *
lrg_static_batch_get_chunk_texcoords(
	LrgStaticBatch *self,
	guint chunk_index,
	guint channel,
	guint *n_coordinates
)
{
	Chunk *chunk;
	GArray *stream;
	g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), NULL);
	g_return_val_if_fail (n_coordinates != NULL, NULL);
	*n_coordinates = 0;
	if (chunk_index >= self->chunks->len || channel > 7)
		return NULL;
	chunk = g_ptr_array_index (self->chunks, chunk_index);
	stream = channel ? chunk->aux_uv[channel - 1] : chunk->texcoords;
	if (stream == NULL)
		return NULL;
	*n_coordinates = stream->len;
	return (const gfloat *)stream->data;
}

gboolean
lrg_static_batch_upload (LrgStaticBatch  *self,
                         GError         **error)
{
    guint i;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	/* Geometry may have grown after a stream was set. Reject stale lengths
	 * before uploading any chunk, including when no GL context exists. */
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *chunk = g_ptr_array_index (self->chunks, i);
		guint channel;

		for (channel = 0; channel < G_N_ELEMENTS (chunk->aux_uv); channel++)
		{
			if (chunk->aux_uv[channel] != NULL &&
			    chunk->aux_uv[channel]->len != chunk_vertex_count (chunk) * 2)
			{
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
				             "Chunk %u auxiliary UV channel %u has a stale vertex count",
				             i, channel + 1);
				return FALSE;
			}
		}
	}

    if (!IsWindowReady ())
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
                             "A graphics context is required to upload a static batch");
        return FALSE;
    }

    for (i = 0; i < self->chunks->len; i++)
    {
        Chunk *chunk = g_ptr_array_index (self->chunks, i);
        Mesh   mesh;

        if (chunk->uploaded && !chunk->dirty)
            continue;
        chunk_unload_gpu (chunk);

        /* raylib reads the borrowed CPU arrays during UploadMesh() only. */
        memset (&mesh, 0, sizeof mesh);
        mesh.vertexCount = (gint)chunk_vertex_count (chunk);
        mesh.triangleCount = (gint)(chunk->indices->len / 3);
        mesh.vertices = (gfloat *)chunk->positions->data;
        mesh.normals = (gfloat *)chunk->normals->data;
        mesh.texcoords = (gfloat *)chunk->texcoords->data;
        mesh.colors = (unsigned char *)chunk->colors->data;
        mesh.indices = (unsigned short *)chunk->indices->data;
        UploadMesh (&mesh, false);

        mesh.vertices = NULL;
        mesh.normals = NULL;
        mesh.texcoords = NULL;
        mesh.colors = NULL;
        mesh.indices = NULL;
        chunk->mesh = mesh;
        chunk->uploaded = TRUE;
        chunk->dirty = FALSE;
		{
			guint channel;

			/* Separate VBOs preserve the primary UV, normals and color slots. */
			for (channel = 0; channel < G_N_ELEMENTS (chunk->aux_uv); channel++)
			{
				guint location = channel == 0 ? 5 : channel + 7;

				if (chunk->aux_uv[channel] == NULL)
					continue;
				if (!chunk->mesh.vaoId || !rlEnableVertexArray (chunk->mesh.vaoId))
				{
					chunk_unload_gpu (chunk);
					g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
					                     "Auxiliary UV upload requires vertex array objects");
					return FALSE;
				}
				chunk->aux_vbo[channel] = rlLoadVertexBuffer (chunk->aux_uv[channel]->data,
					(gint)(chunk->aux_uv[channel]->len * sizeof (gfloat)), false);
				if (!chunk->aux_vbo[channel])
				{
					rlDisableVertexArray ();
					chunk_unload_gpu (chunk);
					g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
					                     "Cannot allocate auxiliary UV buffer");
					return FALSE;
				}
				rlEnableVertexBuffer (chunk->aux_vbo[channel]);
				rlSetVertexAttribute (location, 2, RL_FLOAT, false, 2 * sizeof (gfloat), 0);
				rlEnableVertexAttribute (location);
				rlDisableVertexBuffer ();
				rlDisableVertexArray ();
			}
		}
    }
    return TRUE;
}

gboolean
lrg_static_batch_is_uploaded (LrgStaticBatch *self)
{
    guint i;

    g_return_val_if_fail (LRG_IS_STATIC_BATCH (self), FALSE);

    for (i = 0; i < self->chunks->len; i++)
    {
        Chunk *chunk = g_ptr_array_index (self->chunks, i);

        if (!chunk->uploaded || chunk->dirty)
            return FALSE;
    }
    return TRUE;
}

void
lrg_static_batch_unload (LrgStaticBatch *self)
{
    guint i;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    for (i = 0; i < self->chunks->len; i++)
        chunk_unload_gpu (g_ptr_array_index (self->chunks, i));
    if (self->no_emission != 0 && IsWindowReady ())
        rlUnloadTexture (self->no_emission);
    self->no_emission = 0;
}

/* no_emission_texture:
 * A black 1x1 texture bound as the emission map of materials without
 * one. raylib leaves the last material slot active after DrawMesh(), so
 * later texture uploads bind into the emission unit; an explicit black
 * map keeps emissive shaders from reading whatever landed there. */
static Texture2D
no_emission_texture (LrgStaticBatch *self)
{
    Texture2D texture;

    if (self->no_emission == 0)
    {
        static const guint8 black[4] = { 0, 0, 0, 255 };

        self->no_emission = rlLoadTexture (black, 1, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    }
    memset (&texture, 0, sizeof texture);
    texture.id = self->no_emission;
    texture.width = 1;
    texture.height = 1;
    texture.mipmaps = 1;
    texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    return texture;
}

/* shader_locations:
 * The material-slot uniforms of @shader, looked up by name only when the
 * program changes. The batch holds a reference on its shader, so the id
 * cannot be reused for another program while it is cached. */
static void
shader_locations (LrgStaticBatch *self,
                  Shader          shader)
{
    if (self->loc_shader_id == shader.id)
        return;
    self->loc_shader_id = shader.id;
    self->loc_map_flags = GetShaderLocation (shader, "mapFlags");
    self->loc_emission_own = GetShaderLocation (shader, "emissionOwn");
}

/* draw_one:
 * DrawMesh() with a stack material: batch shader (or raylib's default),
 * the material texture (or raylib's white texture) and the layer tint. */
static void
draw_one (LrgStaticBatch *self,
          Chunk          *chunk)
{
    MaterialMap      maps[BATCH_MATERIAL_MAPS];
    Material         material;
    MaterialTexture *entry;
    Mesh             mesh;
    gint             flags;
    const gfloat    *own;
    LrgMaterial     *asset;

    if (!chunk->uploaded || chunk->indices->len == 0)
        return;

    /* raylib's DrawMesh() picks indexed drawing (and binds the element
     * buffer) only when Mesh.indices is non-NULL, and the stored mesh
     * keeps no CPU pointers so UnloadMesh() cannot free batch arrays.
     * Without this the GPU vertices were drawn as a plain triangle list
     * in vertex order, shredding every indexed mesh. On OpenGL 3.3+ the
     * pointer is only tested for NULL; the uploaded element buffer and
     * the triangle count from upload time are what gets drawn. */
    mesh = chunk->mesh;
    mesh.indices = (unsigned short *)chunk->indices->data;

    memset (maps, 0, sizeof maps);
    memset (&material, 0, sizeof material);
    if (self->shader != NULL)
        material.shader = *(Shader *)grl_shader_get_handle (self->shader);
    else
    {
        material.shader.id = rlGetShaderIdDefault ();
        material.shader.locs = rlGetShaderLocsDefault ();
    }

    /* A bound LrgMaterial (0.9.0) decides everything for its id: the
     * contract uniforms, the maps DrawMesh() binds (the same units) and
     * the render state; the layer tint multiplies its base colour. */
    asset = g_hash_table_lookup (self->assets, GUINT_TO_POINTER (chunk->material));
    if (asset != NULL)
    {
        Color tint = self->tints[chunk->layer];

        if (self->shader != NULL)
            lrg_material_apply (asset, material.shader.id);
        lrg_material_fill_raylib_maps (asset, maps);
        maps[MATERIAL_MAP_ALBEDO].color.r = (unsigned char)((maps[MATERIAL_MAP_ALBEDO].color.r * tint.r) / 255);
        maps[MATERIAL_MAP_ALBEDO].color.g = (unsigned char)((maps[MATERIAL_MAP_ALBEDO].color.g * tint.g) / 255);
        maps[MATERIAL_MAP_ALBEDO].color.b = (unsigned char)((maps[MATERIAL_MAP_ALBEDO].color.b * tint.b) / 255);
        maps[MATERIAL_MAP_ALBEDO].color.a = (unsigned char)((maps[MATERIAL_MAP_ALBEDO].color.a * tint.a) / 255);
        material.maps = maps;
        lrg_material_apply_state (asset);
        DrawMesh (mesh, material, matrix_identity ());
        lrg_material_restore_state (asset);
        if (self->shader != NULL)
            lrg_material_reset_uniforms (material.shader.id);
        return;
    }
    entry = g_hash_table_lookup (self->textures, GUINT_TO_POINTER (chunk->material));
    if (entry != NULL)
        maps[MATERIAL_MAP_ALBEDO].texture = entry->texture;
    else
    {
        maps[MATERIAL_MAP_ALBEDO].texture.id = rlGetTextureIdDefault ();
        maps[MATERIAL_MAP_ALBEDO].texture.width = 1;
        maps[MATERIAL_MAP_ALBEDO].texture.height = 1;
        maps[MATERIAL_MAP_ALBEDO].texture.mipmaps = 1;
        maps[MATERIAL_MAP_ALBEDO].texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    }
    maps[MATERIAL_MAP_ALBEDO].color = self->tints[chunk->layer];
    entry = g_hash_table_lookup (self->emissions, GUINT_TO_POINTER (chunk->material));
    own = self->shader != NULL
        ? g_hash_table_lookup (self->emission_colors, GUINT_TO_POINTER (chunk->material)) : NULL;
    if (entry != NULL)
        maps[MATERIAL_MAP_EMISSION].texture = entry->texture;
    else if (own != NULL)
    {
        /* an own colour without a map glows evenly: raylib's white texture */
        maps[MATERIAL_MAP_EMISSION].texture.id = rlGetTextureIdDefault ();
        maps[MATERIAL_MAP_EMISSION].texture.width = 1;
        maps[MATERIAL_MAP_EMISSION].texture.height = 1;
        maps[MATERIAL_MAP_EMISSION].texture.mipmaps = 1;
        maps[MATERIAL_MAP_EMISSION].texture.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    }
    else if (self->shader != NULL)
        maps[MATERIAL_MAP_EMISSION].texture = no_emission_texture (self);
    /* material slots: bound (and the shader told) only for a material
     * that has maps, so every other draw pays nothing */
    flags = 0;
    if (self->shader != NULL && g_hash_table_size (self->normals)
        + g_hash_table_size (self->metallics) + g_hash_table_size (self->heights) > 0)
    {
        gpointer key = GUINT_TO_POINTER (chunk->material);

        entry = g_hash_table_lookup (self->normals, key);
        if (entry != NULL)
        {
            maps[MATERIAL_MAP_NORMAL].texture = entry->texture;
            flags |= 1;
        }
        entry = g_hash_table_lookup (self->metallics, key);
        if (entry != NULL)
        {
            maps[MATERIAL_MAP_METALNESS].texture = entry->texture;
            flags |= 2;
        }
        entry = g_hash_table_lookup (self->heights, key);
        if (entry != NULL)
        {
            maps[MATERIAL_MAP_HEIGHT].texture = entry->texture;
            flags |= 4;
        }
        if (flags != 0)
        {
            shader_locations (self, material.shader);
            SetShaderValue (material.shader, self->loc_map_flags, &flags, SHADER_UNIFORM_INT);
        }
    }
    material.maps = maps;
    /* an own emission colour (glTF emissiveFactor) replaces the shared one
     * for this draw only */
    if (own != NULL)
    {
        shader_locations (self, material.shader);
        SetShaderValue (material.shader, self->loc_emission_own, own, SHADER_UNIFORM_VEC4);
    }

    DrawMesh (mesh, material, matrix_identity ());
    if (own != NULL)
    {
        static const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

        SetShaderValue (material.shader, self->loc_emission_own, none, SHADER_UNIFORM_VEC4);
    }
    if (flags != 0)
    {
        gint off = 0;

        SetShaderValue (material.shader, self->loc_map_flags, &off, SHADER_UNIFORM_INT);
    }
}

void
lrg_static_batch_draw (LrgStaticBatch *self,
                       guint32         layer_mask)
{
    LrgDrawFrustum frustum;
    gboolean       cull;
    guint          i;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    /* Chunks hold world-space vertices drawn with an identity model
     * matrix, so their boxes are tested against the live rlgl matrices
     * as they are: the camera's in the main pass, the light's in a
     * shadow pass. A chunk wholly outside draws no pixel. */
    cull = lrg_draw_cull_frustum_current (&frustum);

    /* Chunk layers are render layers: the caller's mask is narrowed by
     * the active cull mask (the begun camera's, or a shadow pass's
     * caster mask), so a layer hidden there draws nothing. */
    layer_mask &= lrg_render_layers_get_active_mask ();
    if (layer_mask == 0)
        return;
    for (i = 0; i < self->chunks->len; i++)
    {
        Chunk *chunk = g_ptr_array_index (self->chunks, i);

        if (((layer_mask >> chunk->layer) & 1u) == 0)
            continue;
        if (cull && chunk->indices->len > 0
            && !lrg_draw_cull_frustum_box_visible (&frustum, chunk->min, chunk->max))
            continue;
        draw_one (self, chunk);
    }
}

void
lrg_static_batch_draw_chunk (LrgStaticBatch *self,
                             guint           chunk)
{
    Chunk *entry;

    g_return_if_fail (LRG_IS_STATIC_BATCH (self));

    entry = chunk_at (self, chunk);
    /* A chunk on a layer outside the active cull mask is skipped. */
    if (entry != NULL && lrg_render_layers_is_visible (entry->layer))
        draw_one (self, entry);
}
