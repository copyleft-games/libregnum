/* lrg-asset-validation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <zlib.h>

#include "lrg-asset-validation.h"
#include "lrg-asset-generation-private.h"
#include "../graphics/lrg-gltf-info.h"

/* nesting allowed in JSON from outside */
#define JSON_MAX_DEPTH      (128)

#define GLB_HEADER_SIZE     (12)
#define GLB_CHUNK_HEADER    (8)
#define GLB_CHUNK_JSON      (0x4E4F534Au)

/* unpacked at a time to measure a PNG */
#define PNG_SCRATCH         (65536)
/* real progressive files have about ten */
#define JPEG_MAX_SCANS      (128)

/* values read by the animation samplers and skins of one model */
#define MAX_ANIMATION_VALUES (16777216u)

static const guint8 png_magic[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };

G_DEFINE_BOXED_TYPE (LrgAssetLimits, lrg_asset_limits, lrg_asset_limits_copy, lrg_asset_limits_free)

LrgAssetLimits *
lrg_asset_limits_new (void)
{
    LrgAssetLimits *self;

    self = g_new0 (LrgAssetLimits, 1);
    self->max_bytes = 64 * 1024 * 1024;
    self->max_dimension = 8192;
    self->max_vertices = 2000000;
    self->max_triangles = 2000000;
    self->max_images = 64;
    return self;
}

LrgAssetLimits *
lrg_asset_limits_copy (const LrgAssetLimits *self)
{
    g_return_val_if_fail (self != NULL, NULL);
    return g_memdup2 (self, sizeof (LrgAssetLimits));
}

void
lrg_asset_limits_free (LrgAssetLimits *self)
{
    g_free (self);
}

static gboolean
invalid (GError      **error,
         const gchar  *message)
{
    g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                         LRG_ASSET_GENERATION_ERROR_INVALID_DATA, message);
    return FALSE;
}

static gboolean
check_bytes (GBytes                *data,
             const LrgAssetLimits  *limits,
             GError               **error)
{
    if (g_bytes_get_size (data) <= limits->max_bytes)
        return TRUE;
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                 "the file has %" G_GSIZE_FORMAT " bytes, more than the %" G_GUINT64_FORMAT " allowed",
                 g_bytes_get_size (data), limits->max_bytes);
    return FALSE;
}

const gchar *
lrg_asset_sniff_type (GBytes *data)
{
    const guint8 *bytes;
    gsize         size;

    g_return_val_if_fail (data != NULL, NULL);

    bytes = g_bytes_get_data (data, &size);
    if (size >= 8 && memcmp (bytes, png_magic, 8) == 0)
        return "image/png";
    if (size >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff)
        return "image/jpeg";
    if (size >= 12 && memcmp (bytes, "RIFF", 4) == 0 && memcmp (bytes + 8, "WEBP", 4) == 0)
        return "image/webp";
    if (size >= 6 && (memcmp (bytes, "GIF87a", 6) == 0 || memcmp (bytes, "GIF89a", 6) == 0))
        return "image/gif";
    if (size >= 4 && memcmp (bytes, "glTF", 4) == 0)
        return "model/gltf-binary";
    return NULL;
}

/* ==========================================================================
 * Images
 * ========================================================================== */

static guint32
read_be32 (const guint8 *p)
{
    return ((guint32) p[0] << 24) | ((guint32) p[1] << 16) | ((guint32) p[2] << 8) | p[3];
}

static guint32
read_le32 (const guint8 *p)
{
    return ((guint32) p[3] << 24) | ((guint32) p[2] << 16) | ((guint32) p[1] << 8) | p[0];
}

/* the bytes of the pixels before compression, with the filter byte of each
 * row; 0 for a header that is not allowed */
static guint64
png_raw_size (const guint8 *header)
{
    static const guint8 channels[7] = { 1, 0, 3, 1, 2, 0, 4 };
    /* the passes of Adam7: first column and row, steps */
    static const guint8 passes[7][4] = {
        { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 }, { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 }
    };
    guint64 width = read_be32 (header);
    guint64 height = read_be32 (header + 4);
    guint8  depth = header[8];
    guint8  type = header[9];
    guint64 bits;
    guint64 size = 0;
    guint   i;

    if (width == 0 || height == 0 || width > G_MAXINT32 || height > G_MAXINT32 || type > 6 || channels[type] == 0 ||
        (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) ||
        header[10] != 0 || header[11] != 0 || header[12] > 1)
        return 0;
    bits = (guint64) depth * channels[type];
    if (header[12] == 0)
        return height > G_MAXUINT64 / ((width * bits + 7) / 8 + 1) ? 0 : height * ((width * bits + 7) / 8 + 1);
    for (i = 0; i < 7; i++)
    {
        guint64 columns = (width + passes[i][2] - 1 - passes[i][0]) / passes[i][2];
        guint64 rows = (height + passes[i][3] - 1 - passes[i][1]) / passes[i][3];

        if (columns == 0 || rows == 0)
            continue;
        if (rows > (G_MAXUINT64 - size) / ((columns * bits + 7) / 8 + 1))
            return 0;
        size += rows * ((columns * bits + 7) / 8 + 1);
    }
    return size;
}

/* the size in the header; every chunk whole and with the right checksum */
static gboolean
inspect_png (const guint8  *data,
             gsize          size,
             guint32       *width,
             guint32       *height,
             GError       **error)
{
    gsize    at;
    gboolean first;
    gboolean pixels;

    first = TRUE;
    pixels = FALSE;
    for (at = 8; size - at >= 12; )
    {
        guint32       length = read_be32 (data + at);
        const guint8 *type = data + at + 4;

        if (length > size - at - 12)
            return invalid (error, "the PNG is truncated");
        if ((guint32) crc32 (0, type, length + 4) != read_be32 (type + 4 + length))
            return invalid (error, "the PNG is damaged (a checksum is wrong)");
        if (first)
        {
            if (memcmp (type, "IHDR", 4) != 0 || length != 13)
                return invalid (error, "the PNG has no header");
            *width = read_be32 (type + 4);
            *height = read_be32 (type + 8);
            first = FALSE;
        }
        else if (memcmp (type, "IDAT", 4) == 0)
        {
            pixels = TRUE;
        }
        else if (memcmp (type, "IEND", 4) == 0)
        {
            return pixels || invalid (error, "the PNG has no pixels");
        }
        at += (gsize) length + 12;
    }
    return invalid (error, "the PNG is truncated");
}

/* The compressed pixels of a PNG inspect_png() accepted hold as much as the
 * header says.  The decoder unpacks all there is before it looks: a file of
 * a few MB could take GBs. */
static gboolean
check_png_pixels (const guint8  *data,
                  GError       **error)
{
    g_autofree guint8 *scratch = g_malloc (PNG_SCRATCH);
    z_stream           stream;
    guint64            expected = png_raw_size (data + 16);
    guint64            total = 0;
    gsize              at;
    gint               status = Z_OK;

    if (expected == 0)
        return invalid (error, "the PNG's header is damaged");
    memset (&stream, 0, sizeof (stream));
    if (inflateInit (&stream) != Z_OK)
        return invalid (error, "the PNG cannot be unpacked");
    for (at = 8; memcmp (data + at + 4, "IEND", 4) != 0 && status == Z_OK && total <= expected;
         at += (gsize) read_be32 (data + at) + 12)
    {
        if (memcmp (data + at + 4, "IDAT", 4) != 0)
            continue;
        stream.next_in = (Bytef *) (data + at + 8);
        stream.avail_in = read_be32 (data + at);
        do
        {
            stream.next_out = scratch;
            stream.avail_out = PNG_SCRATCH;
            status = inflate (&stream, Z_NO_FLUSH);
            total += PNG_SCRATCH - stream.avail_out;
        }
        while (status == Z_OK && stream.avail_out == 0 && total <= expected);
        if (status == Z_BUF_ERROR)
            status = Z_OK;      /* it wants the next chunk */
    }
    inflateEnd (&stream);
    if (total > expected)
        return invalid (error, "the PNG has more pixels than its header says");
    if (total < expected || status != Z_STREAM_END)
        return invalid (error, "the PNG's pixels are damaged");
    return TRUE;
}

/* SOF0..SOF15 without DHT (c4), JPG (c8) and DAC (cc) */
static gboolean
is_frame_marker (guint8 marker)
{
    return marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc;
}

/* the size in the frame header, which must come before the pixels */
static gboolean
inspect_jpeg (const guint8  *data,
              gsize          size,
              guint32       *width,
              guint32       *height,
              GError       **error)
{
    gsize at;

    for (at = 2; at + 4 <= size; )
    {
        guint8 marker;
        guint  length;

        if (data[at] != 0xff)
            return invalid (error, "the JPEG is damaged");
        marker = data[at + 1];
        if (marker == 0xff)
        {
            at++;
            continue;
        }
        if (marker == 0xd9 || marker == 0xda)
            break;
        length = ((guint) data[at + 2] << 8) | data[at + 3];
        if (length < 2 || length > size - at - 2)
            return invalid (error, "the JPEG is truncated");
        if (is_frame_marker (marker))
        {
            if (length < 8)
                return invalid (error, "the JPEG is damaged");
            *height = ((guint32) data[at + 5] << 8) | data[at + 6];
            *width = ((guint32) data[at + 7] << 8) | data[at + 8];
            return TRUE;
        }
        at += (gsize) length + 2;
    }
    return invalid (error, "the JPEG has no frame");
}

/* every segment of a JPEG as far as its end; one frame, not too many scans */
static gboolean
check_jpeg_pixels (const guint8  *data,
                   gsize          size,
                   GError       **error)
{
    gsize at = 2;
    guint frames = 0;
    guint scans = 0;

    while (at + 2 <= size)
    {
        guint8 marker = data[at + 1];
        guint  length;

        if (data[at] != 0xff)
            return invalid (error, "the JPEG is damaged");
        if (marker == 0xff)
        {
            at++;
            continue;
        }
        if (marker == 0xd9)
            return scans > 0 || invalid (error, "the JPEG has no pixels");
        if (at + 4 > size)
            break;
        length = ((guint) data[at + 2] << 8) | data[at + 3];
        if (length < 2 || length > size - at - 2)
            break;
        /* a second frame could have another size than the one checked */
        if (is_frame_marker (marker) && ++frames > 1)
            return invalid (error, "the JPEG has more than one frame");
        at += (gsize) length + 2;
        if (marker != 0xda)
            continue;
        /* each scan makes the decoder visit every block again */
        if (++scans > JPEG_MAX_SCANS)
            return invalid (error, "the JPEG has too many scans");
        /* the pixels, up to a marker that is no stuffed zero and no restart */
        while (at + 2 <= size && (data[at] != 0xff || data[at + 1] == 0 ||
                                  (data[at + 1] >= 0xd0 && data[at + 1] <= 0xd7)))
            at++;
    }
    return invalid (error, "the JPEG is truncated");
}

GrlImage *
lrg_asset_validate_image (GBytes                *data,
                          const LrgAssetLimits  *limits,
                          GError               **error)
{
    g_autoptr(LrgAssetLimits) defaults = NULL;
    g_autoptr(GrlImage)       image = NULL;
    const guint8             *bytes;
    const gchar              *type;
    gboolean                  png;
    guint32                   width = 0;
    guint32                   height = 0;
    gsize                     size;

    g_return_val_if_fail (data != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (limits == NULL)
        limits = defaults = lrg_asset_limits_new ();
    if (!check_bytes (data, limits, error))
        return NULL;

    bytes = g_bytes_get_data (data, &size);
    type = lrg_asset_sniff_type (data);
    png = g_strcmp0 (type, "image/png") == 0;
    if (!png && g_strcmp0 (type, "image/jpeg") != 0)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                     "not a PNG or JPEG image (%s)", type != NULL ? type : "unknown format");
        return NULL;
    }
    if (png ? !inspect_png (bytes, size, &width, &height, error)
            : !inspect_jpeg (bytes, size, &width, &height, error))
        return NULL;
    if (width == 0 || height == 0)
    {
        invalid (error, "the image has no size");
        return NULL;
    }
    if (width > limits->max_dimension || height > limits->max_dimension)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                     "the image is %u x %u pixels, more than the %u allowed",
                     width, height, limits->max_dimension);
        return NULL;
    }
    if (png ? !check_png_pixels (bytes, error) : !check_jpeg_pixels (bytes, size, error))
        return NULL;

    image = grl_image_new_from_memory (png ? ".png" : ".jpg", bytes, size);
    if (image == NULL || !grl_image_is_valid (image) ||
        (guint32) grl_image_get_width (image) != width ||
        (guint32) grl_image_get_height (image) != height)
    {
        invalid (error, "the image does not decode");
        return NULL;
    }
    return g_steal_pointer (&image);
}

/* ==========================================================================
 * JSON
 * ========================================================================== */

JsonNode *
_lrg_asset_parse_json (const gchar  *text,
                       gsize         length,
                       GError      **error)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autoptr(GError)     local = NULL;
    JsonNode             *root;
    gboolean              quoted;
    gsize                 i;
    gint                  depth;

    quoted = FALSE;
    depth = 0;
    for (i = 0; i < length; i++)
    {
        gchar c = text[i];

        if (quoted)
        {
            if (c == '\\')
                i++;
            else if (c == '"')
                quoted = FALSE;
        }
        else if (c == '"')
            quoted = TRUE;
        else if (c == '/' || c == '\'')
        {
            /* comments and '...' are no JSON, but the parser may take them
             * and then sees other brackets than this loop */
            invalid (error, "not valid JSON: a character outside of a string");
            return NULL;
        }
        else if (c == '[' || c == '{')
        {
            if (++depth > JSON_MAX_DEPTH)
            {
                invalid (error, "the JSON is nested too deeply");
                return NULL;
            }
        }
        else if (c == ']' || c == '}')
            depth--;
    }

    parser = json_parser_new ();
    if (length > G_MAXSSIZE || !json_parser_load_from_data (parser, text, (gssize) length, &local))
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                     "not valid JSON: %s", local != NULL ? local->message : "too long");
        return NULL;
    }
    root = json_parser_get_root (parser);
    if (root == NULL || !(JSON_NODE_HOLDS_OBJECT (root) || JSON_NODE_HOLDS_ARRAY (root)))
    {
        invalid (error, "the JSON is neither an object nor an array");
        return NULL;
    }
    return json_parser_steal_root (parser);
}

/* ==========================================================================
 * Models
 * ========================================================================== */

/* the elements of an array member; 0 when it is missing or no array */
static guint
array_size (JsonObject  *object,
            const gchar *name,
            JsonArray  **array)
{
    JsonNode *node;

    *array = NULL;
    node = object != NULL ? json_object_get_member (object, name) : NULL;
    if (node == NULL || !JSON_NODE_HOLDS_ARRAY (node))
        return 0;
    *array = json_node_get_array (node);
    return json_array_get_length (*array);
}

static JsonObject *
element_object (JsonArray *array,
                guint      index)
{
    JsonNode *node;

    if (array == NULL || index >= json_array_get_length (array))
        return NULL;
    node = json_array_get_element (array, index);
    return JSON_NODE_HOLDS_OBJECT (node) ? json_node_get_object (node) : NULL;
}

static JsonObject *
member_object (JsonObject  *object,
               const gchar *name)
{
    JsonNode *node;

    node = object != NULL ? json_object_get_member (object, name) : NULL;
    return node != NULL && JSON_NODE_HOLDS_OBJECT (node) ? json_node_get_object (node) : NULL;
}

/* an integer member, @fallback when it is missing, negative or no integer */
static gint64
member_int (JsonObject  *object,
            const gchar *name,
            gint64       fallback)
{
    JsonNode *node;
    gint64    value;

    node = object != NULL ? json_object_get_member (object, name) : NULL;
    if (node == NULL || !JSON_NODE_HOLDS_VALUE (node) || json_node_get_value_type (node) != G_TYPE_INT64)
        return fallback;
    value = json_node_get_int (node);
    return value >= 0 ? value : fallback;
}

/* how many elements the accessor @name of @object names declares; at most
 * G_MAXINT32, so sums of them do not overflow, which is also what a count
 * that makes no sense counts as */
static guint64
accessor_count (JsonArray   *accessors,
                JsonObject  *object,
                const gchar *name)
{
    gint64 index;

    index = member_int (object, name, -1);
    if (index < 0 || index > G_MAXINT32)
        return 0;
    return MIN ((guint64) member_int (element_object (accessors, (guint) index), "count", G_MAXINT32),
                (guint64) G_MAXINT32);
}

/* the array @member of every element of the array @name holds indices only:
 * the reader takes that for granted */
static gboolean
check_indices (JsonObject   *root,
               const gchar  *name,
               const gchar  *member,
               GError      **error)
{
    JsonArray *array;
    JsonArray *indices;
    guint      n;
    guint      n_indices;
    guint      i;
    guint      k;

    n = array_size (root, name, &array);
    for (i = 0; i < n; i++)
    {
        n_indices = array_size (element_object (array, i), member, &indices);
        for (k = 0; k < n_indices; k++)
        {
            JsonNode *node = json_array_get_element (indices, k);

            if (!JSON_NODE_HOLDS_VALUE (node) || json_node_get_value_type (node) != G_TYPE_INT64)
            {
                g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                             "the model's %s have %s that are no indices", name, member);
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* everything is in the file, and in a form the engine reads */
static gboolean
check_model_references (JsonObject  *root,
                        GError     **error)
{
    static const gchar * const files[] = { "buffers", "images" };
    static const gchar * const unreadable[] = {
        "KHR_draco_mesh_compression", "EXT_meshopt_compression", "KHR_meshopt_compression",
        "KHR_texture_basisu", "EXT_texture_webp", "EXT_texture_avif", NULL
    };
    JsonArray *array;
    guint      n;
    guint      i;
    guint      f;

    for (f = 0; f < G_N_ELEMENTS (files); f++)
    {
        n = array_size (root, files[f], &array);
        for (i = 0; i < n; i++)
        {
            JsonObject  *object = element_object (array, i);
            JsonNode    *uri = object != NULL ? json_object_get_member (object, "uri") : NULL;
            const gchar *text = uri != NULL && JSON_NODE_HOLDS_VALUE (uri) ? json_node_get_string (uri) : NULL;

            if (uri != NULL && (text == NULL || g_ascii_strncasecmp (text, "data:", 5) != 0))
                return invalid (error, "the model refers to another file");
        }
    }
    n = array_size (root, "extensionsRequired", &array);
    for (i = 0; i < n; i++)
    {
        JsonNode    *node = json_array_get_element (array, i);
        const gchar *name = JSON_NODE_HOLDS_VALUE (node) ? json_node_get_string (node) : NULL;

        if (name != NULL && g_strv_contains (unreadable, name))
        {
            g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                         "the model needs %s, which cannot be read", name);
            return FALSE;
        }
    }
    /* data that is not in the file would be zeros of any declared size */
    n = array_size (root, "accessors", &array);
    for (i = 0; i < n; i++)
    {
        JsonObject *object = element_object (array, i);

        if (object == NULL || !json_object_has_member (object, "bufferView"))
            return invalid (error, "the model has geometry without data");
    }
    return check_indices (root, "scenes", "nodes", error) && check_indices (root, "nodes", "children", error) &&
           check_indices (root, "skins", "joints", error);
}

/* the geometry as declared, before any of it is read */
static gboolean
check_model_budget (JsonObject            *root,
                    const LrgAssetLimits  *limits,
                    GError               **error)
{
    JsonArray *accessors;
    JsonArray *nodes;
    JsonArray *meshes;
    JsonArray *images;
    JsonArray *animations;
    JsonArray *skins;
    guint64    vertices = 0;
    guint64    corners = 0;
    guint64    values = 0;
    guint      n;
    guint      i;
    guint      k;

    array_size (root, "accessors", &accessors);
    array_size (root, "meshes", &meshes);
    n = array_size (root, "nodes", &nodes);
    for (i = 0; i < n; i++)
    {
        JsonArray *primitives;
        gint64     mesh = member_int (element_object (nodes, i), "mesh", -1);
        guint      n_primitives;

        if (mesh < 0 || mesh > G_MAXINT32)
            continue;
        n_primitives = array_size (element_object (meshes, (guint) mesh), "primitives", &primitives);
        for (k = 0; k < n_primitives; k++)
        {
            JsonObject *primitive = element_object (primitives, k);
            JsonArray  *targets;
            gint64      mode = member_int (primitive, "mode", 4);
            guint64     count;
            guint64     indices;

            count = accessor_count (accessors, member_object (primitive, "attributes"), "POSITION");
            vertices += count * (1 + (guint64) array_size (primitive, "targets", &targets));
            indices = primitive != NULL && json_object_has_member (primitive, "indices")
                      ? accessor_count (accessors, primitive, "indices") : count;
            /* a strip or fan gives a triangle per index */
            corners += mode == 5 || mode == 6 ? indices * 3 : indices;
            if (vertices > limits->max_vertices || corners / 3 > limits->max_triangles)
            {
                g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                             "the model has more than %u vertices or %u triangles",
                             limits->max_vertices, limits->max_triangles);
                return FALSE;
            }
        }
    }

    n = array_size (root, "images", &images);
    if (n > limits->max_images)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                     "the model has %u images, more than the %u allowed", n, limits->max_images);
        return FALSE;
    }

    /* samplers and skins may all read the same accessor */
    n = array_size (root, "animations", &animations);
    for (i = 0; i < n; i++)
    {
        JsonArray *samplers;
        guint      n_samplers = array_size (element_object (animations, i), "samplers", &samplers);

        for (k = 0; k < n_samplers && values <= MAX_ANIMATION_VALUES; k++)
            values += accessor_count (accessors, element_object (samplers, k), "input") +
                      accessor_count (accessors, element_object (samplers, k), "output");
    }
    n = array_size (root, "skins", &skins);
    for (i = 0; i < n && values <= MAX_ANIMATION_VALUES; i++)
        values += accessor_count (accessors, element_object (skins, i), "inverseBindMatrices");
    if (values > MAX_ANIMATION_VALUES)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                             "the model has too much animation data");
        return FALSE;
    }
    return TRUE;
}

/* the JSON of a GLB whose lengths agree */
static JsonNode *
read_glb_json (GBytes  *data,
               GError **error)
{
    const guint8 *bytes;
    gsize         size;
    guint32       length;

    bytes = g_bytes_get_data (data, &size);
    if (size < GLB_HEADER_SIZE + GLB_CHUNK_HEADER || memcmp (bytes, "glTF", 4) != 0)
    {
        invalid (error, "not a binary glTF file (GLB)");
        return NULL;
    }
    if (read_le32 (bytes + 4) != 2)
    {
        invalid (error, "not a glTF 2.0 file");
        return NULL;
    }
    if (read_le32 (bytes + 8) != size)
    {
        invalid (error, "the model is truncated or has data after its end");
        return NULL;
    }
    length = read_le32 (bytes + GLB_HEADER_SIZE);
    if (read_le32 (bytes + GLB_HEADER_SIZE + 4) != GLB_CHUNK_JSON ||
        length > size - GLB_HEADER_SIZE - GLB_CHUNK_HEADER)
    {
        invalid (error, "the model has no description");
        return NULL;
    }
    return _lrg_asset_parse_json ((const gchar *) bytes + GLB_HEADER_SIZE + GLB_CHUNK_HEADER, length, error);
}

LrgGltfGeometry *
lrg_asset_validate_model (GBytes                *data,
                          const LrgAssetLimits  *limits,
                          GError               **error)
{
    g_autoptr(LrgAssetLimits)  defaults = NULL;
    g_autoptr(JsonNode)        root = NULL;
    g_autoptr(LrgGltfInfo)     info = NULL;
    g_autoptr(LrgGltfGeometry) geometry = NULL;
    g_autoptr(GError)          local = NULL;
    gfloat                     min[3];
    gfloat                     max[3];
    guint                      i;

    g_return_val_if_fail (data != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (limits == NULL)
        limits = defaults = lrg_asset_limits_new ();
    if (!check_bytes (data, limits, error))
        return NULL;
    root = read_glb_json (data, error);
    if (root == NULL)
        return NULL;
    if (!JSON_NODE_HOLDS_OBJECT (root))
    {
        invalid (error, "the model has no description");
        return NULL;
    }
    if (!check_model_references (json_node_get_object (root), error))
        return NULL;

    /* LrgGltfInfo first: it refuses broken structure (a node with two
     * parents), so that each node is counted once below */
    info = lrg_gltf_info_new_from_bytes (data, &local);
    if (info != NULL && lrg_gltf_info_get_uses_draco (info))
    {
        invalid (error, "the model is Draco compressed, which cannot be read");
        return NULL;
    }
    if (info != NULL)
    {
        if (!check_model_budget (json_node_get_object (root), limits, error))
            return NULL;
        geometry = lrg_gltf_geometry_new_from_bytes (data, NULL, &local);
    }
    if (geometry == NULL)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                     "the model cannot be read: %s", local->message);
        return NULL;
    }

    if (lrg_gltf_geometry_get_triangle_count (geometry) == 0)
    {
        invalid (error, "the model has no triangles");
        return NULL;
    }
    for (i = 0; i < lrg_gltf_geometry_get_primitive_count (geometry); i++)
    {
        const gfloat *positions;
        guint         n;
        guint         k;

        positions = lrg_gltf_geometry_get_positions (geometry, i, &n);
        for (k = 0; k < n * 3; k++)
        {
            if (!isfinite (positions[k]))
            {
                invalid (error, "the model has a vertex that is not finite");
                return NULL;
            }
        }
    }
    if (!lrg_gltf_geometry_get_bounds (geometry, min, max) ||
        MAX (MAX (max[0] - min[0], max[1] - min[1]), max[2] - min[2]) <= 0.0f)
    {
        invalid (error, "the model has no extent");
        return NULL;
    }

    for (i = 0; i < lrg_gltf_geometry_get_image_count (geometry); i++)
    {
        g_autoptr(GBytes)   file = NULL;
        g_autoptr(GrlImage) image = NULL;

        file = lrg_gltf_geometry_get_image_data (geometry, i, NULL, &local);
        if (file == NULL)
        {
            g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
                         "image %u of the model cannot be read: %s", i, local->message);
            return NULL;
        }
        image = lrg_asset_validate_image (file, limits, error);
        if (image == NULL)
        {
            g_prefix_error (error, "image %u of the model: ", i);
            return NULL;
        }
    }
    return g_steal_pointer (&geometry);
}
