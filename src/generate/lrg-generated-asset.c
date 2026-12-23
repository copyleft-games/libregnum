/* lrg-generated-asset.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>
#include <yaml-glib.h>

#include "lrg-generated-asset.h"

#define PROVENANCE_VERSION (1)
/* names tried before saving gives up */
#define MAX_NUMBER         (9999)

#define UNKNOWN_LICENCE \
    "unknown: check the terms of the generator and its model before publishing this"

/* a reference image, as recorded */
typedef struct
{
    gchar *name;
    gchar *role;
    gchar *sha256;
} Reference;

struct _LrgGeneratedAsset
{
    GObject          parent_instance;

    LrgAssetKind     kind;
    GBytes          *data;
    GrlImage        *image;         /* or */
    LrgGltfGeometry *geometry;
    gchar           *sha256;
    gchar           *source_sha256;
    gboolean         modified;

    gchar           *generator;
    gchar           *date;
    gchar           *prompt;
    gchar           *sent_prompt;
    gchar           *negative_prompt;
    gchar           *style;
    gchar           *model;
    gchar           *licence;
    gint64           seed;
    GPtrArray       *references;    /* Reference */
    GPtrArray       *parameters;    /* name, value, name, value, ... */
};

G_DEFINE_FINAL_TYPE (LrgGeneratedAsset, lrg_generated_asset, G_TYPE_OBJECT)

static void
reference_free (gpointer data)
{
    Reference *reference = data;

    g_free (reference->name);
    g_free (reference->role);
    g_free (reference->sha256);
    g_free (reference);
}

static void
lrg_generated_asset_finalize (GObject *object)
{
    LrgGeneratedAsset *self = LRG_GENERATED_ASSET (object);

    g_clear_pointer (&self->data, g_bytes_unref);
    g_clear_object (&self->image);
    g_clear_object (&self->geometry);
    g_free (self->sha256);
    g_free (self->source_sha256);
    g_free (self->generator);
    g_free (self->date);
    g_free (self->prompt);
    g_free (self->sent_prompt);
    g_free (self->negative_prompt);
    g_free (self->style);
    g_free (self->model);
    g_free (self->licence);
    g_ptr_array_unref (self->references);
    g_ptr_array_unref (self->parameters);

    G_OBJECT_CLASS (lrg_generated_asset_parent_class)->finalize (object);
}

static void
lrg_generated_asset_class_init (LrgGeneratedAssetClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_generated_asset_finalize;
}

static void
lrg_generated_asset_init (LrgGeneratedAsset *self)
{
    self->seed = -1;
    self->references = g_ptr_array_new_with_free_func (reference_free);
    self->parameters = g_ptr_array_new_with_free_func (g_free);
}

/* now, or the time a reproducible build gives */
static gchar *
current_date (void)
{
    g_autoptr(GDateTime) now = NULL;
    const gchar         *epoch = g_getenv ("SOURCE_DATE_EPOCH");
    gint64               seconds;

    if (epoch != NULL && g_ascii_string_to_signed (epoch, 10, 0, G_MAXINT64, &seconds, NULL))
        now = g_date_time_new_from_unix_utc (seconds);
    if (now == NULL)
        now = g_date_time_new_now_utc ();
    return g_date_time_format (now, "%Y-%m-%dT%H:%M:%SZ");
}

static void
set_string (gchar       **field,
            const gchar  *value)
{
    gchar *copy = value != NULL && *value != '\0' ? g_strdup (value) : NULL;

    g_free (*field);
    *field = copy;
}

static void
add_reference (LrgGeneratedAsset *self,
               const gchar       *name,
               const gchar       *role,
               gchar             *sha256)
{
    Reference *reference;

    reference = g_new0 (Reference, 1);
    reference->name = g_strdup (name);
    reference->role = g_strdup (role);
    reference->sha256 = sha256;
    g_ptr_array_add (self->references, reference);
}

/* checks @data and keeps it with its decoded form */
static gboolean
take_data (LrgGeneratedAsset     *self,
           GBytes                *data,
           const LrgAssetLimits  *limits,
           GError               **error)
{
    if (self->kind == LRG_ASSET_KIND_MODEL)
        self->geometry = lrg_asset_validate_model (data, limits, error);
    else
        self->image = lrg_asset_validate_image (data, limits, error);
    if (self->geometry == NULL && self->image == NULL)
        return FALSE;
    self->data = g_bytes_ref (data);
    return TRUE;
}

/* the request's clean-up, and the result as PNG */
static gboolean
clean_image (LrgGeneratedAsset  *self,
             LrgAssetRequest    *request,
             GError            **error)
{
    g_autoptr(LrgAssetCleanup) cleanup = NULL;
    g_autoptr(GrlImage)        image = NULL;
    guint8                    *png;
    guint                      width;
    guint                      height;
    gsize                      size;

    if (lrg_asset_request_get_cleanup (request) != NULL)
        cleanup = g_object_ref (lrg_asset_request_get_cleanup (request));
    else
        cleanup = lrg_asset_cleanup_new ();
    lrg_asset_request_get_size (request, &width, &height);
    image = lrg_asset_cleanup_apply (cleanup, self->image, width, height, error);
    if (image == NULL)
        return FALSE;
    png = grl_image_export_to_memory (image, ".png", &size);
    if (png == NULL)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "the image cannot be written as PNG");
        return FALSE;
    }
    g_bytes_unref (self->data);
    self->data = g_bytes_new_take (png, size);
    g_set_object (&self->image, image);
    return TRUE;
}

LrgGeneratedAsset *
lrg_generated_asset_new (LrgAssetRequest       *request,
                         const gchar           *generator,
                         GBytes                *data,
                         const LrgAssetLimits  *limits,
                         GError               **error)
{
    g_autoptr(LrgGeneratedAsset) self = NULL;
    g_auto(GStrv)                names = NULL;
    guint                        i;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (request), NULL);
    g_return_val_if_fail (generator != NULL, NULL);
    g_return_val_if_fail (data != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    self = g_object_new (LRG_TYPE_GENERATED_ASSET, NULL);
    self->kind = lrg_asset_request_get_kind (request);
    self->sent_prompt = lrg_asset_request_build_prompt (request, error);
    if (self->sent_prompt == NULL || !take_data (self, data, limits, error))
        return NULL;
    self->source_sha256 = g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, data);
    if (self->image != NULL && !clean_image (self, request, error))
        return NULL;
    self->sha256 = g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, self->data);

    self->generator = g_strdup (generator);
    self->date = current_date ();
    self->prompt = g_strdup (lrg_asset_request_get_prompt (request));
    self->negative_prompt = g_strdup (lrg_asset_request_get_negative_prompt (request));
    self->style = g_strdup (lrg_asset_request_get_style (request));
    self->model = g_strdup (lrg_asset_request_get_model (request));
    self->seed = lrg_asset_request_get_seed (request);
    self->licence = g_strdup (lrg_asset_request_get_licence (request));
    for (i = 0; i < lrg_asset_request_get_n_references (request); i++)
    {
        const gchar *role;
        const gchar *name;
        GBytes      *file = lrg_asset_request_get_reference (request, i, NULL, &role, &name);

        add_reference (self, name, role, g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, file));
    }
    names = lrg_asset_request_list_parameters (request);
    for (i = 0; names[i] != NULL; i++)
    {
        g_ptr_array_add (self->parameters, g_strdup (names[i]));
        g_ptr_array_add (self->parameters, g_strdup (lrg_asset_request_get_parameter (request, names[i])));
    }
    return g_steal_pointer (&self);
}

/* ==========================================================================
 * The provenance record
 * ========================================================================== */

static void
put_string (YamlMapping *mapping,
            const gchar *name,
            const gchar *value)
{
    g_autofree gchar *valid = NULL;

    if (value == NULL)
        return;
    /* one stray byte must not cost the whole record */
    valid = g_utf8_make_valid (value, -1);
    yaml_mapping_set_string_member (mapping, name, valid);
}

static const gchar *
kind_nick (LrgAssetKind kind)
{
    g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);

    /* the values are static, they outlive the class reference */
    return g_enum_get_value (klass, kind)->value_nick;
}

gchar *
lrg_generated_asset_dup_provenance (LrgGeneratedAsset *self)
{
    g_autoptr(YamlMapping)   mapping = NULL;
    g_autoptr(YamlNode)      root = NULL;
    g_autoptr(YamlGenerator) generator = NULL;
    g_autoptr(GError)        error = NULL;
    gchar                   *text;
    guint                    i;

    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);

    mapping = yaml_mapping_new ();
    yaml_mapping_set_int_member (mapping, "version", PROVENANCE_VERSION);
    put_string (mapping, "generator", self->generator);
    put_string (mapping, "kind", kind_nick (self->kind));
    put_string (mapping, "type", lrg_generated_asset_get_mime_type (self));
    put_string (mapping, "sha256", self->sha256);
    put_string (mapping, "source-sha256", self->source_sha256);
    put_string (mapping, "date", self->date);
    put_string (mapping, "prompt", self->prompt);
    put_string (mapping, "sent-prompt", self->sent_prompt);
    put_string (mapping, "negative-prompt", self->negative_prompt);
    put_string (mapping, "style", self->style);
    put_string (mapping, "model", self->model);
    if (self->seed >= 0)
        yaml_mapping_set_int_member (mapping, "seed", self->seed);
    put_string (mapping, "licence", lrg_generated_asset_get_licence (self));
    if (self->parameters->len > 0)
    {
        g_autoptr(YamlMapping) parameters = yaml_mapping_new ();

        for (i = 0; i + 1 < self->parameters->len; i += 2)
            put_string (parameters, g_ptr_array_index (self->parameters, i),
                        g_ptr_array_index (self->parameters, i + 1));
        yaml_mapping_set_mapping_member (mapping, "parameters", parameters);
    }
    if (self->references->len > 0)
    {
        g_autoptr(YamlSequence) references = yaml_sequence_new ();

        for (i = 0; i < self->references->len; i++)
        {
            const Reference       *reference = g_ptr_array_index (self->references, i);
            g_autoptr(YamlMapping) entry = yaml_mapping_new ();

            put_string (entry, "name", reference->name);
            put_string (entry, "role", reference->role);
            put_string (entry, "sha256", reference->sha256);
            yaml_sequence_add_mapping_element (references, entry);
        }
        yaml_mapping_set_sequence_member (mapping, "references", references);
    }

    root = yaml_node_new_mapping (mapping);
    generator = yaml_generator_new ();
    yaml_generator_set_root (generator, root);
    text = yaml_generator_to_data (generator, NULL, &error);
    /* a tree of plain strings always writes */
    g_return_val_if_fail (text != NULL, g_strdup (""));
    return text;
}

static const gchar *
take_member (YamlMapping *mapping,
             const gchar *name)
{
    YamlNode *node = yaml_mapping_get_member (mapping, name);

    return node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR
           ? yaml_node_get_scalar (node) : NULL;
}

static gboolean
read_provenance (LrgGeneratedAsset  *self,
                 const gchar        *path,
                 GError            **error)
{
    g_autoptr(YamlParser) parser = NULL;
    g_autoptr(GEnumClass) klass = NULL;
    g_autoptr(GError)     local = NULL;
    g_autofree gchar     *text = NULL;
    const GEnumValue     *kind;
    YamlMapping          *mapping;
    YamlMapping          *parameters;
    YamlSequence         *references;
    YamlNode             *root;
    YamlNode             *node;
    gsize                 length;
    guint                 i;

    if (!g_file_get_contents (path, &text, &length, &local))
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO,
                     "no provenance record: %s", local->message);
        return FALSE;
    }
    parser = yaml_parser_new ();
    if (!yaml_parser_load_from_data (parser, text, (gssize) length, &local))
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                     "%s: %s", path, local->message);
        return FALSE;
    }
    root = yaml_parser_get_root (parser);
    mapping = root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING
              ? yaml_node_get_mapping (root) : NULL;
    klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);
    kind = mapping != NULL && take_member (mapping, "kind") != NULL
           ? g_enum_get_value_by_nick (klass, take_member (mapping, "kind")) : NULL;
    if (kind == NULL || take_member (mapping, "sha256") == NULL ||
        yaml_mapping_get_int_member (mapping, "version") != PROVENANCE_VERSION)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                     "%s: not a provenance record this version reads", path);
        return FALSE;
    }

    self->kind = kind->value;
    self->sha256 = g_strdup (take_member (mapping, "sha256"));
    self->source_sha256 = g_strdup (take_member (mapping, "source-sha256"));
    self->generator = g_strdup (take_member (mapping, "generator"));
    self->date = g_strdup (take_member (mapping, "date"));
    self->prompt = g_strdup (take_member (mapping, "prompt"));
    self->sent_prompt = g_strdup (take_member (mapping, "sent-prompt"));
    self->negative_prompt = g_strdup (take_member (mapping, "negative-prompt"));
    self->style = g_strdup (take_member (mapping, "style"));
    self->model = g_strdup (take_member (mapping, "model"));
    self->licence = g_strdup (take_member (mapping, "licence"));
    if (yaml_mapping_has_member (mapping, "seed"))
        self->seed = yaml_mapping_get_int_member (mapping, "seed");

    node = yaml_mapping_get_member (mapping, "parameters");
    parameters = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING
                 ? yaml_node_get_mapping (node) : NULL;
    for (i = 0; parameters != NULL && i < yaml_mapping_get_size (parameters); i++)
    {
        const gchar *name = yaml_mapping_get_key (parameters, i);

        g_ptr_array_add (self->parameters, g_strdup (name));
        g_ptr_array_add (self->parameters, g_strdup (take_member (parameters, name)));
    }
    node = yaml_mapping_get_member (mapping, "references");
    references = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE
                 ? yaml_node_get_sequence (node) : NULL;
    for (i = 0; references != NULL && i < yaml_sequence_get_length (references); i++)
    {
        YamlNode *entry = yaml_sequence_get_element (references, i);

        if (yaml_node_get_node_type (entry) == YAML_NODE_MAPPING)
        {
            YamlMapping *fields = yaml_node_get_mapping (entry);

            add_reference (self, take_member (fields, "name"), take_member (fields, "role"),
                           g_strdup (take_member (fields, "sha256")));
        }
    }
    return TRUE;
}

LrgGeneratedAsset *
lrg_generated_asset_new_from_file (const gchar  *path,
                                   GError      **error)
{
    g_autoptr(LrgGeneratedAsset) self = NULL;
    g_autoptr(GBytes)            data = NULL;
    g_autoptr(GError)            local = NULL;
    g_autofree gchar            *record = NULL;
    g_autofree gchar            *sha256 = NULL;
    gchar                       *contents;
    gsize                        length;

    g_return_val_if_fail (path != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (!g_file_get_contents (path, &contents, &length, &local))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO, local->message);
        return NULL;
    }
    data = g_bytes_new_take (contents, length);
    record = g_strconcat (path, LRG_ASSET_PROVENANCE_SUFFIX, NULL);
    self = g_object_new (LRG_TYPE_GENERATED_ASSET, NULL);
    if (!read_provenance (self, record, error) || !take_data (self, data, NULL, error))
        return NULL;

    sha256 = g_compute_checksum_for_bytes (G_CHECKSUM_SHA256, data);
    self->modified = strcmp (sha256, self->sha256) != 0;
    if (self->modified)
    {
        g_free (self->sha256);
        self->sha256 = g_steal_pointer (&sha256);
    }
    return g_steal_pointer (&self);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* Writes a file that must not exist yet (nor be a link).  @exists: that is
 * why it failed. */
static gboolean
write_new_file (const gchar    *path,
                gconstpointer   data,
                gsize           size,
                gboolean       *exists,
                GError        **error)
{
    g_autoptr(GFile)             file = g_file_new_for_path (path);
    g_autoptr(GFileOutputStream) stream = NULL;
    g_autoptr(GError)            local = NULL;

    *exists = FALSE;
    stream = g_file_create (file, G_FILE_CREATE_NONE, NULL, &local);
    if (stream != NULL &&
        g_output_stream_write_all (G_OUTPUT_STREAM (stream), data, size, NULL, NULL, &local) &&
        g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, &local))
        return TRUE;

    if (stream != NULL)
        g_file_delete (file, NULL, NULL);      /* ours, and incomplete */
    else
        *exists = g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS);
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO,
                 "%s: %s", path, local->message);
    return FALSE;
}

gchar *
lrg_generated_asset_save (LrgGeneratedAsset  *self,
                          const gchar        *directory,
                          const gchar        *name,
                          GError            **error)
{
    g_autofree gchar *safe = NULL;
    g_autofree gchar *provenance = NULL;
    guint             number;

    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    g_return_val_if_fail (directory != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (g_mkdir_with_parents (directory, 0755) != 0)
    {
        gint saved = errno;

        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO,
                     "%s: %s", directory, g_strerror (saved));
        return NULL;
    }
    safe = lrg_asset_safe_name (name != NULL && *name != '\0' ? name : self->prompt);
    provenance = lrg_generated_asset_dup_provenance (self);

    for (number = 1; number <= MAX_NUMBER; number++)
    {
        g_autoptr(GError) local = NULL;
        g_autofree gchar *file = NULL;
        g_autofree gchar *path = NULL;
        g_autofree gchar *record = NULL;
        gconstpointer     data;
        gboolean          exists;
        gsize             size;

        file = number == 1 ? g_strconcat (safe, lrg_generated_asset_get_extension (self), NULL)
                           : g_strdup_printf ("%s-%u%s", safe, number, lrg_generated_asset_get_extension (self));
        path = g_build_filename (directory, file, NULL);
        record = g_strconcat (path, LRG_ASSET_PROVENANCE_SUFFIX, NULL);

        /* the record first: there is never an asset without one */
        if (g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK))
            continue;
        if (!write_new_file (record, provenance, strlen (provenance), &exists, &local))
        {
            if (exists)
                continue;
            g_propagate_error (error, g_steal_pointer (&local));
            return NULL;
        }
        data = g_bytes_get_data (self->data, &size);
        if (write_new_file (path, data, size, &exists, &local))
            return g_steal_pointer (&path);
        g_unlink (record);
        if (!exists)
        {
            g_propagate_error (error, g_steal_pointer (&local));
            return NULL;
        }
    }
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO,
                 "%s: every name like \"%s\" is taken", directory, safe);
    return NULL;
}

/* ==========================================================================
 * The asset
 * ========================================================================== */

LrgMeshData *
lrg_generated_asset_build_mesh (LrgGeneratedAsset  *self,
                                GError            **error)
{
    g_autoptr(LrgMeshData) mesh = NULL;
    guint                  i;
    guint                  k;

    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (self->geometry == NULL)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_UNSUPPORTED, "the asset is an image, not a model");
        return NULL;
    }

    mesh = lrg_mesh_data_new ();
    for (i = 0; i < lrg_gltf_geometry_get_primitive_count (self->geometry); i++)
    {
        g_autoptr(LrgMeshData) part = NULL;
        g_autofree gfloat     *colors = NULL;
        const guint32         *indices;
        const gfloat          *positions;
        const gfloat          *normals;
        const gfloat          *uvs;
        const guint8          *bytes;
        gfloat                 base[4];
        gfloat                 transform[6];
        guint                  n_vertices;
        guint                  n_indices;
        guint                  slot;
        gint                   material;

        positions = lrg_gltf_geometry_get_positions (self->geometry, i, &n_vertices);
        indices = lrg_gltf_geometry_get_indices (self->geometry, i, &n_indices);
        if (n_vertices == 0 || n_indices == 0)
            continue;
        material = lrg_gltf_geometry_get_primitive_material (self->geometry, i);
        /* a primitive without a material gets the slot after the last */
        slot = material >= 0 ? (guint) material : lrg_gltf_geometry_get_material_count (self->geometry);

        part = lrg_mesh_data_new ();
        lrg_mesh_data_add_vertices (part, positions, (gsize) n_vertices * 3);
        lrg_mesh_data_begin_submesh (part, lrg_gltf_geometry_get_primitive_node_name (self->geometry, i),
                                     MIN (slot, 65535));
        if (!lrg_mesh_data_add_indices (part, indices, n_indices))
        {
            g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                                 LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "the model's indices are broken");
            return NULL;
        }
        normals = lrg_gltf_geometry_get_normals (self->geometry, i);
        if (normals != NULL)
            lrg_mesh_data_set_normals (part, normals, (gsize) n_vertices * 3);
        else
            lrg_mesh_data_compute_normals (part, 180.0f);
        n_vertices = lrg_mesh_data_get_n_vertices (part);

        uvs = lrg_gltf_geometry_get_texcoords (self->geometry, i);
        if (uvs != NULL)
        {
            g_autofree gfloat *moved = g_new (gfloat, (gsize) n_vertices * 2);

            lrg_gltf_geometry_get_material_uv_transform (self->geometry, MIN (slot, 65535), transform);
            for (k = 0; k < n_vertices; k++)
            {
                moved[k * 2] = transform[0] * uvs[k * 2] + transform[1] * uvs[k * 2 + 1] + transform[2];
                moved[k * 2 + 1] = transform[3] * uvs[k * 2] + transform[4] * uvs[k * 2 + 1] + transform[5];
            }
            lrg_mesh_data_set_uvs (part, moved, (gsize) n_vertices * 2);
        }

        /* both are linear in glTF, as in a mesh */
        lrg_gltf_geometry_get_material_color (self->geometry, slot, base);
        bytes = lrg_gltf_geometry_get_colors (self->geometry, i);
        colors = g_new (gfloat, (gsize) n_vertices * 4);
        for (k = 0; k < n_vertices * 4; k++)
            colors[k] = base[k % 4] * (bytes != NULL ? bytes[k] / 255.0f : 1.0f);
        lrg_mesh_data_set_colors (part, colors, (gsize) n_vertices * 4);

        lrg_mesh_data_append (mesh, part, NULL);
    }
    for (i = 0; i < lrg_mesh_data_get_n_material_slots (mesh) &&
                i < lrg_gltf_geometry_get_material_count (self->geometry); i++)
        lrg_mesh_data_set_material_slot_name (mesh, i, lrg_gltf_geometry_get_material_name (self->geometry, i));
    return g_steal_pointer (&mesh);
}

LrgAssetKind
lrg_generated_asset_get_kind (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), LRG_ASSET_KIND_SPRITE);
    return self->kind;
}

GBytes *
lrg_generated_asset_get_data (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->data;
}

const gchar *
lrg_generated_asset_get_mime_type (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->geometry != NULL ? "model/gltf-binary" : lrg_asset_sniff_type (self->data);
}

const gchar *
lrg_generated_asset_get_extension (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->geometry != NULL ? ".glb" : ".png";
}

GrlImage *
lrg_generated_asset_get_image (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->image;
}

LrgGltfGeometry *
lrg_generated_asset_get_geometry (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->geometry;
}

gboolean
lrg_generated_asset_is_modified (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), FALSE);
    return self->modified;
}

const gchar *
lrg_generated_asset_get_generator (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->generator;
}

const gchar *
lrg_generated_asset_get_prompt (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->prompt;
}

const gchar *
lrg_generated_asset_get_sent_prompt (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->sent_prompt;
}

void
lrg_generated_asset_set_sent_prompt (LrgGeneratedAsset *self,
                                     const gchar       *prompt)
{
    g_return_if_fail (LRG_IS_GENERATED_ASSET (self));
    set_string (&self->sent_prompt, prompt);
}

const gchar *
lrg_generated_asset_get_model (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->model;
}

void
lrg_generated_asset_set_model (LrgGeneratedAsset *self,
                               const gchar       *model)
{
    g_return_if_fail (LRG_IS_GENERATED_ASSET (self));
    set_string (&self->model, model);
}

gint64
lrg_generated_asset_get_seed (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), -1);
    return self->seed;
}

void
lrg_generated_asset_set_seed (LrgGeneratedAsset *self,
                              gint64             seed)
{
    g_return_if_fail (LRG_IS_GENERATED_ASSET (self));
    self->seed = MAX (seed, -1);
}

const gchar *
lrg_generated_asset_get_date (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->date;
}

const gchar *
lrg_generated_asset_get_licence (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->licence != NULL ? self->licence : UNKNOWN_LICENCE;
}

void
lrg_generated_asset_set_default_licence (LrgGeneratedAsset *self,
                                         const gchar       *licence)
{
    g_return_if_fail (LRG_IS_GENERATED_ASSET (self));
    if (self->licence == NULL)
        set_string (&self->licence, licence);
}

const gchar *
lrg_generated_asset_get_sha256 (LrgGeneratedAsset *self)
{
    g_return_val_if_fail (LRG_IS_GENERATED_ASSET (self), NULL);
    return self->sha256;
}
