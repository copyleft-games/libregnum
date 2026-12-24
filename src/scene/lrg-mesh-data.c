/* lrg-mesh-data.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData storage: vertex attributes, named layers, triangles,
 * polygon faces, submeshes and material slots.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-data.h"
#include "lrg-mesh-data-private.h"

G_DEFINE_BOXED_TYPE (LrgMeshData, lrg_mesh_data,
                     lrg_mesh_data_copy, lrg_mesh_data_free)

G_DEFINE_QUARK (lrg-mesh-data-error-quark, lrg_mesh_data_error)

GType
lrg_mesh_data_error_get_type (void)
{
    static gsize type_id = 0;
    static const GEnumValue values[] = {
        { LRG_MESH_DATA_ERROR_EMPTY, "LRG_MESH_DATA_ERROR_EMPTY", "empty" },
        { LRG_MESH_DATA_ERROR_INVALID, "LRG_MESH_DATA_ERROR_INVALID", "invalid" },
        { LRG_MESH_DATA_ERROR_LIMIT, "LRG_MESH_DATA_ERROR_LIMIT", "limit" },
        { LRG_MESH_DATA_ERROR_MISSING, "LRG_MESH_DATA_ERROR_MISSING", "missing" },
        { LRG_MESH_DATA_ERROR_NO_GPU, "LRG_MESH_DATA_ERROR_NO_GPU", "no-gpu" },
        { 0, NULL, NULL }
    };

    if (g_once_init_enter (&type_id))
    {
        GType id = g_enum_register_static (g_intern_static_string ("LrgMeshDataError"), values);

        g_once_init_leave (&type_id, id);
    }
    return (GType) type_id;
}

GType
lrg_mesh_attribute_get_type (void)
{
    static gsize type_id = 0;
    static const GEnumValue values[] = {
        { LRG_MESH_ATTRIBUTE_POSITION, "LRG_MESH_ATTRIBUTE_POSITION", "position" },
        { LRG_MESH_ATTRIBUTE_NORMAL, "LRG_MESH_ATTRIBUTE_NORMAL", "normal" },
        { LRG_MESH_ATTRIBUTE_UV, "LRG_MESH_ATTRIBUTE_UV", "uv" },
        { LRG_MESH_ATTRIBUTE_UV2, "LRG_MESH_ATTRIBUTE_UV2", "uv2" },
        { LRG_MESH_ATTRIBUTE_COLOR, "LRG_MESH_ATTRIBUTE_COLOR", "color" },
        { LRG_MESH_ATTRIBUTE_TANGENT, "LRG_MESH_ATTRIBUTE_TANGENT", "tangent" },
        { LRG_MESH_ATTRIBUTE_JOINTS, "LRG_MESH_ATTRIBUTE_JOINTS", "joints" },
        { LRG_MESH_ATTRIBUTE_WEIGHTS, "LRG_MESH_ATTRIBUTE_WEIGHTS", "weights" },
        { 0, NULL, NULL }
    };

    if (g_once_init_enter (&type_id))
    {
        GType id = g_enum_register_static (g_intern_static_string ("LrgMeshAttribute"), values);

        g_once_init_leave (&type_id, id);
    }
    return (GType) type_id;
}

/* ==========================================================================
 * Attribute table
 * ========================================================================== */

/* Values per vertex, in LrgMeshAttribute order. */
static const guint attribute_components[LRG_MESH_N_ATTRIBUTES] = { 3, 3, 2, 2, 4, 4, 4, 4 };

/* Default of the float attributes. */
static const gfloat attribute_defaults[LRG_MESH_N_ATTRIBUTES][4] = {
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 1.0f, 1.0f, 1.0f, 1.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 1.0f, 0.0f, 0.0f, 0.0f }
};

static gboolean
attribute_is_valid (LrgMeshAttribute attribute)
{
    return (guint) attribute < LRG_MESH_N_ATTRIBUTES;
}

guint
_lrg_mesh_attribute_components (LrgMeshAttribute attribute)
{
    return attribute_components[attribute];
}

gsize
_lrg_mesh_attribute_stride (LrgMeshAttribute attribute)
{
    if (attribute == LRG_MESH_ATTRIBUTE_JOINTS)
        return 4 * sizeof (guint16);
    return attribute_components[attribute] * sizeof (gfloat);
}

/* Writes the default of @attribute to the vertices [from, to). */
static void
fill_attribute (gpointer         data,
                LrgMeshAttribute attribute,
                guint            from,
                guint            to)
{
    gsize   stride = _lrg_mesh_attribute_stride (attribute);
    guint8 *bytes = (guint8 *) data;
    guint   i;

    if (from >= to)
        return;
    if (attribute == LRG_MESH_ATTRIBUTE_JOINTS)
    {
        memset (bytes + from * stride, 0, (gsize) (to - from) * stride);
        return;
    }
    for (i = from; i < to; i++)
        memcpy (bytes + i * stride, attribute_defaults[attribute], stride);
}

static void
fill_layer (LrgMeshLayer *layer,
            guint         from,
            guint         to)
{
    gsize i;

    for (i = (gsize) from * layer->n_components; i < (gsize) to * layer->n_components; i++)
        layer->data[i] = layer->default_value;
}

/* ==========================================================================
 * Vertex storage
 * ========================================================================== */

static void
layer_free (gpointer data)
{
    LrgMeshLayer *layer = (LrgMeshLayer *) data;

    g_free (layer->name);
    g_free (layer->data);
    g_free (layer);
}

void
_lrg_mesh_submesh_clear (gpointer data)
{
    LrgMeshSubmesh *submesh = (LrgMeshSubmesh *) data;

    g_free (submesh->name);
}

/* Array allocation for @n vertices; never NULL, so presence is a pointer. */
static gpointer
alloc_vertices (gsize n,
                gsize stride)
{
    return g_malloc_n (MAX (n, 1), stride);
}

static void
set_vertex_capacity (LrgMeshData *self,
                     guint        capacity)
{
    guint i;

    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
        if (self->attrs[i] != NULL)
            self->attrs[i] = g_realloc_n (self->attrs[i], MAX (capacity, 1),
                                          _lrg_mesh_attribute_stride ((LrgMeshAttribute) i));
    for (i = 0; i < self->layers->len; i++)
    {
        LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->layers, i);

        layer->data = g_realloc_n (layer->data, MAX (capacity, 1),
                                   layer->n_components * sizeof (gfloat));
    }
    self->cap_vertices = capacity;
}

void
_lrg_mesh_data_resize_vertices (LrgMeshData *self,
                                guint        n_vertices)
{
    guint old = self->n_vertices;
    guint i;

    if (n_vertices > self->cap_vertices)
    {
        guint64 want = MAX ((guint64) self->cap_vertices * 2, 16);

        want = MIN (MAX (want, n_vertices), G_MAXUINT32);
        set_vertex_capacity (self, (guint) want);
    }
    self->n_vertices = n_vertices;
    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
        if (self->attrs[i] != NULL)
            fill_attribute (self->attrs[i], (LrgMeshAttribute) i, old, n_vertices);
    for (i = 0; i < self->layers->len; i++)
        fill_layer ((LrgMeshLayer *) g_ptr_array_index (self->layers, i), old, n_vertices);
}

gpointer
_lrg_mesh_data_ensure_attribute (LrgMeshData      *self,
                                 LrgMeshAttribute  attribute)
{
    if (self->attrs[attribute] == NULL)
    {
        self->attrs[attribute] = alloc_vertices (self->cap_vertices,
                                                 _lrg_mesh_attribute_stride (attribute));
        fill_attribute (self->attrs[attribute], attribute, 0, self->n_vertices);
    }
    return self->attrs[attribute];
}

/* new[i] = old[source[i]] for one array; returns the new array. */
static gpointer
gather (const void    *data,
        gsize          stride,
        const guint32 *source,
        guint          n)
{
    guint8       *out = (guint8 *) alloc_vertices (n, stride);
    const guint8 *in = (const guint8 *) data;
    gsize         i;

    for (i = 0; i < n; i++)
        memcpy (out + i * stride, in + (gsize) source[i] * stride, stride);
    return out;
}

void
_lrg_mesh_data_gather_vertices (LrgMeshData   *self,
                                const guint32 *source,
                                guint          n_vertices)
{
    guint i;

    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
    {
        gpointer old = self->attrs[i];

        if (old == NULL)
            continue;
        self->attrs[i] = gather (old, _lrg_mesh_attribute_stride ((LrgMeshAttribute) i),
                                 source, n_vertices);
        g_free (old);
    }
    for (i = 0; i < self->layers->len; i++)
    {
        LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->layers, i);
        gfloat       *old = layer->data;

        layer->data = (gfloat *) gather (old, layer->n_components * sizeof (gfloat),
                                         source, n_vertices);
        g_free (old);
    }
    self->n_vertices = n_vertices;
    self->cap_vertices = n_vertices;
}

void
_lrg_mesh_data_duplicate_vertices (LrgMeshData   *self,
                                   const guint32 *source,
                                   guint          n_added)
{
    guint first = self->n_vertices;
    guint i;
    gsize k;

    if (n_added == 0)
        return;
    _lrg_mesh_data_resize_vertices (self, first + n_added);
    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
    {
        gsize   stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
        guint8 *data = (guint8 *) self->attrs[i];

        if (data == NULL)
            continue;
        for (k = 0; k < n_added; k++)
            memcpy (data + (first + k) * stride, data + (gsize) source[k] * stride, stride);
    }
    for (i = 0; i < self->layers->len; i++)
    {
        LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->layers, i);
        gsize         n = layer->n_components;

        for (k = 0; k < n_added; k++)
            memcpy (layer->data + (first + k) * n, layer->data + (gsize) source[k] * n,
                    n * sizeof (gfloat));
    }
}

/* ==========================================================================
 * Index storage
 * ========================================================================== */

static void
reserve_indices (LrgMeshData *self,
                 gsize        n)
{
    if (n <= self->cap_indices)
        return;
    self->cap_indices = MAX (n, MAX (self->cap_indices * 2, 48));
    self->indices = g_renew (guint32, self->indices, self->cap_indices);
}

/* Drops the face list, authored or generated. */
static void
clear_faces (LrgMeshData *self)
{
    g_clear_pointer (&self->faces, g_free);
    self->n_faces = 0;
    self->total_face_indices = 0;
}

void
_lrg_mesh_data_drop_faces (LrgMeshData *self)
{
    clear_faces (self);
    if (self->faces_authored)
    {
        /* the fans had the flag applied already */
        self->faces_authored = FALSE;
        self->reverse_winding = FALSE;
    }
}

/* Rebuilds the triangle list as the fans of the authored polygons.
 * Malformed input (a count running past the end) stops the walk. */
static void
triangulate_faces (LrgMeshData *self)
{
    guint pos = 0;
    guint f;

    self->n_indices = 0;
    for (f = 0; f < self->n_faces && pos < self->total_face_indices; f++)
    {
        gint        n = self->faces[pos];
        const gint *v = self->faces + pos + 1;
        gint        k;

        if (n < 0 || (guint) n > self->total_face_indices - pos - 1)
            break;
        for (k = 1; k + 1 < n; k++)
        {
            guint32 *out;

            reserve_indices (self, self->n_indices + 3);
            out = self->indices + self->n_indices;
            out[0] = (guint32) v[0];
            out[1] = (guint32) (self->reverse_winding ? v[k + 1] : v[k]);
            out[2] = (guint32) (self->reverse_winding ? v[k] : v[k + 1]);
            self->n_indices += 3;
        }
        pos += (guint) n + 1;
    }
}

gsize
_lrg_mesh_data_find_bad_index (const LrgMeshData *self)
{
    gsize i;

    for (i = 0; i < self->n_indices; i++)
        if (self->indices[i] >= self->n_vertices)
            break;
    return i;
}

gboolean
_lrg_mesh_data_check_indices (const LrgMeshData  *self,
                              const gchar        *function,
                              GError            **error)
{
    gsize bad = _lrg_mesh_data_find_bad_index (self);

    if (bad == self->n_indices)
        return TRUE;
    g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
                 "Triangle %" G_GSIZE_FORMAT " uses vertex %u of %u",
                 bad / 3, self->indices[bad], self->n_vertices);
    if (function != NULL)
        g_warning ("%s: triangle %" G_GSIZE_FORMAT " uses vertex %u of %u",
                   function, bad / 3, self->indices[bad], self->n_vertices);
    return FALSE;
}

/* ==========================================================================
 * Constructors
 * ========================================================================== */

LrgMeshData *
lrg_mesh_data_new (void)
{
    LrgMeshData *self;

    self = g_new0 (LrgMeshData, 1);
    self->attrs[LRG_MESH_ATTRIBUTE_POSITION] = alloc_vertices (0, 3 * sizeof (gfloat));
    self->layers = g_ptr_array_new_with_free_func (layer_free);
    self->slots = g_ptr_array_new_with_free_func (g_free);

    return self;
}

LrgMeshData *
lrg_mesh_data_new_from_triangles (const gfloat   *positions,
                                  gsize           n_floats,
                                  const guint32  *indices,
                                  gsize           n_indices,
                                  GError        **error)
{
    g_autoptr(LrgMeshData) self = NULL;
    gsize                  i;

    g_return_val_if_fail (positions != NULL || n_floats == 0, NULL);

    self = lrg_mesh_data_new ();
    if (n_floats % 3 != 0 || n_floats / 3 > G_MAXINT32 || n_indices % 3 != 0 ||
        (indices == NULL && n_floats % 9 != 0))
    {
        g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
                     "%" G_GSIZE_FORMAT " floats and %" G_GSIZE_FORMAT
                     " indices do not make triangles", n_floats, n_indices);
        return NULL;
    }
    lrg_mesh_data_set_positions (self, positions, n_floats);
    if (indices != NULL)
    {
        self->n_indices = n_indices;
        reserve_indices (self, n_indices);
        if (n_indices > 0)
            memcpy (self->indices, indices, n_indices * sizeof (guint32));
        if (!_lrg_mesh_data_check_indices (self, NULL, error))
            return NULL;
    }
    else
    {
        self->n_indices = self->n_vertices;
        reserve_indices (self, self->n_indices);
        for (i = 0; i < self->n_indices; i++)
            self->indices[i] = (guint32) i;
    }
    return g_steal_pointer (&self);
}

LrgMeshData *
lrg_mesh_data_copy (const LrgMeshData *self)
{
    LrgMeshData *copy;
    guint        i;

    g_return_val_if_fail (self != NULL, NULL);

    copy = lrg_mesh_data_new ();
    copy->n_vertices = self->n_vertices;
    copy->cap_vertices = self->n_vertices;
    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
    {
        gsize stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);

        if (self->attrs[i] == NULL)
            continue;
        g_free (copy->attrs[i]);
        copy->attrs[i] = alloc_vertices (self->n_vertices, stride);
        memcpy (copy->attrs[i], self->attrs[i], self->n_vertices * stride);
    }
    for (i = 0; i < self->layers->len; i++)
    {
        const LrgMeshLayer *from = (const LrgMeshLayer *) g_ptr_array_index (self->layers, i);
        LrgMeshLayer       *to = g_new0 (LrgMeshLayer, 1);
        gsize               stride = from->n_components * sizeof (gfloat);

        to->name = g_strdup (from->name);
        to->n_components = from->n_components;
        to->default_value = from->default_value;
        to->data = (gfloat *) alloc_vertices (self->n_vertices, stride);
        memcpy (to->data, from->data, self->n_vertices * stride);
        g_ptr_array_add (copy->layers, to);
    }

    if (self->n_indices > 0)
    {
        copy->indices = (guint32 *) g_memdup2 (self->indices, self->n_indices * sizeof (guint32));
        copy->n_indices = self->n_indices;
        copy->cap_indices = self->n_indices;
    }
    if (self->submeshes != NULL)
    {
        copy->submeshes = g_array_sized_new (FALSE, TRUE, sizeof (LrgMeshSubmesh),
                                             self->submeshes->len);
        g_array_set_clear_func (copy->submeshes, _lrg_mesh_submesh_clear);
        for (i = 0; i < self->submeshes->len; i++)
        {
            LrgMeshSubmesh submesh = g_array_index (self->submeshes, LrgMeshSubmesh, i);

            submesh.name = g_strdup (submesh.name);
            g_array_append_val (copy->submeshes, submesh);
        }
    }
    for (i = 0; i < self->slots->len; i++)
        g_ptr_array_add (copy->slots,
                         g_strdup ((const gchar *) g_ptr_array_index (self->slots, i)));

    if (self->faces_authored)
    {
        copy->faces = (gint *) g_memdup2 (self->faces, self->total_face_indices * sizeof (gint));
        copy->n_faces = self->n_faces;
        copy->total_face_indices = self->total_face_indices;
        copy->faces_authored = TRUE;
    }
    copy->smooth = self->smooth;
    copy->reverse_winding = self->reverse_winding;

    return copy;
}

void
lrg_mesh_data_free (LrgMeshData *self)
{
    guint i;

    if (self == NULL)
        return;

    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
        g_free (self->attrs[i]);
    g_ptr_array_unref (self->layers);
    g_ptr_array_unref (self->slots);
    g_clear_pointer (&self->submeshes, g_array_unref);
    g_free (self->indices);
    g_free (self->faces);
    g_free (self);
}

/* Drops every attribute but the positions, and the layers. */
static void
drop_attributes (LrgMeshData *self)
{
    guint i;

    for (i = 1; i < LRG_MESH_N_ATTRIBUTES; i++)
        g_clear_pointer (&self->attrs[i], g_free);
    g_ptr_array_set_size (self->layers, 0);
}

void
lrg_mesh_data_clear (LrgMeshData *self)
{
    g_return_if_fail (self != NULL);

    drop_attributes (self);
    self->n_vertices = 0;
    self->n_indices = 0;
    _lrg_mesh_data_drop_faces (self);
    lrg_mesh_data_clear_submeshes (self);
}

/* ==========================================================================
 * Vertex Data
 * ========================================================================== */

void
lrg_mesh_data_set_vertices (LrgMeshData  *self,
                            const gfloat *vertices,
                            guint         n_vertices)
{
    gpointer fresh;

    g_return_if_fail (self != NULL);

    if (vertices == NULL)
        n_vertices = 0;
    if (n_vertices == self->n_vertices)
    {
        if (n_vertices > 0)
            memmove (self->attrs[LRG_MESH_ATTRIBUTE_POSITION], vertices,
                     (gsize) n_vertices * 3 * sizeof (gfloat));
        return;
    }

    /* copied before the old array goes: @vertices may point into it */
    fresh = alloc_vertices (n_vertices, 3 * sizeof (gfloat));
    if (n_vertices > 0)
        memcpy (fresh, vertices, (gsize) n_vertices * 3 * sizeof (gfloat));
    drop_attributes (self);
    g_free (self->attrs[LRG_MESH_ATTRIBUTE_POSITION]);
    self->attrs[LRG_MESH_ATTRIBUTE_POSITION] = fresh;
    self->n_vertices = n_vertices;
    self->cap_vertices = n_vertices;
}

const gfloat *
lrg_mesh_data_get_vertices (const LrgMeshData *self,
                            guint             *n_vertices)
{
    g_return_val_if_fail (self != NULL, NULL);

    if (n_vertices != NULL)
        *n_vertices = self->n_vertices;

    if (self->n_vertices == 0)
        return NULL;
    return (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION];
}

guint
lrg_mesh_data_get_n_vertices (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    return self->n_vertices;
}

/* ==========================================================================
 * Face Data
 * ========================================================================== */

void
lrg_mesh_data_set_faces (LrgMeshData *self,
                         const gint  *faces,
                         guint        n_faces,
                         guint        total_indices)
{
    gint *copy = NULL;

    g_return_if_fail (self != NULL);

    if (faces != NULL && total_indices > 0)
        copy = (gint *) g_memdup2 (faces, total_indices * sizeof (gint));

    clear_faces (self);
    g_clear_pointer (&self->submeshes, g_array_unref);
    self->n_indices = 0;
    self->faces_authored = FALSE;
    if (copy != NULL)
    {
        self->faces = copy;
        self->n_faces = n_faces;
        self->total_face_indices = total_indices;
        self->faces_authored = TRUE;
        triangulate_faces (self);
    }
}

const gint *
lrg_mesh_data_get_faces (const LrgMeshData *self,
                         guint             *n_faces,
                         guint             *total_indices)
{
    g_return_val_if_fail (self != NULL, NULL);

    /* A triangle mesh seen as polygons: built once per edit.  The faces
     * read backwards when the flag is set, so that fanning them with the
     * flag gives the triangle list. */
    if (self->faces == NULL && self->n_indices > 0)
    {
        LrgMeshData *cache = (LrgMeshData *) self;
        gint        *out;
        gsize        t;

        out = g_new (gint, self->n_indices / 3 * 4);
        for (t = 0; t < self->n_indices / 3; t++)
        {
            const guint32 *tri = self->indices + t * 3;

            out[t * 4] = 3;
            out[t * 4 + 1] = (gint) tri[0];
            out[t * 4 + 2] = (gint) tri[self->reverse_winding ? 2 : 1];
            out[t * 4 + 3] = (gint) tri[self->reverse_winding ? 1 : 2];
        }
        cache->faces = out;
        cache->n_faces = (guint) (self->n_indices / 3);
        cache->total_face_indices = (guint) (self->n_indices / 3 * 4);
    }

    if (n_faces != NULL)
        *n_faces = self->n_faces;

    if (total_indices != NULL)
        *total_indices = self->total_face_indices;

    return self->faces;
}

guint
lrg_mesh_data_get_n_faces (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    return self->faces_authored ? self->n_faces : (guint) (self->n_indices / 3);
}

/* ==========================================================================
 * Shading
 * ========================================================================== */

void
lrg_mesh_data_set_smooth (LrgMeshData *self,
                          gboolean     smooth)
{
    g_return_if_fail (self != NULL);

    self->smooth = smooth;
}

gboolean
lrg_mesh_data_get_smooth (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, FALSE);

    return self->smooth;
}

/* ==========================================================================
 * Utility
 * ========================================================================== */

gboolean
lrg_mesh_data_is_empty (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, TRUE);

    return (self->n_vertices == 0 || lrg_mesh_data_get_n_faces (self) == 0);
}

/* ==========================================================================
 * Face Winding
 * ========================================================================== */

void
lrg_mesh_data_set_reverse_winding (LrgMeshData *self,
                                   gboolean     reverse)
{
    g_return_if_fail (self != NULL);

    if (!self->reverse_winding == !reverse)
        return;
    self->reverse_winding = reverse;
    if (self->faces_authored)
    {
        gsize t;

        /* in place, so submeshes given to a polygon mesh stay */
        for (t = 0; t + 2 < self->n_indices; t += 3)
        {
            guint32 tmp = self->indices[t + 1];

            self->indices[t + 1] = self->indices[t + 2];
            self->indices[t + 2] = tmp;
        }
    }
    else
        clear_faces (self);
}

gboolean
lrg_mesh_data_get_reverse_winding (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, FALSE);

    return self->reverse_winding;
}

/* ==========================================================================
 * Attributes in bulk
 * ========================================================================== */

gboolean
lrg_mesh_data_has_attribute (const LrgMeshData *self,
                             LrgMeshAttribute   attribute)
{
    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (attribute_is_valid (attribute), FALSE);

    return self->attrs[attribute] != NULL;
}

void
lrg_mesh_data_remove_attribute (LrgMeshData      *self,
                                LrgMeshAttribute  attribute)
{
    g_return_if_fail (self != NULL);
    g_return_if_fail (attribute_is_valid (attribute));
    g_return_if_fail (attribute != LRG_MESH_ATTRIBUTE_POSITION);

    g_clear_pointer (&self->attrs[attribute], g_free);
}

/* The getters: values and their number, NULL and 0 when absent. */
static gconstpointer
get_attribute (const LrgMeshData *self,
               LrgMeshAttribute   attribute,
               gsize             *n_values)
{
    gboolean present = self->attrs[attribute] != NULL && self->n_vertices > 0;

    if (n_values != NULL)
        *n_values = present ? (gsize) self->n_vertices * attribute_components[attribute] : 0;
    return present ? self->attrs[attribute] : NULL;
}

static gboolean
set_attribute (LrgMeshData      *self,
               LrgMeshAttribute  attribute,
               gconstpointer     values,
               gsize             n_values)
{
    if (values == NULL)
    {
        g_clear_pointer (&self->attrs[attribute], g_free);
        return TRUE;
    }
    if (n_values != (gsize) self->n_vertices * attribute_components[attribute])
        return FALSE;
    if (self->attrs[attribute] == NULL)
        self->attrs[attribute] = alloc_vertices (self->cap_vertices,
                                                 _lrg_mesh_attribute_stride (attribute));
    memmove (self->attrs[attribute], values,
             self->n_vertices * _lrg_mesh_attribute_stride (attribute));
    return TRUE;
}

const gfloat *
lrg_mesh_data_get_positions (const LrgMeshData *self,
                             gsize             *n_floats)
{
    g_return_val_if_fail (self != NULL, NULL);

    return (const gfloat *) get_attribute (self, LRG_MESH_ATTRIBUTE_POSITION, n_floats);
}

gboolean
lrg_mesh_data_set_positions (LrgMeshData  *self,
                             const gfloat *positions,
                             gsize         n_floats)
{
    g_return_val_if_fail (self != NULL, FALSE);

    if (positions == NULL)
        n_floats = 0;
    if (n_floats % 3 != 0 || n_floats / 3 > G_MAXINT32)
        return FALSE;
    lrg_mesh_data_set_vertices (self, positions, (guint) (n_floats / 3));
    return TRUE;
}

/* Typed accessors of one optional attribute. */
#define DEFINE_ATTRIBUTE(name, ATTRIBUTE, ctype)                                      \
const ctype *                                                                         \
lrg_mesh_data_get_##name (const LrgMeshData *self,                                    \
                          gsize             *n_values)                                \
{                                                                                     \
    g_return_val_if_fail (self != NULL, NULL);                                        \
                                                                                      \
    return (const ctype *) get_attribute (self, LRG_MESH_ATTRIBUTE_##ATTRIBUTE,       \
                                          n_values);                                  \
}                                                                                     \
                                                                                      \
gboolean                                                                              \
lrg_mesh_data_set_##name (LrgMeshData *self,                                          \
                          const ctype *values,                                        \
                          gsize        n_values)                                      \
{                                                                                     \
    g_return_val_if_fail (self != NULL, FALSE);                                       \
                                                                                      \
    return set_attribute (self, LRG_MESH_ATTRIBUTE_##ATTRIBUTE, values, n_values);    \
}                                                                                     \
                                                                                      \
ctype *                                                                               \
lrg_mesh_data_edit_##name (LrgMeshData *self)                                         \
{                                                                                     \
    g_return_val_if_fail (self != NULL, NULL);                                        \
                                                                                      \
    if (self->n_vertices == 0)                                                        \
        return NULL;                                                                  \
    return (ctype *) _lrg_mesh_data_ensure_attribute (self,                           \
                                                      LRG_MESH_ATTRIBUTE_##ATTRIBUTE); \
}

DEFINE_ATTRIBUTE (normals, NORMAL, gfloat)
DEFINE_ATTRIBUTE (uvs, UV, gfloat)
DEFINE_ATTRIBUTE (uv2, UV2, gfloat)
DEFINE_ATTRIBUTE (colors, COLOR, gfloat)
DEFINE_ATTRIBUTE (tangents, TANGENT, gfloat)
DEFINE_ATTRIBUTE (joints, JOINTS, guint16)
DEFINE_ATTRIBUTE (weights, WEIGHTS, gfloat)

gfloat *
lrg_mesh_data_edit_positions (LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, NULL);

    if (self->n_vertices == 0)
        return NULL;
    return (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION];
}

/* ==========================================================================
 * Colours
 * ========================================================================== */

/* The transfer curve of the lighting shaders (lrg_to_linear()). */
#define DISPLAY_GAMMA (2.2f)

void
lrg_mesh_data_color_from_srgb (const gfloat *srgb,
                               gfloat       *out_linear)
{
    gint c;

    g_return_if_fail (srgb != NULL && out_linear != NULL);

    for (c = 0; c < 3; c++)
        out_linear[c] = powf (MAX (srgb[c], 0.0f), DISPLAY_GAMMA);
    out_linear[3] = srgb[3];
}

void
lrg_mesh_data_color_to_srgb (const gfloat *linear,
                             gfloat       *out_srgb)
{
    gint c;

    g_return_if_fail (linear != NULL && out_srgb != NULL);

    for (c = 0; c < 3; c++)
        out_srgb[c] = powf (MAX (linear[c], 0.0f), 1.0f / DISPLAY_GAMMA);
    out_srgb[3] = linear[3];
}

void
lrg_mesh_data_fill_color (LrgMeshData *self,
                          gfloat       r,
                          gfloat       g,
                          gfloat       b,
                          gfloat       a)
{
    gfloat *colors;
    gsize   i;

    g_return_if_fail (self != NULL);

    colors = lrg_mesh_data_edit_colors (self);
    for (i = 0; i < self->n_vertices; i++)
    {
        colors[i * 4] = r;
        colors[i * 4 + 1] = g;
        colors[i * 4 + 2] = b;
        colors[i * 4 + 3] = a;
    }
}

/* ==========================================================================
 * Triangles
 * ========================================================================== */

guint
lrg_mesh_data_get_n_triangles (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    return (guint) (self->n_indices / 3);
}

const guint32 *
lrg_mesh_data_get_indices (const LrgMeshData *self,
                           gsize             *n_indices)
{
    g_return_val_if_fail (self != NULL, NULL);

    if (n_indices != NULL)
        *n_indices = self->n_indices;
    return self->n_indices > 0 ? self->indices : NULL;
}

static gboolean
indices_in_range (const LrgMeshData *self,
                  const guint32     *indices,
                  gsize              n_indices)
{
    gsize i;

    if (n_indices % 3 != 0)
        return FALSE;
    for (i = 0; i < n_indices; i++)
        if (indices[i] >= self->n_vertices)
            return FALSE;
    return TRUE;
}

gboolean
lrg_mesh_data_set_indices (LrgMeshData   *self,
                           const guint32 *indices,
                           gsize          n_indices)
{
    g_return_val_if_fail (self != NULL, FALSE);

    if (indices == NULL)
        n_indices = 0;
    if (!indices_in_range (self, indices, n_indices))
        return FALSE;

    _lrg_mesh_data_drop_faces (self);
    if (n_indices != self->n_indices)
        g_clear_pointer (&self->submeshes, g_array_unref);
    if (n_indices > 0 && indices != self->indices)
    {
        guint32 *copy = (guint32 *) g_memdup2 (indices, n_indices * sizeof (guint32));

        g_free (self->indices);
        self->indices = copy;
        self->cap_indices = n_indices;
    }
    self->n_indices = n_indices;
    return TRUE;
}

/* ==========================================================================
 * Building step by step
 * ========================================================================== */

void
lrg_mesh_data_reserve (LrgMeshData *self,
                       guint        n_vertices,
                       guint        n_triangles)
{
    g_return_if_fail (self != NULL);

    if (n_vertices > self->cap_vertices)
        set_vertex_capacity (self, n_vertices);
    if ((gsize) n_triangles * 3 > self->cap_indices)
    {
        self->cap_indices = (gsize) n_triangles * 3;
        self->indices = g_renew (guint32, self->indices, self->cap_indices);
    }
}

guint
lrg_mesh_data_add_vertex (LrgMeshData *self,
                          gfloat       x,
                          gfloat       y,
                          gfloat       z)
{
    guint   index;
    gfloat *p;

    g_return_val_if_fail (self != NULL, 0);
    g_return_val_if_fail (self->n_vertices < G_MAXINT32, 0);

    index = self->n_vertices;
    _lrg_mesh_data_resize_vertices (self, index + 1);
    p = (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION] + (gsize) index * 3;
    p[0] = x;
    p[1] = y;
    p[2] = z;
    return index;
}

guint
lrg_mesh_data_add_vertices (LrgMeshData  *self,
                            const gfloat *positions,
                            gsize         n_floats)
{
    g_autofree gfloat *copy = NULL;
    const gfloat      *own;
    guint              first;

    g_return_val_if_fail (self != NULL, 0);
    g_return_val_if_fail (positions != NULL || n_floats == 0, self->n_vertices);
    g_return_val_if_fail (n_floats % 3 == 0, self->n_vertices);
    g_return_val_if_fail (n_floats / 3 <= (gsize) (G_MAXINT32 - self->n_vertices),
                          self->n_vertices);

    first = self->n_vertices;
    if (n_floats == 0)
        return first;
    /* the mesh's own positions may move when it grows */
    own = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION];
    if (positions >= own && positions < own + (gsize) self->cap_vertices * 3)
    {
        copy = (gfloat *) g_memdup2 (positions, n_floats * sizeof (gfloat));
        positions = copy;
    }
    _lrg_mesh_data_resize_vertices (self, first + (guint) (n_floats / 3));
    memcpy ((gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_POSITION] + (gsize) first * 3,
            positions, n_floats * sizeof (gfloat));
    return first;
}

void
lrg_mesh_data_set_vertex (LrgMeshData      *self,
                          LrgMeshAttribute  attribute,
                          guint             vertex,
                          const gfloat     *values)
{
    gfloat *data;
    guint   n;

    g_return_if_fail (self != NULL);
    g_return_if_fail (attribute_is_valid (attribute) && attribute != LRG_MESH_ATTRIBUTE_JOINTS);
    g_return_if_fail (vertex < self->n_vertices);
    g_return_if_fail (values != NULL);

    n = attribute_components[attribute];
    data = (gfloat *) _lrg_mesh_data_ensure_attribute (self, attribute);
    memmove (data + (gsize) vertex * n, values, n * sizeof (gfloat));
}

void
lrg_mesh_data_set_vertex_skin (LrgMeshData   *self,
                               guint          vertex,
                               const guint16 *joints,
                               const gfloat  *weights)
{
    guint16 *j;
    gfloat  *w;

    g_return_if_fail (self != NULL);
    g_return_if_fail (vertex < self->n_vertices);
    g_return_if_fail (joints != NULL && weights != NULL);

    j = (guint16 *) _lrg_mesh_data_ensure_attribute (self, LRG_MESH_ATTRIBUTE_JOINTS);
    w = (gfloat *) _lrg_mesh_data_ensure_attribute (self, LRG_MESH_ATTRIBUTE_WEIGHTS);
    memmove (j + (gsize) vertex * 4, joints, 4 * sizeof (guint16));
    memmove (w + (gsize) vertex * 4, weights, 4 * sizeof (gfloat));
}

/* Appends checked indices to the last submesh. */
static void
append_indices (LrgMeshData   *self,
                const guint32 *indices,
                gsize          n_indices)
{
    _lrg_mesh_data_drop_faces (self);
    reserve_indices (self, self->n_indices + n_indices);
    memcpy (self->indices + self->n_indices, indices, n_indices * sizeof (guint32));
    self->n_indices += n_indices;
    if (self->submeshes != NULL)
        g_array_index (self->submeshes, LrgMeshSubmesh, self->submeshes->len - 1).count += n_indices;
}

void
lrg_mesh_data_add_triangle (LrgMeshData *self,
                            guint        a,
                            guint        b,
                            guint        c)
{
    guint32 tri[3];

    g_return_if_fail (self != NULL);
    g_return_if_fail (a < self->n_vertices && b < self->n_vertices && c < self->n_vertices);

    tri[0] = a;
    tri[1] = b;
    tri[2] = c;
    append_indices (self, tri, 3);
}

void
lrg_mesh_data_add_quad (LrgMeshData *self,
                        guint        a,
                        guint        b,
                        guint        c,
                        guint        d)
{
    lrg_mesh_data_add_triangle (self, a, b, c);
    lrg_mesh_data_add_triangle (self, a, c, d);
}

gboolean
lrg_mesh_data_add_indices (LrgMeshData   *self,
                           const guint32 *indices,
                           gsize          n_indices)
{
    g_autofree guint32 *copy = NULL;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (indices != NULL || n_indices == 0, FALSE);

    if (!indices_in_range (self, indices, n_indices))
        return FALSE;
    if (n_indices == 0)
        return TRUE;
    /* the mesh's own list may move when it grows */
    if (self->indices != NULL && indices >= self->indices &&
        indices < self->indices + self->cap_indices)
    {
        copy = (guint32 *) g_memdup2 (indices, n_indices * sizeof (guint32));
        indices = copy;
    }
    append_indices (self, indices, n_indices);
    return TRUE;
}

/* Slots 0 .. @slot exist afterwards. */
static void
ensure_slot (LrgMeshData *self,
             guint        slot)
{
    while (self->slots->len <= slot)
        g_ptr_array_add (self->slots, NULL);
}

/* An unnamed slot of @self for the unnamed @slot of @other, whose own number
 * has a name here.  Not one that another slot of @other goes to, so that they
 * stay apart: those before it are in @slot_map, later unnamed ones may take
 * their number.  The first that is left, so appending the same mesh again
 * finds the same slot. */
static guint
find_unnamed_slot (const LrgMeshData *self,
                   const LrgMeshData *other,
                   guint              slot,
                   const guint       *slot_map)
{
    guint candidate;
    guint i;

    for (candidate = 0; candidate < LRG_MESH_MAX_MATERIAL_SLOT; candidate++)
    {
        if (lrg_mesh_data_get_material_slot_name (self, candidate) != NULL)
            continue;
        if (candidate > slot && candidate < other->slots->len &&
            lrg_mesh_data_get_material_slot_name (other, candidate) == NULL)
            continue;
        for (i = 0; i < slot && slot_map[i] != candidate; i++)
            ;
        if (i == slot)
            break;
    }
    return candidate;
}

/* The slot of @self for slot @slot of @other: by name, else by number
 * when that is unnamed here too, else another unnamed one.  @slot_map has the
 * slots before @slot. */
static guint
merge_slot (LrgMeshData       *self,
            const LrgMeshData *other,
            guint              slot,
            const guint       *slot_map)
{
    const gchar *name = lrg_mesh_data_get_material_slot_name (other, slot);
    guint        fresh = self->slots->len;

    if (name != NULL)
    {
        gint found = lrg_mesh_data_find_material_slot (self, name);

        if (found >= 0)
            return (guint) found;
        /* an unnamed slot nothing uses yet is free for the name */
        if (self->n_indices == 0 && slot >= fresh)
            fresh = slot;
        else if (fresh == 0 && self->n_indices > 0)
            fresh = 1;   /* slot 0 is in use without being listed */
    }
    else if (lrg_mesh_data_get_material_slot_name (self, slot) == NULL)
    {
        ensure_slot (self, slot);
        return slot;
    }
    else
    {
        fresh = find_unnamed_slot (self, other, slot, slot_map);
        ensure_slot (self, fresh);
        return fresh;
    }
    fresh = MIN (fresh, LRG_MESH_MAX_MATERIAL_SLOT);
    lrg_mesh_data_set_material_slot_name (self, fresh, name);
    return fresh;
}

void
lrg_mesh_data_append (LrgMeshData       *self,
                      const LrgMeshData *other,
                      const gfloat      *matrix)
{
    g_autoptr(LrgMeshData) part = NULL;
    g_autofree guint      *slot_map = NULL;
    guint                  n_components;
    guint                  first;
    guint                  i;
    gsize                  k;

    g_return_if_fail (self != NULL);
    g_return_if_fail (other != NULL);
    g_return_if_fail (other->n_vertices <= (guint) G_MAXINT32 - self->n_vertices);

    if (other->n_vertices == 0)
        return;

    /* A private copy only when something about it has to change. */
    if (other == self || matrix != NULL ||
        (self->n_vertices > 0 && self->attrs[LRG_MESH_ATTRIBUTE_NORMAL] != NULL &&
         other->attrs[LRG_MESH_ATTRIBUTE_NORMAL] == NULL))
    {
        part = lrg_mesh_data_copy (other);
        if (self->n_vertices > 0 && self->attrs[LRG_MESH_ATTRIBUTE_NORMAL] != NULL &&
            part->attrs[LRG_MESH_ATTRIBUTE_NORMAL] == NULL)
            _lrg_mesh_data_smooth_normals (part);
        if (matrix != NULL)
            lrg_mesh_data_transform (part, matrix);
        other = part;
    }
    if (self->n_vertices > 0 && self->attrs[LRG_MESH_ATTRIBUTE_NORMAL] == NULL &&
        other->attrs[LRG_MESH_ATTRIBUTE_NORMAL] != NULL)
        _lrg_mesh_data_smooth_normals (self);
    if (self->n_vertices == 0 && self->n_indices == 0)
        self->smooth = other->smooth;

    /* Vertices: grow with defaults, then copy what @other has. */
    first = self->n_vertices;
    _lrg_mesh_data_resize_vertices (self, first + other->n_vertices);
    for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
    {
        gsize   stride = _lrg_mesh_attribute_stride ((LrgMeshAttribute) i);
        guint8 *to;

        if (other->attrs[i] == NULL)
            continue;
        if (i == LRG_MESH_ATTRIBUTE_TANGENT && first > 0 && self->attrs[i] == NULL)
            continue;
        to = (guint8 *) _lrg_mesh_data_ensure_attribute (self, (LrgMeshAttribute) i);
        memcpy (to + first * stride, other->attrs[i], other->n_vertices * stride);
    }
    if (other->attrs[LRG_MESH_ATTRIBUTE_TANGENT] == NULL)
        g_clear_pointer (&self->attrs[LRG_MESH_ATTRIBUTE_TANGENT], g_free);
    for (i = 0; i < other->layers->len; i++)
    {
        const LrgMeshLayer *from = (const LrgMeshLayer *) g_ptr_array_index (other->layers, i);
        gfloat             *to;

        if (_lrg_mesh_data_find_layer (self, from->name) == NULL &&
            !lrg_mesh_data_add_layer (self, from->name, from->n_components, from->default_value))
            continue;
        lrg_mesh_data_get_layer (self, from->name, &n_components, NULL);
        if (n_components != from->n_components)
            continue;
        to = lrg_mesh_data_edit_layer (self, from->name);
        memcpy (to + (gsize) first * from->n_components, from->data,
                (gsize) other->n_vertices * from->n_components * sizeof (gfloat));
    }

    /* Slots, then triangles submesh by submesh. */
    slot_map = g_new0 (guint, MAX (other->slots->len, 1));
    for (i = 0; i < other->slots->len; i++)
        slot_map[i] = merge_slot (self, other, i, slot_map);
    _lrg_mesh_data_drop_faces (self);
    for (i = 0; i < (other->submeshes != NULL ? other->submeshes->len : 1); i++)
    {
        gsize begin = 0;
        gsize count = other->n_indices;

        if (other->submeshes != NULL)
        {
            const LrgMeshSubmesh *from = &g_array_index (other->submeshes, LrgMeshSubmesh, i);
            const LrgMeshSubmesh *last = NULL;
            guint                 slot = slot_map[from->slot];

            begin = from->first;
            count = from->count;
            if (self->submeshes != NULL)
                last = &g_array_index (self->submeshes, LrgMeshSubmesh, self->submeshes->len - 1);
            if (last == NULL || last->slot != slot || g_strcmp0 (last->name, from->name) != 0)
                lrg_mesh_data_begin_submesh (self, from->name, slot);
        }
        else if (lrg_mesh_data_get_material_slot_name (other, 0) != NULL)
        {
            /* one implicit submesh, but in a slot with an identity */
            lrg_mesh_data_begin_submesh (self, NULL, slot_map[0]);
        }
        reserve_indices (self, self->n_indices + count);
        for (k = 0; k < count; k++)
        {
            guint32 v = other->indices[begin + k];

            /* a bad index stays bad instead of hitting a wrong vertex */
            self->indices[self->n_indices + k] = v < other->n_vertices ? v + first : G_MAXUINT32;
        }
        self->n_indices += count;
        if (self->submeshes != NULL)
            g_array_index (self->submeshes, LrgMeshSubmesh, self->submeshes->len - 1).count += count;
    }
}

/* ==========================================================================
 * Submeshes and material slots
 * ========================================================================== */

/* Turns the implicit submesh into a real one. */
static void
make_submeshes (LrgMeshData *self)
{
    if (self->submeshes != NULL)
        return;
    self->submeshes = g_array_new (FALSE, TRUE, sizeof (LrgMeshSubmesh));
    g_array_set_clear_func (self->submeshes, _lrg_mesh_submesh_clear);
    if (self->n_indices > 0)
    {
        LrgMeshSubmesh whole = { NULL, 0, 0, 0 };

        whole.count = self->n_indices;
        g_array_append_val (self->submeshes, whole);
        ensure_slot (self, 0);
    }
}

guint
lrg_mesh_data_begin_submesh (LrgMeshData *self,
                             const gchar *name,
                             guint        material_slot)
{
    LrgMeshSubmesh submesh = { NULL, 0, 0, 0 };

    g_return_val_if_fail (self != NULL, 0);
    g_return_val_if_fail (material_slot <= LRG_MESH_MAX_MATERIAL_SLOT, 0);

    make_submeshes (self);
    ensure_slot (self, material_slot);
    submesh.name = g_strdup (name);
    submesh.slot = material_slot;
    submesh.first = self->n_indices;
    g_array_append_val (self->submeshes, submesh);
    return self->submeshes->len - 1;
}

guint
lrg_mesh_data_get_n_submeshes (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    if (self->submeshes != NULL)
        return self->submeshes->len;
    return self->n_indices > 0 ? 1 : 0;
}

gboolean
lrg_mesh_data_get_submesh (const LrgMeshData  *self,
                           guint               index,
                           const gchar       **name,
                           guint              *material_slot,
                           gsize              *first_index,
                           gsize              *n_indices)
{
    LrgMeshSubmesh submesh = { NULL, 0, 0, 0 };
    gboolean       found;

    g_return_val_if_fail (self != NULL, FALSE);

    found = index < lrg_mesh_data_get_n_submeshes (self);
    if (found && self->submeshes != NULL)
        submesh = g_array_index (self->submeshes, LrgMeshSubmesh, index);
    else if (found)
        submesh.count = self->n_indices;

    if (name != NULL)
        *name = submesh.name;
    if (material_slot != NULL)
        *material_slot = submesh.slot;
    if (first_index != NULL)
        *first_index = submesh.first;
    if (n_indices != NULL)
        *n_indices = submesh.count;
    return found;
}

void
lrg_mesh_data_set_submesh (LrgMeshData *self,
                           guint        index,
                           const gchar *name,
                           guint        material_slot)
{
    LrgMeshSubmesh *submesh;
    gchar          *copy;

    g_return_if_fail (self != NULL);
    g_return_if_fail (index < lrg_mesh_data_get_n_submeshes (self));
    g_return_if_fail (material_slot <= LRG_MESH_MAX_MATERIAL_SLOT);

    make_submeshes (self);
    ensure_slot (self, material_slot);
    submesh = &g_array_index (self->submeshes, LrgMeshSubmesh, index);
    copy = g_strdup (name);
    g_free (submesh->name);
    submesh->name = copy;
    submesh->slot = material_slot;
}

gint
lrg_mesh_data_find_submesh (const LrgMeshData *self,
                            const gchar       *name)
{
    guint i;

    g_return_val_if_fail (self != NULL, -1);
    g_return_val_if_fail (name != NULL, -1);

    if (self->submeshes == NULL)
        return -1;
    for (i = 0; i < self->submeshes->len; i++)
        if (g_strcmp0 (g_array_index (self->submeshes, LrgMeshSubmesh, i).name, name) == 0)
            return (gint) i;
    return -1;
}

guint
lrg_mesh_data_get_triangle_submesh (const LrgMeshData *self,
                                    guint              triangle)
{
    gsize corner = (gsize) triangle * 3;
    guint lo = 0;
    guint hi;

    g_return_val_if_fail (self != NULL, 0);
    g_return_val_if_fail (corner < self->n_indices, 0);

    if (self->submeshes == NULL)
        return 0;
    /* the last submesh starting at or before the triangle: an empty one
     * starts where the next begins, so the last one is the owner */
    hi = self->submeshes->len;
    while (hi - lo > 1)
    {
        guint mid = lo + (hi - lo) / 2;

        if (g_array_index (self->submeshes, LrgMeshSubmesh, mid).first <= corner)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

gboolean
lrg_mesh_data_assign_submeshes (LrgMeshData   *self,
                                const guint32 *submeshes,
                                gsize          n_triangles)
{
    g_autofree gsize *next = NULL;
    guint32          *sorted;
    gsize             first = 0;
    gsize             t;
    guint             n;
    guint             i;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (submeshes != NULL || n_triangles == 0, FALSE);

    n = lrg_mesh_data_get_n_submeshes (self);
    if (n_triangles != self->n_indices / 3)
        return FALSE;
    for (t = 0; t < n_triangles; t++)
        if (submeshes[t] >= n)
            return FALSE;
    if (n_triangles == 0)
        return TRUE;

    /* a stable counting sort by submesh */
    _lrg_mesh_data_drop_faces (self);
    make_submeshes (self);
    next = g_new0 (gsize, n);
    for (t = 0; t < n_triangles; t++)
        next[submeshes[t]] += 3;
    for (i = 0; i < n; i++)
    {
        LrgMeshSubmesh *submesh = &g_array_index (self->submeshes, LrgMeshSubmesh, i);

        submesh->first = first;
        submesh->count = next[i];
        next[i] = first;
        first += submesh->count;
    }
    sorted = g_new (guint32, self->n_indices);
    for (t = 0; t < n_triangles; t++)
    {
        memcpy (sorted + next[submeshes[t]], self->indices + t * 3, 3 * sizeof (guint32));
        next[submeshes[t]] += 3;
    }
    g_free (self->indices);
    self->indices = sorted;
    self->cap_indices = self->n_indices;
    return TRUE;
}

void
lrg_mesh_data_clear_submeshes (LrgMeshData *self)
{
    g_return_if_fail (self != NULL);

    g_clear_pointer (&self->submeshes, g_array_unref);
    g_ptr_array_set_size (self->slots, 0);
}

guint
lrg_mesh_data_get_n_material_slots (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    return MAX (self->slots->len, self->n_indices > 0 ? 1u : 0u);
}

const gchar *
lrg_mesh_data_get_material_slot_name (const LrgMeshData *self,
                                      guint              slot)
{
    g_return_val_if_fail (self != NULL, NULL);

    if (slot >= self->slots->len)
        return NULL;
    return (const gchar *) g_ptr_array_index (self->slots, slot);
}

void
lrg_mesh_data_set_material_slot_name (LrgMeshData *self,
                                      guint        slot,
                                      const gchar *name)
{
    gchar *copy;

    g_return_if_fail (self != NULL);
    g_return_if_fail (slot <= LRG_MESH_MAX_MATERIAL_SLOT);

    ensure_slot (self, slot);
    copy = g_strdup (name);
    g_free (g_ptr_array_index (self->slots, slot));
    g_ptr_array_index (self->slots, slot) = copy;
}

gint
lrg_mesh_data_find_material_slot (const LrgMeshData *self,
                                  const gchar       *name)
{
    guint i;

    g_return_val_if_fail (self != NULL, -1);
    g_return_val_if_fail (name != NULL, -1);

    for (i = 0; i < self->slots->len; i++)
        if (g_strcmp0 ((const gchar *) g_ptr_array_index (self->slots, i), name) == 0)
            return (gint) i;
    return -1;
}

/* ==========================================================================
 * Named layers
 * ========================================================================== */

const LrgMeshLayer *
_lrg_mesh_data_find_layer (const LrgMeshData *self,
                           const gchar       *name)
{
    guint i;

    for (i = 0; i < self->layers->len; i++)
    {
        const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (self->layers, i);

        if (strcmp (layer->name, name) == 0)
            return layer;
    }
    return NULL;
}

gboolean
lrg_mesh_data_add_layer (LrgMeshData *self,
                         const gchar *name,
                         guint        n_components,
                         gfloat       default_value)
{
    LrgMeshLayer *layer;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (name != NULL, FALSE);
    g_return_val_if_fail (n_components >= 1 && n_components <= 4, FALSE);

    layer = (LrgMeshLayer *) _lrg_mesh_data_find_layer (self, name);
    if (layer != NULL)
    {
        if (layer->n_components != n_components)
            return FALSE;
        layer->default_value = default_value;
        return TRUE;
    }
    layer = g_new0 (LrgMeshLayer, 1);
    layer->name = g_strdup (name);
    layer->n_components = n_components;
    layer->default_value = default_value;
    layer->data = (gfloat *) alloc_vertices (self->cap_vertices, n_components * sizeof (gfloat));
    fill_layer (layer, 0, self->n_vertices);
    g_ptr_array_add (self->layers, layer);
    return TRUE;
}

gboolean
lrg_mesh_data_set_layer (LrgMeshData  *self,
                         const gchar  *name,
                         guint         n_components,
                         const gfloat *values,
                         gsize         n_floats)
{
    LrgMeshLayer *layer;
    gfloat       *data;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (name != NULL, FALSE);
    g_return_val_if_fail (n_components >= 1 && n_components <= 4, FALSE);
    g_return_val_if_fail (values != NULL || n_floats == 0, FALSE);

    if (n_floats != (gsize) self->n_vertices * n_components)
        return FALSE;
    /* copied first: @values may be the layer itself */
    data = (gfloat *) alloc_vertices (self->cap_vertices, n_components * sizeof (gfloat));
    if (n_floats > 0)
        memcpy (data, values, n_floats * sizeof (gfloat));
    layer = (LrgMeshLayer *) _lrg_mesh_data_find_layer (self, name);
    if (layer == NULL)
    {
        layer = g_new0 (LrgMeshLayer, 1);
        layer->name = g_strdup (name);
        g_ptr_array_add (self->layers, layer);
    }
    g_free (layer->data);
    layer->data = data;
    layer->n_components = n_components;
    return TRUE;
}

const gfloat *
lrg_mesh_data_get_layer (const LrgMeshData *self,
                         const gchar       *name,
                         guint             *n_components,
                         gsize             *n_floats)
{
    const LrgMeshLayer *layer;

    g_return_val_if_fail (self != NULL, NULL);
    g_return_val_if_fail (name != NULL, NULL);

    layer = _lrg_mesh_data_find_layer (self, name);
    if (n_components != NULL)
        *n_components = layer != NULL ? layer->n_components : 0;
    if (n_floats != NULL)
        *n_floats = layer != NULL ? (gsize) self->n_vertices * layer->n_components : 0;
    return layer != NULL && self->n_vertices > 0 ? layer->data : NULL;
}

gfloat *
lrg_mesh_data_edit_layer (LrgMeshData *self,
                          const gchar *name)
{
    return (gfloat *) lrg_mesh_data_get_layer (self, name, NULL, NULL);
}

gboolean
lrg_mesh_data_remove_layer (LrgMeshData *self,
                            const gchar *name)
{
    const LrgMeshLayer *layer;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (name != NULL, FALSE);

    layer = _lrg_mesh_data_find_layer (self, name);
    if (layer == NULL)
        return FALSE;
    return g_ptr_array_remove (self->layers, (gpointer) layer);
}

guint
lrg_mesh_data_get_n_layers (const LrgMeshData *self)
{
    g_return_val_if_fail (self != NULL, 0);

    return self->layers->len;
}

const gchar *
lrg_mesh_data_get_layer_name (const LrgMeshData *self,
                              guint              index)
{
    g_return_val_if_fail (self != NULL, NULL);

    if (index >= self->layers->len)
        return NULL;
    return ((const LrgMeshLayer *) g_ptr_array_index (self->layers, index))->name;
}

/* ==========================================================================
 * Values inside a triangle
 * ========================================================================== */

/* The corners of @triangle, or FALSE when it or one of them is missing. */
static gboolean
triangle_corners (const LrgMeshData *self,
                  guint              triangle,
                  const guint32    **out)
{
    const guint32 *tri;

    if ((gsize) triangle >= self->n_indices / 3)
        return FALSE;
    tri = self->indices + (gsize) triangle * 3;
    if (tri[0] >= self->n_vertices || tri[1] >= self->n_vertices || tri[2] >= self->n_vertices)
        return FALSE;
    *out = tri;
    return TRUE;
}

static void
blend (const gfloat  *data,
       guint          n,
       const guint32 *tri,
       gfloat         u,
       gfloat         v,
       gfloat        *out)
{
    guint k;

    for (k = 0; k < n; k++)
        out[k] = data[(gsize) tri[0] * n + k] * (1.0f - u - v)
               + data[(gsize) tri[1] * n + k] * u
               + data[(gsize) tri[2] * n + k] * v;
}

gboolean
lrg_mesh_data_interpolate (const LrgMeshData *self,
                           LrgMeshAttribute   attribute,
                           guint              triangle,
                           gfloat             u,
                           gfloat             v,
                           gfloat            *out)
{
    const guint32 *tri;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (attribute_is_valid (attribute) && attribute != LRG_MESH_ATTRIBUTE_JOINTS,
                          FALSE);
    g_return_val_if_fail (out != NULL, FALSE);

    memset (out, 0, 4 * sizeof (gfloat));
    if (self->attrs[attribute] == NULL || !triangle_corners (self, triangle, &tri))
        return FALSE;
    blend ((const gfloat *) self->attrs[attribute], attribute_components[attribute], tri, u, v, out);
    if (attribute == LRG_MESH_ATTRIBUTE_NORMAL || attribute == LRG_MESH_ATTRIBUTE_TANGENT)
    {
        gfloat length = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);

        if (length > 0.0f)
        {
            out[0] /= length;
            out[1] /= length;
            out[2] /= length;
        }
        if (attribute == LRG_MESH_ATTRIBUTE_TANGENT)
            out[3] = out[3] < 0.0f ? -1.0f : 1.0f;
    }
    return TRUE;
}

gboolean
lrg_mesh_data_interpolate_layer (const LrgMeshData *self,
                                 const gchar       *name,
                                 guint              triangle,
                                 gfloat             u,
                                 gfloat             v,
                                 gfloat            *out)
{
    const LrgMeshLayer *layer;
    const guint32      *tri;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (name != NULL, FALSE);
    g_return_val_if_fail (out != NULL, FALSE);

    memset (out, 0, 4 * sizeof (gfloat));
    layer = _lrg_mesh_data_find_layer (self, name);
    if (layer == NULL || !triangle_corners (self, triangle, &tri))
        return FALSE;
    blend (layer->data, layer->n_components, tri, u, v, out);
    return TRUE;
}

gboolean
lrg_mesh_data_interpolate_skin (const LrgMeshData *self,
                                guint              triangle,
                                gfloat             u,
                                gfloat             v,
                                guint16           *joints,
                                gfloat            *weights)
{
    const guint16 *in_joints;
    const gfloat  *in_weights;
    const guint32 *tri;
    guint16        ids[12];
    gfloat         sums[12];
    gfloat         share[3];
    gfloat         total = 0.0f;
    guint          n = 0;
    guint          i;
    guint          k;

    g_return_val_if_fail (self != NULL, FALSE);
    g_return_val_if_fail (joints != NULL && weights != NULL, FALSE);

    memset (joints, 0, 4 * sizeof (guint16));
    memset (weights, 0, 4 * sizeof (gfloat));
    weights[0] = 1.0f;
    in_joints = (const guint16 *) self->attrs[LRG_MESH_ATTRIBUTE_JOINTS];
    in_weights = (const gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS];
    if (in_joints == NULL || in_weights == NULL || !triangle_corners (self, triangle, &tri))
        return FALSE;

    /* sum the weight of each distinct joint over the corners */
    share[0] = 1.0f - u - v;
    share[1] = u;
    share[2] = v;
    for (i = 0; i < 12; i++)
    {
        guint16 joint = in_joints[(gsize) tri[i / 4] * 4 + i % 4];
        gfloat  w = in_weights[(gsize) tri[i / 4] * 4 + i % 4] * share[i / 4];

        if (!(w > 0.0f))
            continue;
        for (k = 0; k < n && ids[k] != joint; k++)
            ;
        if (k == n)
        {
            ids[n] = joint;
            sums[n] = 0.0f;
            n++;
        }
        sums[k] += w;
    }
    if (n == 0)
        return FALSE;

    /* the four strongest, strongest first */
    memset (weights, 0, 4 * sizeof (gfloat));
    for (i = 0; i < 4 && i < n; i++)
    {
        guint best = i;

        for (k = i + 1; k < n; k++)
            if (sums[k] > sums[best])
                best = k;
        joints[i] = ids[best];
        weights[i] = sums[best];
        total += sums[best];
        ids[best] = ids[i];
        sums[best] = sums[i];
    }
    for (i = 0; i < 4; i++)
        weights[i] /= total;
    return TRUE;
}
