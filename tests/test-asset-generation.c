/* test-asset-generation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Asset generation without a service: the offline mock, and an HTTP
 * server in this process on a loopback port that answers as each case
 * scripts it, well or badly. No request leaves the machine. No window.
 */

#include <locale.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif
#include <json-glib/json-glib.h>
#include <libregnum.h>

#define SECRET "s3cret-key-0123456789"

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static const guint8 *
pixel_at (GrlImage *image,
          gint      x,
          gint      y)
{
    return grl_image_get_pixels (image, NULL) + (y * grl_image_get_width (image) + x) * 4;
}

static GrlImage *
filled_image (gint  width,
              gint  height,
              guint rgb)
{
    g_autofree guint8 *pixels = g_malloc (width * height * 4);
    gint               i;

    for (i = 0; i < width * height; i++)
    {
        pixels[i * 4] = (rgb >> 16) & 0xff;
        pixels[i * 4 + 1] = (rgb >> 8) & 0xff;
        pixels[i * 4 + 2] = rgb & 0xff;
        pixels[i * 4 + 3] = 255;
    }
    return grl_image_new_from_pixels (width, height, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
}

static void
fill_rect (GrlImage *image,
           gint      x0,
           gint      y0,
           gint      width,
           gint      height,
           guint     rgb)
{
    gint x;
    gint y;

    for (y = y0; y < y0 + height; y++)
    {
        for (x = x0; x < x0 + width; x++)
        {
            guint8 *p = (guint8 *) pixel_at (image, x, y);

            p[0] = (rgb >> 16) & 0xff;
            p[1] = (rgb >> 8) & 0xff;
            p[2] = rgb & 0xff;
        }
    }
}

static GBytes *
image_bytes (GrlImage *image)
{
    gsize   size;
    guint8 *png = grl_image_export_to_memory (image, ".png", &size);

    g_assert_nonnull (png);
    return g_bytes_new_take (png, size);
}

/* a red square on magenta */
static GBytes *
sample_png (void)
{
    g_autoptr(GrlImage) image = filled_image (64, 64, 0xff00ff);

    fill_rect (image, 16, 16, 32, 32, 0xc02010);
    return image_bytes (image);
}

static GBytes *
sample_glb (void)
{
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "a rock");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(GError)                error = NULL;

    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_assert_no_error (error);
    return g_bytes_ref (lrg_generated_asset_get_data (asset));
}

/* a GLB of @json and @binary */
static GBytes *
make_glb (const gchar *json,
          gconstpointer binary,
          guint        n_binary)
{
    GByteArray *glb = g_byte_array_new ();
    guint32     words[3];
    guint       padded = ((guint) strlen (json) + 3) / 4 * 4;
    guint       i;

    words[0] = GUINT32_TO_LE (0x46546C67u);
    words[1] = GUINT32_TO_LE (2);
    words[2] = GUINT32_TO_LE (12 + 8 + padded + (n_binary != 0 ? 8 + n_binary : 0));
    g_byte_array_append (glb, (const guint8 *) words, 12);
    words[0] = GUINT32_TO_LE (padded);
    words[1] = GUINT32_TO_LE (0x4E4F534Au);
    g_byte_array_append (glb, (const guint8 *) words, 8);
    g_byte_array_append (glb, (const guint8 *) json, (guint) strlen (json));
    for (i = (guint) strlen (json); i < padded; i++)
        g_byte_array_append (glb, (const guint8 *) " ", 1);
    if (n_binary != 0)
    {
        words[0] = GUINT32_TO_LE (n_binary);
        words[1] = GUINT32_TO_LE (0x004E4942u);
        g_byte_array_append (glb, (const guint8 *) words, 8);
        g_byte_array_append (glb, binary, n_binary);
    }
    return g_byte_array_free_to_bytes (glb);
}

static gchar *
make_temp_dir (void)
{
    g_autoptr(GError) error = NULL;
    gchar            *dir = g_dir_make_tmp ("lrg-asset-generation-XXXXXX", &error);

    g_assert_no_error (error);
    return dir;
}

static void
remove_dir (const gchar *path)
{
    g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
    const gchar    *name;

    while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
        g_autofree gchar *file = g_build_filename (path, name, NULL);

        if (g_file_test (file, G_FILE_TEST_IS_DIR) && !g_file_test (file, G_FILE_TEST_IS_SYMLINK))
            remove_dir (file);
        else
            g_unlink (file);
    }
    g_rmdir (path);
}

/* one asynchronous generation, run to its end */
typedef struct
{
    GMainLoop         *loop;
    LrgGeneratedAsset *asset;
    GError            *error;
    guint              reports;
    gdouble            last;
    gdouble            at_callback;
    GCancellable      *cancel_on_report;
} Run;

static void
on_progress (LrgAssetProgress *progress,
             gdouble           fraction,
             const gchar      *stage,
             gpointer          user_data)
{
    Run *run = user_data;

    g_assert_cmpfloat (fraction, >=, run->last);
    g_assert_cmpfloat (fraction, <=, 1.0);
    g_assert_nonnull (stage);
    run->last = fraction;
    run->reports++;
    if (run->cancel_on_report != NULL)
        g_cancellable_cancel (run->cancel_on_report);
}

static void
on_generated (GObject      *source,
              GAsyncResult *result,
              gpointer      user_data)
{
    Run *run = user_data;

    run->asset = lrg_asset_generator_generate_finish (LRG_ASSET_GENERATOR (source), result, &run->error);
    run->at_callback = run->last;
    g_main_loop_quit (run->loop);
}

static void
run_generation (Run             *run,
                gpointer         generator,
                LrgAssetRequest *request,
                GCancellable    *cancellable)
{
    g_autoptr(LrgAssetProgress) progress = lrg_asset_progress_new ();

    run->loop = g_main_loop_new (NULL, FALSE);
    g_signal_connect (progress, "changed", G_CALLBACK (on_progress), run);
    lrg_asset_generator_generate_async (LRG_ASSET_GENERATOR (generator), request, progress, cancellable,
                                        on_generated, run);
    g_main_loop_run (run->loop);
    g_main_loop_unref (run->loop);
    g_signal_handlers_disconnect_by_data (progress, run);
}

/* ==========================================================================
 * Names, prompts, requests
 * ========================================================================== */

static void
test_safe_name (void)
{
    static const gchar * const cases[][2] = {
        { "A wooden barrel", "a-wooden-barrel" },
        { "../../etc/passwd", "etc-passwd" },
        { "..", "asset" },
        { "", "asset" },
        { "/", "asset" },
        { "C:\\Windows\\x", "c-windows-x" },
        { "  tab\tand\nline  ", "tab-and-line" },
        { "CON", "_con" },
        { "lpt1", "_lpt1" },
        { "console", "console" },
        { "\xc3\xa9t\xc3\xa9", "t" },
        { "under_score-1", "under_score-1" }
    };
    g_autofree gchar *none = lrg_asset_safe_name (NULL);
    g_autofree gchar *many = g_strnfill (500, 'x');
    g_autofree gchar *cut = lrg_asset_safe_name (many);
    guint             i;

    for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        g_autofree gchar *name = lrg_asset_safe_name (cases[i][0]);

        g_assert_cmpstr (name, ==, cases[i][1]);
    }
    g_assert_cmpstr (none, ==, "asset");
    g_assert_cmpuint (strlen (cut), ==, 64);
}

static void
test_prompt (void)
{
    g_autoptr(LrgAssetRequest) request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "a ${style} [fox]");
    g_autoptr(GError)          error = NULL;
    g_autoptr(LrgAssetRequest) picture = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, NULL);
    g_autofree gchar          *wordless = NULL;
    g_autofree gchar          *plain = NULL;
    g_autofree gchar          *styled = NULL;
    g_autofree gchar          *custom = NULL;
    g_autofree gchar          *bad = NULL;
    g_autofree gchar          *open = NULL;

    /* the prompt's own text stays as it is, the style's part is dropped */
    plain = lrg_asset_request_build_prompt (request, &error);
    g_assert_no_error (error);
    g_assert_true (g_str_has_prefix (plain, "a ${style} [fox]. A single game sprite"));
    g_assert_nonnull (strstr (plain, "magenta (#FF00FF) background"));

    g_object_set (request, "style", "16-bit pixel art", NULL);
    g_object_set (lrg_asset_request_get_cleanup (request), "key-color", 0x12ab34u, NULL);
    styled = lrg_asset_request_build_prompt (request, &error);
    g_assert_no_error (error);
    g_assert_true (g_str_has_prefix (styled, "a ${style} [fox], 16-bit pixel art. "));
    g_assert_nonnull (strstr (styled, "#12AB34 background"));

    /* nothing about a background that stays */
    lrg_asset_request_set_cleanup (request, NULL);
    g_object_set (request, "template", "$$5 $[${kind}$] ${width}x[${height} high][ on ${key_color}]", "width", 32, NULL);
    custom = lrg_asset_request_build_prompt (request, &error);
    g_assert_no_error (error);
    g_assert_cmpstr (custom, ==, "$5 [sprite] 32x");

    /* a picture without words leaves no separators behind */
    wordless = lrg_asset_request_build_prompt (picture, &error);
    g_assert_no_error (error);
    g_assert_true (g_str_has_prefix (wordless, "A single game sprite"));

    g_object_set (request, "template", "${prompt} ${nonsense}", NULL);
    bad = lrg_asset_request_build_prompt (request, &error);
    g_assert_null (bad);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
    g_assert_nonnull (strstr (error->message, "nonsense"));
    g_clear_error (&error);
    g_object_set (request, "template", "${prompt} [and", NULL);
    open = lrg_asset_request_build_prompt (request, &error);
    g_assert_null (open);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
}

static void
test_request (void)
{
    g_autoptr(LrgAssetRequest) request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, NULL);
    g_autoptr(LrgAssetRequest) copy = NULL;
    g_autoptr(GBytes)          png = sample_png ();
    g_autoptr(GBytes)          junk = g_bytes_new_static ("not an image", 12);
    g_autoptr(GError)          error = NULL;
    g_auto(GStrv)              names = NULL;
    const gchar               *mime;
    const gchar               *role;
    const gchar               *name;

    g_assert_false (lrg_asset_request_validate (request, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
    g_clear_error (&error);

    g_assert_false (lrg_asset_request_add_reference (request, junk, NULL, NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
    g_clear_error (&error);
    g_assert_false (lrg_asset_request_add_reference_file (request, "/nonexistent/x.png", NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO);
    g_clear_error (&error);

    /* a picture alone is enough; its directory is not kept */
    g_assert_true (lrg_asset_request_add_reference (request, png, "front", "/home/someone/duck.png", &error));
    g_assert_no_error (error);
    g_assert_true (lrg_asset_request_validate (request, &error));
    lrg_asset_request_set_parameter (request, "steps", "30");
    lrg_asset_request_set_parameter (request, "gone", "1");
    lrg_asset_request_set_parameter (request, "gone", NULL);
    g_object_set (request, "seed", (gint64) 7, "licence", "CC0", NULL);

    copy = lrg_asset_request_copy (request);
    g_object_set (request, "seed", (gint64) 8, NULL);
    lrg_asset_request_set_parameter (request, "steps", "31");
    g_assert_cmpint (lrg_asset_request_get_seed (copy), ==, 7);
    g_assert_cmpstr (lrg_asset_request_get_parameter (copy, "steps"), ==, "30");
    g_assert_cmpstr (lrg_asset_request_get_licence (copy), ==, "CC0");
    g_assert_cmpuint (lrg_asset_request_get_n_references (copy), ==, 1);
    g_assert_true (g_bytes_equal (lrg_asset_request_get_reference (copy, 0, &mime, &role, &name), png));
    g_assert_cmpstr (mime, ==, "image/png");
    g_assert_cmpstr (role, ==, "front");
    g_assert_cmpstr (name, ==, "duck.png");
    g_assert_null (lrg_asset_request_get_reference (copy, 1, &mime, NULL, NULL));
    names = lrg_asset_request_list_parameters (copy);
    g_assert_cmpuint (g_strv_length (names), ==, 1);

    /* a file name that is no UTF-8 is recorded as well as it can be; a
     * prompt like that is refused, no service could read it */
    g_assert_true (lrg_asset_request_add_reference (copy, png, NULL, "d\xffuck.png", &error));
    lrg_asset_request_get_reference (copy, 1, NULL, NULL, &name);
    g_assert_true (g_utf8_validate (name, -1, NULL));
    g_assert_true (lrg_asset_request_validate (copy, &error));
    lrg_asset_request_set_parameter (copy, "steps", "3\xff");
    g_assert_false (lrg_asset_request_validate (copy, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
    g_clear_error (&error);
    lrg_asset_request_set_parameter (copy, "steps", NULL);
    g_object_set (copy, "prompt", "a d\xffuck", NULL);
    g_assert_false (lrg_asset_request_validate (copy, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
}

/* ==========================================================================
 * Validation
 * ========================================================================== */

static void
expect_bad_image (GBytes               *data,
                  const LrgAssetLimits *limits,
                  gint                  code)
{
    g_autoptr(GError)   error = NULL;
    g_autoptr(GrlImage) image = lrg_asset_validate_image (data, limits, &error);

    g_assert_null (image);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, code);
}

static void
test_validate_image (void)
{
    g_autoptr(GBytes)         png = sample_png ();
    g_autoptr(GBytes)         half = NULL;
    g_autoptr(GBytes)         damaged = NULL;
    g_autoptr(GBytes)         huge = NULL;
    g_autoptr(GBytes)         webp = g_bytes_new_static ("RIFF\0\0\0\0WEBPVP8 ", 16);
    g_autoptr(GBytes)         empty = g_bytes_new_static ("", 0);
    g_autoptr(GBytes)         jpeg = NULL;
    g_autoptr(GrlImage)       image = NULL;
    g_autoptr(LrgAssetLimits) limits = lrg_asset_limits_new ();
    g_autoptr(GError)         error = NULL;
    guint8                   *copy;
    gsize                     size = g_bytes_get_size (png);
    static const guint8       jpeg_huge[] = {
        0xff, 0xd8, 0xff, 0xe0, 0, 4, 0, 0, 0xff, 0xc0, 0, 11, 8, 0xff, 0xff, 0xff, 0xff, 1, 1, 0x11, 0,
        0xff, 0xd9
    };

    image = lrg_asset_validate_image (png, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpint (grl_image_get_width (image), ==, 64);
    g_assert_cmpstr (lrg_asset_sniff_type (png), ==, "image/png");
    g_assert_cmpstr (lrg_asset_sniff_type (webp), ==, "image/webp");

    half = g_bytes_new_from_bytes (png, 0, size / 2);
    expect_bad_image (half, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
    expect_bad_image (webp, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
    expect_bad_image (empty, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);

    copy = g_memdup2 (g_bytes_get_data (png, NULL), size);
    copy[size / 2] ^= 0x10;
    damaged = g_bytes_new_take (copy, size);
    expect_bad_image (damaged, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);

    limits->max_dimension = 63;
    expect_bad_image (png, limits, LRG_ASSET_GENERATION_ERROR_TOO_LARGE);
    limits->max_dimension = 64;
    limits->max_bytes = size - 1;
    expect_bad_image (png, limits, LRG_ASSET_GENERATION_ERROR_TOO_LARGE);

    /* 65535 x 65535 in the header: refused by it, not decoded */
    jpeg = g_bytes_new_static (jpeg_huge, sizeof (jpeg_huge));
    expect_bad_image (jpeg, NULL, LRG_ASSET_GENERATION_ERROR_TOO_LARGE);
    huge = g_bytes_new_from_bytes (jpeg, 0, 10);
    expect_bad_image (huge, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
}

static void
expect_bad_model (GBytes               *data,
                  const LrgAssetLimits *limits,
                  gint                  code,
                  const gchar          *message)
{
    g_autoptr(GError)          error = NULL;
    g_autoptr(LrgGltfGeometry) geometry = lrg_asset_validate_model (data, limits, &error);

    g_assert_null (geometry);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, code);
    if (strstr (error->message, message) == NULL)
        g_error ("\"%s\" is not in \"%s\"", message, error->message);
}

/* an 8 x 8 progressive JPEG in 0xc02010 */
static const gchar small_jpeg[] =
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVk"
    "VGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8"
    "fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wgARCAAIAAgDASIAAhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAT/xA"
    "AVAQEBAAAAAAAAAAAAAAAAAAADBP/aAAwDAQACEAMQAAABlAX/AP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEA"
    "AQUCf//EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQMBAT8Bf//EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQIBAT"
    "8Bf//EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEABj8Cf//EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEAAT8h"
    "f//aAAwDAQACAAMAAAAQD//EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQMBAT8Qf//EABQRAQAAAAAAAAAAAAAAAA"
    "AAAAD/2gAIAQIBAT8Qf//EABQQAQAAAAAAAAAAAAAAAAAAAAD/2gAIAQEAAT8Qf//Z";

static guint32
png_checksum (const guint8 *data,
              guint         size)
{
    guint32 value = 0xffffffffu;
    guint   i;
    guint   bit;

    for (i = 0; i < size; i++)
    {
        value ^= data[i];
        for (bit = 0; bit < 8; bit++)
            value = (value >> 1) ^ ((value & 1) != 0 ? 0xedb88320u : 0);
    }
    return ~value;
}

static void
put_chunk (GByteArray   *png,
           const gchar  *type,
           const guint8 *data,
           guint         size)
{
    guint32 word = GUINT32_TO_BE (size);
    guint   at;

    g_byte_array_append (png, (const guint8 *) &word, 4);
    at = png->len;
    g_byte_array_append (png, (const guint8 *) type, 4);
    if (size > 0)
        g_byte_array_append (png, data, size);
    word = GUINT32_TO_BE (png_checksum (png->data + at, size + 4));
    g_byte_array_append (png, (const guint8 *) &word, 4);
}

/* an RGBA PNG of 9 x 9 whose compressed pixels hold @raw zeros, in chunks */
static GBytes *
zero_png (gsize    raw,
          gboolean interlaced)
{
    static const guint8        magic[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    guint8                     header[13] = { 0, 0, 0, 9, 0, 0, 0, 9, 8, 6, 0, 0, 0 };
    g_autoptr(GBytes)          zeros = g_bytes_new_take (g_malloc0 (raw), raw);
    g_autoptr(GZlibCompressor) zlib = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9);
    g_autoptr(GBytes)          compressed = NULL;
    g_autoptr(GError)          error = NULL;
    GByteArray                *png = g_byte_array_new ();
    const guint8              *packed;
    gsize                      size;

    compressed = g_converter_convert_bytes (G_CONVERTER (zlib), zeros, &error);
    g_assert_no_error (error);
    packed = g_bytes_get_data (compressed, &size);
    header[12] = interlaced;
    g_byte_array_append (png, magic, 8);
    put_chunk (png, "IHDR", header, 13);
    put_chunk (png, "IDAT", packed, 5);
    put_chunk (png, "IDAT", packed + 5, (guint) size - 5);
    put_chunk (png, "IEND", NULL, 0);
    return g_byte_array_free_to_bytes (png);
}

/* files that are whole but not what they say */
static void
test_validate_hostile (void)
{
    static const guint8 end[2] = { 0xff, 0xd9 };
    /* 9 rows of 9 pixels, each with its filter; the 7 passes of the same:
     * rows x (1 + 4 x columns) */
    const gsize         plain_size = 9 * 37;
    const gsize         passes_size = 2 * 9 + 2 * 5 + 1 * 13 + 3 * 9 + 2 * 21 + 5 * 17 + 4 * 37;
    g_autofree guint8  *decoded = NULL;
    g_autoptr(GBytes)   jpeg = NULL;
    g_autoptr(GrlImage) image = NULL;
    g_autoptr(GrlImage) plain = NULL;
    g_autoptr(GrlImage) passes = NULL;
    g_autoptr(GError)   error = NULL;
    GByteArray         *many;
    gsize               size;
    guint               i;

#define BAD(data)                                                                       \
    G_STMT_START {                                                                      \
        g_autoptr(GBytes) bad = data;                                                   \
        expect_bad_image (bad, NULL, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);          \
    } G_STMT_END

    {
        g_autoptr(GBytes) good = zero_png (plain_size, FALSE);

        plain = lrg_asset_validate_image (good, NULL, &error);
        g_assert_no_error (error);
        g_assert_cmpint (grl_image_get_width (plain), ==, 9);
    }
    {
        g_autoptr(GBytes) good = zero_png (passes_size, TRUE);

        passes = lrg_asset_validate_image (good, NULL, &error);
        g_assert_no_error (error);
        g_assert_cmpint (grl_image_get_width (passes), ==, 9);
    }
    /* 32 MB behind a header of 9 x 9 (a few kB as a file), and too little */
    BAD (zero_png (32 * 1024 * 1024, FALSE));
    BAD (zero_png (plain_size + 1, FALSE));
    BAD (zero_png (plain_size - 1, FALSE));
    BAD (zero_png (passes_size + 1, TRUE));

    decoded = g_base64_decode (small_jpeg, &size);
    jpeg = g_bytes_new (decoded, size);
    image = lrg_asset_validate_image (jpeg, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpint (grl_image_get_width (image), ==, 8);
    BAD (g_bytes_new (decoded, size - 2));      /* only its end is missing */
    BAD (g_bytes_new (decoded, size - 20));

    /* a scan again and again costs the decoder all blocks each time */
    many = g_byte_array_new ();
    for (i = 0; i + 1 < size && !(decoded[i] == 0xff && decoded[i + 1] == 0xda); i++)
        ;
    g_byte_array_append (many, decoded, i);
    {
        guint scan = i;
        guint length = 2 + (((guint) decoded[scan + 2] << 8) | decoded[scan + 3]) + 1;

        for (i = 0; i < 1000; i++)
            g_byte_array_append (many, decoded + scan, length);
    }
    g_byte_array_append (many, end, 2);
    BAD (g_byte_array_free_to_bytes (many));
#undef BAD
}

/* one triangle; @accessor and @extra go into the JSON */
static GBytes *
triangle_glb (const gfloat *positions,
              const gchar  *count,
              const gchar  *extra)
{
    g_autofree gchar *json = NULL;

    json = g_strdup_printf ("{\"asset\":{\"version\":\"2.0\"},%s\"nodes\":[{\"mesh\":0}],"
                            "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
                            "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":%s,\"type\":\"VEC3\"}],"
                            "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"buffers\":[{\"byteLength\":36}]}",
                            extra, count);
    return make_glb (json, positions, 36);
}

static void
test_validate_model (void)
{
    static const gfloat       corners[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    static const gfloat       point[9] = { 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    static const gfloat       large[9] = { 0, 0, 0, 1000, 0, 0, 0, 1000, 0 };
    gfloat                    broken[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    g_autoptr(GBytes)         glb = sample_glb ();
    g_autoptr(LrgGltfGeometry) geometry = NULL;
    g_autoptr(LrgAssetLimits) limits = lrg_asset_limits_new ();
    g_autoptr(GString)        deep = g_string_new ("{\"a\":");
    g_autoptr(GError)         error = NULL;
    guint                     i;

    geometry = lrg_asset_validate_model (glb, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (lrg_gltf_geometry_get_triangle_count (geometry), ==, 16 * 24 * 2);
    limits->max_triangles = 767;
    expect_bad_model (glb, limits, LRG_ASSET_GENERATION_ERROR_TOO_LARGE, "767 triangles");
    limits->max_triangles = 768;
    limits->max_vertices = 100;
    expect_bad_model (glb, limits, LRG_ASSET_GENERATION_ERROR_TOO_LARGE, "100 vertices");
    broken[4] = NAN;
    for (i = 0; i < 1000; i++)
        g_string_append_c (deep, '[');

#define BAD(data, code, message)                                                        \
    G_STMT_START {                                                                      \
        g_autoptr(GBytes) bad = data;                                                   \
        expect_bad_model (bad, NULL, LRG_ASSET_GENERATION_ERROR_##code, message);       \
    } G_STMT_END

    {
        g_autoptr(GBytes) good = triangle_glb (corners, "3", "");

        g_clear_object (&geometry);
        geometry = lrg_asset_validate_model (good, NULL, &error);
        g_assert_no_error (error);
        g_assert_cmpuint (lrg_gltf_geometry_get_triangle_count (geometry), ==, 1);
    }
    BAD (g_bytes_new_static ("{\"asset\":{\"version\":\"2.0\"}}", 27), INVALID_DATA, "GLB");
    BAD (g_bytes_new_from_bytes (glb, 0, 500), INVALID_DATA, "truncated");
    BAD (triangle_glb (corners, "4", ""), INVALID_DATA, "cannot be read");
    BAD (triangle_glb (corners, "2000000000", ""), TOO_LARGE, "vertices");
    BAD (triangle_glb (corners, "1e300", ""), TOO_LARGE, "vertices");
    BAD (triangle_glb (corners, "99999999999999999999", ""), TOO_LARGE, "vertices");
    BAD (triangle_glb (broken, "3", ""), INVALID_DATA, "non-finite");
    BAD (make_glb ("{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0,\"scale\":[1e38,1e38,1e38],\"children\":[]}],"
                   "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
                   "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
                   "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"buffers\":[{\"byteLength\":36}]}",
                   large, 36), INVALID_DATA, "finite");
    BAD (triangle_glb (point, "3", ""), INVALID_DATA, "extent");
    BAD (triangle_glb (corners, "3", "\"scenes\":[{\"nodes\":[{}]}],"), INVALID_DATA, "scenes");
    BAD (triangle_glb (corners, "3", "\"skins\":[{\"joints\":[null]}],"), INVALID_DATA, "skins");
    BAD (triangle_glb (corners, "3", "\"images\":[{\"uri\":\"/etc/passwd\"}],"), INVALID_DATA, "another file");
    BAD (triangle_glb (corners, "3", "\"images\":[{\"uri\":\"http://127.0.0.1:1/x.png\"}],"), INVALID_DATA, "another file");
    BAD (triangle_glb (corners, "3", "\"images\":[{\"uri\":\"data:image/png;base64,AAAA\"}],"), INVALID_DATA, "image 0");
    BAD (triangle_glb (corners, "3", "\"extensionsRequired\":[\"EXT_meshopt_compression\"],"), INVALID_DATA, "meshopt");
    BAD (make_glb (deep->str, NULL, 0), INVALID_DATA, "nested");
    /* a comment that hides brackets from whoever counts them */
    g_string_prepend (deep, "/*\"*/");
    BAD (make_glb (deep->str, NULL, 0), INVALID_DATA, "not valid JSON");
    BAD (make_glb ("{\"asset\":{\"version\":\"2.0\"},\"accessors\":[{\"componentType\":5126,\"count\":9,\"type\":\"VEC3\"}]}",
                   NULL, 0), INVALID_DATA, "without data");
    BAD (make_glb ("{\"asset\":{\"version\":\"2.0\"}}", NULL, 0), INVALID_DATA, "no triangles");
    BAD (make_glb ("{\"asset\":", NULL, 0), INVALID_DATA, "JSON");
#undef BAD
}

/* ==========================================================================
 * Clean-up
 * ========================================================================== */

static void
test_cleanup_key (void)
{
    g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new ();
    g_autoptr(GrlImage)        image = filled_image (40, 40, 0xf808f0);     /* what a model paints as magenta */
    g_autoptr(GrlImage)        keyed = NULL;
    g_autoptr(GrlImage)        white = filled_image (40, 40, 0xffffff);
    g_autoptr(GrlImage)        kept = NULL;
    g_autoptr(GrlImage)        busy = filled_image (40, 40, 0x808080);
    g_autoptr(GrlImage)        same = NULL;
    g_autoptr(GError)          error = NULL;
    gint                       i;

    g_object_set (cleanup, "key-mode", LRG_ASSET_KEY_MODE_AUTO, NULL);

    /* a ring with a hole, and a pixel half subject, half background */
    fill_rect (image, 10, 10, 20, 20, 0x20a040);
    fill_rect (image, 16, 16, 8, 8, 0xf808f0);
    fill_rect (image, 9, 20, 1, 1, 0x8c5498);
    keyed = lrg_asset_cleanup_apply (cleanup, image, 0, 0, &error);
    g_assert_no_error (error);
    g_assert_cmpint (grl_image_get_width (keyed), ==, 40);
    g_assert_cmpuint (pixel_at (keyed, 0, 0)[3], ==, 0);
    g_assert_cmpuint (pixel_at (keyed, 20, 20)[3], ==, 0);          /* the hole too */
    g_assert_cmpuint (pixel_at (keyed, 12, 12)[3], ==, 255);
    g_assert_cmpuint (pixel_at (keyed, 12, 12)[0], ==, 0x20);
    g_assert_cmpuint (pixel_at (keyed, 12, 12)[1], ==, 0xa0);
    /* the source is untouched */
    g_assert_cmpuint (pixel_at (image, 0, 0)[3], ==, 255);
    /* the mixed pixel is half of the subject, and nothing of the purple */
    g_assert_cmpint (ABS (pixel_at (keyed, 9, 20)[3] - 128), <=, 3);
    g_assert_cmpuint (pixel_at (keyed, 9, 20)[0], ==, 0x20);
    g_assert_cmpuint (pixel_at (keyed, 9, 20)[1], ==, 0xa0);
    g_assert_cmpuint (pixel_at (keyed, 9, 20)[2], ==, 0x40);

    /* white background: the white inside the subject stays */
    fill_rect (white, 10, 10, 20, 20, 0x203040);
    fill_rect (white, 16, 16, 8, 8, 0xffffff);
    kept = lrg_asset_cleanup_apply (cleanup, white, 0, 0, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (pixel_at (kept, 1, 1)[3], ==, 0);
    g_assert_cmpuint (pixel_at (kept, 20, 20)[3], ==, 255);
    g_assert_cmpuint (pixel_at (kept, 20, 20)[0], ==, 255);

    /* no background: nothing is removed */
    for (i = 0; i < 1600; i++)
        fill_rect (busy, i % 40, i / 40, 1, 1, (guint) g_str_hash ("x") * (guint) (i * 2654435761u + 1));
    same = lrg_asset_cleanup_apply (cleanup, busy, 0, 0, &error);
    g_assert_no_error (error);
    for (i = 0; i < 1600; i++)
        g_assert_cmpuint (pixel_at (same, i % 40, i / 40)[3], ==, 255);
}

static void
test_cleanup_sprite (void)
{
    g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new_for_kind (LRG_ASSET_KIND_SPRITE);
    g_autoptr(GrlImage)        image = filled_image (100, 100, 0xff00ff);
    g_autoptr(GrlImage)        sprite = NULL;
    g_autoptr(GrlImage)        natural = NULL;
    g_autoptr(GrlImage)        wide = NULL;
    g_autoptr(GrlImage)        exact = NULL;
    g_autoptr(GrlImage)        blank = filled_image (50, 50, 0xff00ff);
    g_autoptr(GrlImage)        nothing = NULL;
    g_autoptr(GError)          error = NULL;
    gint                       x;
    gint                       y;

    fill_rect (image, 30, 20, 20, 60, 0x3060c0);
    fill_rect (image, 90, 90, 3, 3, 0x000000);          /* a speck */

    /* 20 x 60 fits into 30 x 30 as 10 x 30, centred, with a pixel around */
    sprite = lrg_asset_cleanup_apply (cleanup, image, 32, 32, &error);
    g_assert_no_error (error);
    g_assert_cmpint (grl_image_get_width (sprite), ==, 32);
    g_assert_cmpint (grl_image_get_height (sprite), ==, 32);
    for (y = 0; y < 32; y++)
    {
        for (x = 0; x < 32; x++)
        {
            const guint8 *p = pixel_at (sprite, x, y);
            gboolean      inside = x >= 11 && x < 21 && y >= 1 && y < 31;

            g_assert_cmpuint (p[3], ==, inside ? 255 : 0);
            if (inside)
                g_assert_true (p[0] == 0x30 && p[1] == 0x60 && p[2] == 0xc0);
        }
    }
    natural = lrg_asset_cleanup_apply (cleanup, image, 0, 0, &error);
    g_assert_cmpint (grl_image_get_width (natural), ==, 22);
    g_assert_cmpint (grl_image_get_height (natural), ==, 62);
    wide = lrg_asset_cleanup_apply (cleanup, image, 0, 32, &error);
    g_assert_cmpint (grl_image_get_width (wide), ==, 12);

    /* the margin is there too when the crop has the size asked for */
    exact = lrg_asset_cleanup_apply (cleanup, image, 20, 60, &error);
    g_assert_no_error (error);
    for (y = 0; y < 60; y++)
        for (x = 0; x < 20; x++)       /* 18 x 54 of 18 x 58 */
            g_assert_cmpuint (pixel_at (exact, x, y)[3], ==, x >= 1 && x < 19 && y >= 3 && y < 57 ? 255 : 0);

    nothing = lrg_asset_cleanup_apply (cleanup, blank, 0, 0, &error);
    g_assert_null (nothing);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
}

/* discs with a soft rim, as models paint them: no trace of the background's
 * colour may stay, whatever the subject's, and an outline is no rim */
static void
test_cleanup_edges (void)
{
    static const guint8 key[3] = { 255, 0, 255 };
    static const guint8 subjects[4][3] = { { 40, 160, 60 }, { 240, 240, 230 }, { 20, 20, 30 }, { 220, 60, 40 } };
    static const guint8 black[3] = { 10, 10, 10 };
    guint               s;
    guint               outline;

    for (s = 0; s < G_N_ELEMENTS (subjects); s++)
    {
        for (outline = 0; outline < 2; outline++)
        {
            g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new ();
            g_autoptr(GrlImage)        image = filled_image (80, 80, 0xff00ff);
            g_autoptr(GrlImage)        cleaned = NULL;
            g_autoptr(GError)          error = NULL;
            gdouble                    area = 0.0;
            gint                       x;
            gint                       y;
            gint                       c;

            for (y = 0; y < 80; y++)
            {
                for (x = 0; x < 80; x++)
                {
                    gdouble       away = hypot (x - 39.5, y - 39.5);
                    gdouble       cover = CLAMP ((30.0 - away) / 2.0 + 0.5, 0.0, 1.0);
                    const guint8 *color = outline && away > 26.0 ? black : subjects[s];

                    for (c = 0; c < 3; c++)
                        ((guint8 *) pixel_at (image, x, y))[c] = (guint8) (cover * color[c] + (1.0 - cover) * key[c] + 0.5);
                }
            }
            g_object_set (cleanup, "key-mode", LRG_ASSET_KEY_MODE_AUTO, NULL);
            cleaned = lrg_asset_cleanup_apply (cleanup, image, 0, 0, &error);
            g_assert_no_error (error);
            for (y = 0; y < 80; y++)
            {
                for (x = 0; x < 80; x++)
                {
                    const guint8 *p = pixel_at (cleaned, x, y);
                    const guint8 *color = outline && hypot (x - 39.5, y - 39.5) > 26.0 ? black : subjects[s];

                    area += p[3] / 255.0;
                    /* a pixel with 7 % of the background counts as pure */
                    for (c = 0; c < 3 && p[3] >= 8; c++)
                        g_assert_cmpint (ABS (p[c] - color[c]), <=, 18);
                }
            }
            /* and the disc keeps its size */
            g_assert_cmpfloat_with_epsilon (area, G_PI * 30.0 * 30.0, 60.0);
        }
    }
}

/* the largest step between a side and the opposite one, and inside */
static void
seam_steps (GrlImage *image,
            gint     *seam,
            gint     *inside)
{
    gint width = grl_image_get_width (image);
    gint height = grl_image_get_height (image);
    gint x;
    gint y;

    *seam = *inside = 0;
    for (y = 0; y < height; y++)
    {
        *seam = MAX (*seam, ABS (pixel_at (image, 0, y)[0] - pixel_at (image, width - 1, y)[0]));
        for (x = 1; x < width; x++)
            *inside = MAX (*inside, ABS (pixel_at (image, x, y)[0] - pixel_at (image, x - 1, y)[0]));
    }
    for (x = 0; x < width; x++)
        *seam = MAX (*seam, ABS (pixel_at (image, x, 0)[0] - pixel_at (image, x, height - 1)[0]));
}

static void
test_cleanup_seamless (void)
{
    g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new_for_kind (LRG_ASSET_KIND_TILE);
    g_autoptr(GrlImage)        image = filled_image (128, 128, 0);
    g_autoptr(GrlImage)        tile = NULL;
    g_autoptr(GrlImage)        sized = NULL;
    g_autoptr(GError)          error = NULL;
    gint                       seam;
    gint                       inside;
    gint                       x;
    gint                       y;

    for (y = 0; y < 128; y++)
        for (x = 0; x < 128; x++)
            fill_rect (image, x, y, 1, 1, (guint) (x + y) << 16);     /* a slope: 127 at the seam */
    seam_steps (image, &seam, &inside);
    g_assert_cmpint (seam, ==, 127);

    tile = lrg_asset_cleanup_apply (cleanup, image, 0, 0, &error);
    g_assert_no_error (error);
    g_assert_cmpint (grl_image_get_width (tile), ==, 112);
    g_assert_cmpint (grl_image_get_height (tile), ==, 112);
    seam_steps (tile, &seam, &inside);
    g_assert_cmpint (seam, <=, 3);
    g_assert_cmpint (inside, <=, 14);
    sized = lrg_asset_cleanup_apply (cleanup, image, 32, 32, &error);
    g_assert_cmpint (grl_image_get_width (sized), ==, 32);
    g_assert_cmpuint (pixel_at (sized, 5, 5)[3], ==, 255);
}

static GrlImage *
count_and_halve (GrlImage  *image,
                 gpointer   user_data,
                 GError   **error)
{
    gint *calls = user_data;

    if (++*calls == 3)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "third time");
        return NULL;
    }
    return grl_image_scaled_nearest (image, 8, 8);
}

static void
set_flag (gpointer data)
{
    *(gboolean *) data = TRUE;
}

static void
test_cleanup_post_process (void)
{
    LrgAssetCleanup    *cleanup = lrg_asset_cleanup_new_for_kind (LRG_ASSET_KIND_SPRITE);
    LrgAssetCleanup    *copy;
    g_autoptr(GrlImage) image = filled_image (64, 64, 0xff00ff);
    g_autoptr(GrlImage) first = NULL;
    g_autoptr(GrlImage) second = NULL;
    g_autoptr(GrlImage) third = NULL;
    g_autoptr(GError)   error = NULL;
    gboolean            destroyed = FALSE;
    gint                calls = 0;

    fill_rect (image, 16, 16, 32, 32, 0x00a000);
    lrg_asset_cleanup_set_post_process (cleanup, count_and_halve, &calls, NULL);

    /* its result has the size asked for: no scaling, no margin added */
    first = lrg_asset_cleanup_apply (cleanup, image, 8, 8, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (pixel_at (first, 0, 0)[3], ==, 255);
    second = lrg_asset_cleanup_apply (cleanup, image, 16, 16, &error);
    g_assert_cmpuint (pixel_at (second, 0, 0)[3], ==, 0);
    third = lrg_asset_cleanup_apply (cleanup, image, 16, 16, &error);
    g_assert_null (third);
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_FAILED);

    /* a copy keeps the function's data alive */
    lrg_asset_cleanup_set_post_process (cleanup, count_and_halve, &destroyed, set_flag);
    copy = lrg_asset_cleanup_copy (cleanup);
    g_object_unref (cleanup);
    g_assert_false (destroyed);
    g_object_unref (copy);
    g_assert_true (destroyed);
}

/* ==========================================================================
 * The mock, progress, cancelling, saving
 * ========================================================================== */

static void
test_mock_images (void)
{
    static const LrgAssetKind kinds[] = {
        LRG_ASSET_KIND_SPRITE, LRG_ASSET_KIND_TILE, LRG_ASSET_KIND_TEXTURE, LRG_ASSET_KIND_CONCEPT
    };
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    const gchar                     *out = g_getenv ("LRG_TEST_ASSET_OUT");
    guint                            i;

    for (i = 0; i < G_N_ELEMENTS (kinds); i++)
    {
        g_autoptr(LrgAssetRequest)   request = lrg_asset_request_new (kinds[i], "a small green dragon");
        g_autoptr(LrgGeneratedAsset) first = NULL;
        g_autoptr(LrgGeneratedAsset) second = NULL;
        g_autoptr(LrgGeneratedAsset) other = NULL;
        g_autoptr(GError)            error = NULL;

        g_object_set (request, "source-width", 256, "source-height", 256, "width", 64, "height", 64, NULL);
        first = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
        g_assert_no_error (error);
        second = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
        g_assert_no_error (error);
        g_object_set (request, "seed", (gint64) 4, NULL);
        other = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
        g_assert_no_error (error);

        g_assert_true (g_bytes_equal (lrg_generated_asset_get_data (first), lrg_generated_asset_get_data (second)));
        g_assert_false (g_bytes_equal (lrg_generated_asset_get_data (first), lrg_generated_asset_get_data (other)));
        g_assert_cmpint (lrg_generated_asset_get_kind (first), ==, kinds[i]);
        g_assert_cmpstr (lrg_generated_asset_get_mime_type (first), ==, "image/png");
        g_assert_cmpint (grl_image_get_width (lrg_generated_asset_get_image (first)), ==, 64);
        g_assert_cmpint (lrg_generated_asset_get_seed (first), ==, -1);
        g_assert_cmpint (lrg_generated_asset_get_seed (other), ==, 4);
        g_assert_null (lrg_generated_asset_get_geometry (first));
        g_assert_nonnull (strstr (lrg_generated_asset_get_licence (first), "placeholder"));
        /* transparent around a sprite, solid otherwise */
        g_assert_cmpuint (pixel_at (lrg_generated_asset_get_image (first), 0, 0)[3], ==,
                          kinds[i] == LRG_ASSET_KIND_SPRITE ? 0 : 255);
        if (out != NULL)
        {
            g_autofree gchar *saved = lrg_generated_asset_save (first, out, NULL, &error);
            g_autofree gchar *again = lrg_generated_asset_save (other, out, NULL, &error);

            g_assert_no_error (error);
        }
    }
}

static void
test_mock_model (void)
{
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "a rock");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(LrgMeshData)           mesh = NULL;
    g_autoptr(GError)                error = NULL;
    const gfloat                    *positions;
    const gfloat                    *normals;
    guint                            i;

    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpstr (lrg_generated_asset_get_extension (asset), ==, ".glb");
    g_assert_null (lrg_generated_asset_get_image (asset));

    mesh = lrg_generated_asset_build_mesh (asset, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 768);
    g_assert_true (lrg_mesh_data_validate (mesh, &error));
    g_assert_no_error (error);
    g_assert_cmpfloat (lrg_mesh_data_get_volume (mesh), >, 0.3);       /* wound outwards */
    g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 1);
    g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, 0), ==, "placeholder");
    g_assert_true (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV));
    g_assert_cmpfloat (lrg_mesh_data_get_colors (mesh, NULL)[0], <, 1.0f);
    positions = lrg_mesh_data_get_positions (mesh, NULL);
    normals = lrg_mesh_data_get_normals (mesh, NULL);
    for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
        g_assert_cmpfloat (positions[i * 3] * normals[i * 3] + positions[i * 3 + 1] * normals[i * 3 + 1] +
                           positions[i * 3 + 2] * normals[i * 3 + 2], >, 0.0f);
}

static void
test_mock_script (void)
{
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_CONCEPT, "x");
    g_autoptr(LrgAssetRequest)       empty = lrg_asset_request_new (LRG_ASSET_KIND_CONCEPT, NULL);
    g_autoptr(GBytes)                png = sample_png ();
    g_autoptr(GBytes)                junk = g_bytes_new_static ("<html>busy</html>", 17);
    g_autoptr(GError)                failure = g_error_new_literal (G_IO_ERROR, G_IO_ERROR_BUSY, "later");
    g_autoptr(GError)                error = NULL;
    LrgGeneratedAsset               *asset;

    lrg_mock_asset_generator_set_response (mock, png);
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (pixel_at (lrg_generated_asset_get_image (asset), 32, 32)[0], ==, 0xc0);
    g_object_unref (asset);

    lrg_mock_asset_generator_set_response (mock, junk);
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_assert_null (asset);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_DATA);
    g_clear_error (&error);

    lrg_mock_asset_generator_set_failure (mock, failure);
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_assert_null (asset);
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_BUSY);
    g_clear_error (&error);

    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), empty, NULL, &error);
    g_assert_null (asset);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST);
}

static void
test_progress_and_cancel (void)
{
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "a bee");
    g_autoptr(GCancellable)          cancellable = g_cancellable_new ();
    Run                              run = { 0 };
    Run                              cancelled = { 0 };
    Run                              late = { 0 };
    gint64                           begin;

    g_object_set (request, "source-width", 64, "source-height", 64, NULL);
    lrg_mock_asset_generator_set_delay (mock, 100);
    run_generation (&run, mock, request, NULL);
    g_assert_no_error (run.error);
    g_assert_nonnull (run.asset);
    g_assert_cmpuint (run.reports, >=, 5);
    g_assert_cmpfloat (run.at_callback, ==, 1.0);
    g_object_unref (run.asset);

    cancelled.cancel_on_report = cancellable;
    lrg_mock_asset_generator_set_delay (mock, 60000);
    begin = g_get_monotonic_time ();
    run_generation (&cancelled, mock, request, cancellable);
    g_assert_null (cancelled.asset);
    g_assert_error (cancelled.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_assert_cmpint (g_get_monotonic_time () - begin, <, 30 * G_USEC_PER_SEC);
    g_clear_error (&cancelled.error);

    /* cancelled before it starts */
    run_generation (&late, mock, request, cancellable);
    g_assert_error (late.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error (&late.error);
}

static void
test_save (void)
{
    g_autoptr(LrgMockAssetGenerator) mock = lrg_mock_asset_generator_new ();
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "true");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(LrgGeneratedAsset)     loaded = NULL;
    g_autoptr(LrgGeneratedAsset)     edited = NULL;
    g_autoptr(LrgGeneratedAsset)     orphan = NULL;
    g_autoptr(GBytes)                png = sample_png ();
    g_autoptr(GError)                error = NULL;
    g_autofree gchar                *dir = make_temp_dir ();
    g_autofree gchar                *deep = g_build_filename (dir, "a", "b", NULL);
    g_autofree gchar                *first = NULL;
    g_autofree gchar                *second = NULL;
    g_autofree gchar                *third = NULL;
    g_autofree gchar                *outside = NULL;
    g_autofree gchar                *link = NULL;
    g_autofree gchar                *victim = NULL;
    g_autofree gchar                *base = NULL;
    g_autofree gchar                *yaml = NULL;
    g_autofree gchar                *record = NULL;

    g_object_set (request, "source-width", 64, "source-height", 64, "seed", G_GINT64_CONSTANT (5000000000),
                  "style", "line one\nline \"two\": # \xc3\xa9", "model", "0123", "licence", "CC0", NULL);
    lrg_asset_request_set_parameter (request, "steps", "30");
    g_assert_true (lrg_asset_request_add_reference (request, png, "style", "/secret/place/ref.png", &error));
    g_setenv ("SOURCE_DATE_EPOCH", "86400", TRUE);
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (mock), request, NULL, &error);
    g_unsetenv ("SOURCE_DATE_EPOCH");
    g_assert_no_error (error);

    first = lrg_generated_asset_save (asset, deep, "../../Barrel", &error);
    g_assert_no_error (error);
    outside = g_build_filename (deep, "barrel.png", NULL);
    g_assert_cmpstr (first, ==, outside);

    /* nothing is overwritten, and no link is followed */
    victim = g_build_filename (dir, "victim", NULL);
    link = g_build_filename (deep, "barrel-2.png", NULL);
#ifdef G_OS_UNIX
    g_assert_cmpint (symlink (victim, link), ==, 0);
#else
    g_assert_true (g_file_set_contents (link, "taken", -1, NULL));
#endif
    second = lrg_generated_asset_save (asset, deep, "barrel", &error);
    g_assert_no_error (error);
    base = g_path_get_basename (second);
    g_assert_cmpstr (base, ==, "barrel-3.png");
    g_assert_false (g_file_test (victim, G_FILE_TEST_EXISTS));

    /* everything comes back, also text that looks like something else */
    loaded = lrg_generated_asset_new_from_file (first, &error);
    g_assert_no_error (error);
    g_assert_false (lrg_generated_asset_is_modified (loaded));
    g_assert_cmpint (lrg_generated_asset_get_kind (loaded), ==, LRG_ASSET_KIND_SPRITE);
    g_assert_cmpstr (lrg_generated_asset_get_prompt (loaded), ==, "true");
    g_assert_cmpstr (lrg_generated_asset_get_model (loaded), ==, "0123");
    g_assert_cmpint (lrg_generated_asset_get_seed (loaded), ==, G_GINT64_CONSTANT (5000000000));
    g_assert_cmpstr (lrg_generated_asset_get_date (loaded), ==, "1970-01-02T00:00:00Z");
    g_assert_cmpstr (lrg_generated_asset_get_licence (loaded), ==, "CC0");
    g_assert_cmpstr (lrg_generated_asset_get_generator (loaded), ==, "mock");
    g_assert_cmpstr (lrg_generated_asset_get_sent_prompt (loaded), ==, lrg_generated_asset_get_sent_prompt (asset));
    g_assert_cmpstr (lrg_generated_asset_get_sha256 (loaded), ==, lrg_generated_asset_get_sha256 (asset));
    yaml = lrg_generated_asset_dup_provenance (loaded);
    record = lrg_generated_asset_dup_provenance (asset);
    g_assert_cmpstr (yaml, ==, record);
    g_assert_nonnull (strstr (yaml, "ref.png"));
    g_assert_null (strstr (yaml, "secret"));

    /* someone painted over it */
    g_assert_true (g_file_set_contents (first, g_bytes_get_data (png, NULL), (gssize) g_bytes_get_size (png), &error));
    edited = lrg_generated_asset_new_from_file (first, &error);
    g_assert_no_error (error);
    g_assert_true (lrg_generated_asset_is_modified (edited));

    /* no record, no asset */
    third = g_strconcat (second, LRG_ASSET_PROVENANCE_SUFFIX, NULL);
    g_assert_cmpint (g_unlink (third), ==, 0);
    orphan = lrg_generated_asset_new_from_file (second, &error);
    g_assert_null (orphan);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO);
    remove_dir (dir);
}

/* ==========================================================================
 * Descriptions of services
 * ========================================================================== */

#define SERVICE_HEAD "name: t\nkinds: [model]\nendpoint: http://127.0.0.1:9/\n"
#define LAN_HEAD     "name: t\nkinds: [model]\nendpoint: http://192.0.2.1\n"
#define SERVICE_TAIL "submit: {path: /go, id: id}\npoll: {path: '/jobs/${id}', status: state}\nresult: {url: out}\n"

static void
test_description (void)
{
    static const gchar * const good[] = {
        SERVICE_HEAD SERVICE_TAIL,
        SERVICE_HEAD "submit: {path: /go}\nresult: {body: true}\n",
        SERVICE_HEAD SERVICE_TAIL "auth: {env: MY_KEY}\nheaders: {X-Client: game}\nlimits: {timeout: 5}\n"
    };
    static const gchar * const bad[][2] = {
        { "[1, 2]", "mapping" },
        { "name: [", "YAML" },
        { "kinds: [model]\nendpoint: http://127.0.0.1\n" SERVICE_TAIL, "\"name\"" },
        { "name: t\nkinds: [model]\n" SERVICE_TAIL, "\"endpoint\" is missing" },
        { "name: t\nkinds: [song]\nendpoint: http://127.0.0.1\n" SERVICE_TAIL, "song" },
        { "name: t\nkinds: model\nendpoint: ftp://127.0.0.1\n" SERVICE_TAIL, "only http and https" },
        { "name: t\nkinds: model\nendpoint: file:///etc\n" SERVICE_TAIL, "only http and https" },
        { "name: t\nkinds: model\nendpoint: http://me:pw@127.0.0.1\n" SERVICE_TAIL, "password" },
        { "name: t\nkinds: model\nendpoint: http://127.0.0.1/?key=1\n" SERVICE_TAIL, "query" },
        { SERVICE_HEAD SERVICE_TAIL "limit: {timeout: 5}\n", "unknown key \"limit\"" },
        { SERVICE_HEAD SERVICE_TAIL "limits: {timeuot: 5}\n", "timeuot" },
        { SERVICE_HEAD SERVICE_TAIL "limits: {timeout: soon}\n", "number" },
        { SERVICE_HEAD SERVICE_TAIL "limits: {max-bytes: .nan}\n", "number" },
        { SERVICE_HEAD SERVICE_TAIL "auth: {key: " SECRET "}\n", "does not belong" },
        { SERVICE_HEAD SERVICE_TAIL "auth: {header: X}\n", "\"env\" or \"file\"" },
        { SERVICE_HEAD SERVICE_TAIL "headers: {X-Api-Key: " SECRET "}\n", "use \"auth\"" },
        { SERVICE_HEAD SERVICE_TAIL "headers: {X-A: \"b\\r\\nX-B: c\"}\n", "control character" },
        { SERVICE_HEAD SERVICE_TAIL "download-hosts: ['*']\n", "host" },
        { SERVICE_HEAD "submit: {path: go}\nresult: {body: true}\n", "start with" },
        { SERVICE_HEAD "submit: {path: //evil.example/go}\nresult: {body: true}\n", "start with" },
        { SERVICE_HEAD "submit: {path: /a/../../go}\nresult: {body: true}\n", "climb" },
        { SERVICE_HEAD "submit: {path: /go, body: {a: ['${promt}']}}\nresult: {body: true}\n", "promt" },
        { SERVICE_HEAD "submit: {path: /go, body: {a: '${id}'}}\nresult: {body: true}\n", "\"id\"" },
        { SERVICE_HEAD "submit: {path: '/go/${prompt'}\nresult: {body: true}\n", "without its }" },
        { SERVICE_HEAD "submit: {path: /go}\n", "exactly one" },
        { LAN_HEAD "auth: {env: K}\n" SERVICE_TAIL, "unencrypted to 192.0.2.1" },
        { LAN_HEAD "auth: {env: K, allow-http: false}\n" SERVICE_TAIL, "unencrypted to 192.0.2.1" },
        { LAN_HEAD "auth: {env: K, allow-http: maybe}\n" SERVICE_TAIL, "allow-http" },
        { SERVICE_HEAD "submit: {path: /go}\nresult: {body: true, url: x}\n", "exactly one" },
        { SERVICE_HEAD "submit: {path: /go}\npoll: {path: /p, status: s}\nresult: {url: x}\n", "submit.id" },
        { SERVICE_HEAD "submit: {path: /go}\nresult: {path: '/r/${id}'}\n", "submit.id" },
        { SERVICE_HEAD "submit: {path: /go, method: GET}\nresult: {body: true}\n", "POST or PUT" }
    };
    static const gchar * const lan[] = {
        LAN_HEAD SERVICE_TAIL,
        LAN_HEAD "auth: {env: K, allow-http: true}\n" SERVICE_TAIL
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS (good); i++)
    {
        g_autoptr(GError)                error = NULL;
        g_autoptr(LrgHttpAssetGenerator) service = lrg_http_asset_generator_new_from_data (good[i], NULL, &error);

        g_assert_no_error (error);
        g_assert_cmpstr (lrg_asset_generator_get_name (LRG_ASSET_GENERATOR (service)), ==, "t");
        g_assert_cmpstr (lrg_http_asset_generator_get_endpoint (service), ==, "http://127.0.0.1:9");
        g_assert_true (lrg_asset_generator_supports_kind (LRG_ASSET_GENERATOR (service), LRG_ASSET_KIND_MODEL));
        g_assert_false (lrg_asset_generator_supports_kind (LRG_ASSET_GENERATOR (service), LRG_ASSET_KIND_TILE));
    }
    for (i = 0; i < G_N_ELEMENTS (bad); i++)
    {
        g_autoptr(GError)                error = NULL;
        g_autoptr(LrgHttpAssetGenerator) service = lrg_http_asset_generator_new_from_data (bad[i][0], NULL, &error);

        g_assert_null (service);
        g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_CONFIG);
        if (strstr (error->message, bad[i][1]) == NULL)
            g_error ("case %u: \"%s\" is not in \"%s\"", i, bad[i][1], error->message);
        g_assert_null (strstr (error->message, SECRET));
    }

    /* unencrypted: without a key, or when it is said */
    for (i = 0; i < G_N_ELEMENTS (lan); i++)
    {
        g_autoptr(GError)                error = NULL;
        g_autoptr(LrgHttpAssetGenerator) service = lrg_http_asset_generator_new_from_data (lan[i], NULL, &error);

        g_assert_no_error (error);
        g_assert_nonnull (service);
    }
}

/* ==========================================================================
 * A server on this machine
 * ========================================================================== */

typedef struct _Server Server;

typedef struct
{
    gchar *method;
    gchar *path;
    gchar *head;       /* the headers */
    gchar *body;
} Received;

/* writes the whole answer; runs on the connection's thread */
typedef void (*Answer) (Server        *server,
                        Received      *received,
                        GOutputStream *out);

struct _Server
{
    GMainContext   *context;       /* accepts connections on its own thread: a */
    GMainLoop      *loop;          /* blocking generation runs no main loop */
    GThread        *thread;
    GSocketService *service;
    guint16         port;
    Answer          answer;
    GMutex          lock;
    GPtrArray      *received;      /* Received */
    gint            polls;         /* atomic, for the answers' use */
    gint            stop;          /* atomic: end slow answers */
    gint            open;          /* atomic: connections being answered */
    const gchar    *text;          /* what a case wants answered */
    GBytes         *file;
};

static void
received_free (gpointer data)
{
    Received *received = data;

    g_free (received->method);
    g_free (received->path);
    g_free (received->head);
    g_free (received->body);
    g_free (received);
}

static void
write_answer (GOutputStream *out,
              const gchar   *status,
              const gchar   *headers,
              gconstpointer  data,
              gsize          size)
{
    g_autofree gchar *head = g_strdup_printf ("HTTP/1.1 %s\r\nConnection: close\r\n%sContent-Length: %"
                                              G_GSIZE_FORMAT "\r\n\r\n", status, headers, size);

    if (g_output_stream_write_all (out, head, strlen (head), NULL, NULL, NULL))
        g_output_stream_write_all (out, data, size, NULL, NULL, NULL);
}

static void
write_json (GOutputStream *out,
            const gchar   *status,
            const gchar   *json)
{
    write_answer (out, status, "Content-Type: application/json\r\n", json, strlen (json));
}

static void
write_file (GOutputStream *out,
            GBytes        *file)
{
    gsize         size;
    gconstpointer data = g_bytes_get_data (file, &size);

    write_answer (out, "200 OK", "", data, size);
}

static void
serve (Server            *server,
       GSocketConnection *connection)
{
    g_autoptr(GDataInputStream) in = NULL;
    g_autoptr(GString)          head = g_string_new (NULL);
    g_auto(GStrv)               words = NULL;
    Received                   *received;
    gsize                       length = 0;

    in = g_data_input_stream_new (g_io_stream_get_input_stream (G_IO_STREAM (connection)));
    g_data_input_stream_set_newline_type (in, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
    while (TRUE)
    {
        g_autofree gchar *line = g_data_input_stream_read_line (in, NULL, NULL, NULL);

        if (line == NULL)
            return;
        if (*line == '\0')
            break;
        if (words == NULL)
            words = g_strsplit (line, " ", 3);
        else
            g_string_append_printf (head, "%s\n", line);
        if (g_ascii_strncasecmp (line, "Content-Length:", 15) == 0)
            length = (gsize) g_ascii_strtoull (line + 15, NULL, 10);
    }
    received = g_new0 (Received, 1);
    received->method = g_strdup (words[0]);
    received->path = g_strdup (words[1]);
    received->head = g_strdup (head->str);
    received->body = g_malloc0 (length + 1);
    g_input_stream_read_all (G_INPUT_STREAM (in), received->body, length, NULL, NULL, NULL);
    g_mutex_lock (&server->lock);
    g_ptr_array_add (server->received, received);
    g_mutex_unlock (&server->lock);
    server->answer (server, received, g_io_stream_get_output_stream (G_IO_STREAM (connection)));
    g_io_stream_close (G_IO_STREAM (connection), NULL, NULL);
}

static gboolean
on_connection (GThreadedSocketService *service,
               GSocketConnection      *connection,
               GObject                *source,
               gpointer                user_data)
{
    Server *server = user_data;

    serve (server, connection);
    g_atomic_int_dec_and_test (&server->open);
    return TRUE;
}

/* before the connection gets its thread, so that none is missed */
static gboolean
on_incoming (GSocketService    *service,
             GSocketConnection *connection,
             GObject           *source,
             gpointer           user_data)
{
    g_atomic_int_inc (&((Server *) user_data)->open);
    return FALSE;
}

static gpointer
run_server (gpointer data)
{
    Server *server = data;

    g_main_context_push_thread_default (server->context);
    g_main_loop_run (server->loop);
    while (g_main_context_iteration (server->context, FALSE))
        ;      /* the accept that was cancelled */
    g_main_context_pop_thread_default (server->context);
    return NULL;
}

static gboolean
quit_server (gpointer data)
{
    Server *server = data;

    g_socket_service_stop (server->service);
    g_socket_listener_close (G_SOCKET_LISTENER (server->service));
    g_main_loop_quit (server->loop);
    return G_SOURCE_REMOVE;
}

static Server *
server_new (Answer answer)
{
    g_autoptr(GInetAddress)   loopback = g_inet_address_new_loopback (G_SOCKET_FAMILY_IPV4);
    g_autoptr(GSocketAddress) address = g_inet_socket_address_new (loopback, 0);
    g_autoptr(GSocketAddress) bound = NULL;
    g_autoptr(GError)         error = NULL;
    Server                   *server = g_new0 (Server, 1);

    g_mutex_init (&server->lock);
    server->answer = answer;
    server->received = g_ptr_array_new_with_free_func (received_free);
    server->context = g_main_context_new ();
    server->loop = g_main_loop_new (server->context, FALSE);
    /* the listener takes the context it is made on */
    g_main_context_push_thread_default (server->context);
    server->service = g_threaded_socket_service_new (16);
    g_socket_listener_add_address (G_SOCKET_LISTENER (server->service), address, G_SOCKET_TYPE_STREAM,
                                   G_SOCKET_PROTOCOL_TCP, NULL, &bound, &error);
    g_assert_no_error (error);
    server->port = g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (bound));
    g_signal_connect (server->service, "incoming", G_CALLBACK (on_incoming), server);
    g_signal_connect (server->service, "run", G_CALLBACK (on_connection), server);
    g_socket_service_start (server->service);
    g_main_context_pop_thread_default (server->context);
    server->thread = g_thread_new ("server", run_server, server);
    return server;
}

/* stops listening; its connections go on */
static void
server_close (Server *server)
{
    if (server->thread == NULL)
        return;
    g_main_context_invoke (server->context, quit_server, server);
    g_thread_join (g_steal_pointer (&server->thread));
}

static void
server_free (Server *server)
{
    g_atomic_int_set (&server->stop, 1);
    server_close (server);
    while (g_atomic_int_get (&server->open) > 0)
        g_usleep (1000);
    g_object_unref (server->service);
    g_main_loop_unref (server->loop);
    g_main_context_unref (server->context);
    g_ptr_array_unref (server->received);
    g_clear_pointer (&server->file, g_bytes_unref);
    g_mutex_clear (&server->lock);
    g_free (server);
}

static guint
server_count (Server      *server,
              const gchar *method,
              const gchar *path)
{
    guint n = 0;
    guint i;

    g_mutex_lock (&server->lock);
    for (i = 0; i < server->received->len; i++)
    {
        const Received *received = g_ptr_array_index (server->received, i);

        if (strcmp (received->method, method) == 0 && strcmp (received->path, path) == 0)
            n++;
    }
    g_mutex_unlock (&server->lock);
    return n;
}

/* a service at @server; @rest: the description after its first keys */
static LrgHttpAssetGenerator *
service_new (Server      *server,
             const gchar *rest)
{
    g_autofree gchar      *yaml = NULL;
    g_autoptr(GError)      error = NULL;
    LrgHttpAssetGenerator *service;

    yaml = g_strdup_printf ("name: local\nkinds: [sprite, concept, model]\nendpoint: http://127.0.0.1:%u/api\n%s",
                            server->port, rest);
    service = lrg_http_asset_generator_new_from_data (yaml, NULL, &error);
    g_assert_no_error (error);
    return service;
}

static void
expect_failure (Server       *server,
                const gchar  *rest,
                LrgAssetKind  kind,
                gint          code,
                const gchar  *message)
{
    g_autoptr(LrgHttpAssetGenerator) service = service_new (server, rest);
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (kind, "x");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(GError)                error = NULL;

    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error);
    g_assert_null (asset);
    g_test_message ("%s", error->message);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, code);
    if (strstr (error->message, message) == NULL)
        g_error ("\"%s\" is not in \"%s\"", message, error->message);
    g_assert_null (strstr (error->message, SECRET));
}

#define SKIP_WITHOUT_HTTP()                                                             \
    G_STMT_START {                                                                      \
        if (!lrg_http_asset_generator_is_built_in ())                                   \
        {                                                                               \
            g_test_skip ("built without libsoup (SOUP=0)");                             \
            return;                                                                     \
        }                                                                               \
    } G_STMT_END

/* --- a job: submit, poll, download --- */

#define JOB_SERVICE                                                                     \
    "model: m-default\nlicence: MIT, own server\n"                                      \
    "auth: {env: LRG_TEST_ASSET_KEY, header: X-Service-Key}\n"                          \
    "headers: {X-Client: game}\n"                                                       \
    "limits: {timeout: 5, deadline: 20, poll-interval: 0.05}\n"                         \
    "error: detail.message\n"                                                           \
    "submit:\n"                                                                         \
    "  path: /jobs?kind=${kind}\n"                                                      \
    "  body:\n"                                                                         \
    "    input: {text: '${prompt}', not: '${negative_prompt}', image: '${reference.0.data_uri}'}\n" \
    "    images: '${references.base64}'\n"                                              \
    "    seed: ${seed}\n"                                                               \
    "    model: ${model}\n"                                                             \
    "    label: 'n-${seed}-${style}!'\n"                                                \
    "    steps: ${param.steps}\n"                                                       \
    "    fast: ${param.fast}\n"                                                         \
    "    postcode: ${param.postcode}\n"                                                 \
    "    code: ${param.code}\n"                                                         \
    "    scale: ${param.scale}\n"                                                       \
    "    missing: ${param.missing}\n"                                                   \
    "    constant: 1.5\n"                                                               \
    "  id: job.id\n"                                                                    \
    "poll: {path: '/jobs/${id}', status: job.state, progress: job.percent, progress-scale: 100}\n" \
    "cancel: {method: DELETE, path: '/jobs/${id}'}\n"                                   \
    "result: {url: 'job.outputs.0.file', model: job.model}\n"

static void
answer_job (Server        *server,
            Received      *received,
            GOutputStream *out)
{
    if (strcmp (received->method, "DELETE") == 0)
        write_json (out, "200 OK", "{}");
    else if (strcmp (received->method, "POST") == 0)
        write_json (out, "202 Accepted", "{\"job\":{\"id\":\"a/b c\"}}");
    else if (strcmp (received->path, "/api/jobs/a%2Fb%20c") == 0)
    {
        gint n = g_atomic_int_add (&server->polls, 1);

        if (server->text != NULL)
            write_json (out, "200 OK", server->text);
        else if (n == 0)
            write_json (out, "200 OK", "{\"job\":{\"state\":\"queued\"}}");
        else if (n == 1)
            write_json (out, "503 Busy", "{}");         /* passes */
        else if (n == 2)
            write_json (out, "200 OK", "{\"job\":{\"state\":\"running\",\"percent\":50}}");
        else
            write_json (out, "200 OK", "{\"job\":{\"state\":\"Succeeded\",\"percent\":100,\"model\":\"m-2 " SECRET "\","
                                       "\"outputs\":[{\"file\":\"/files/out.glb?sig=1\"}]}}");
    }
    else if (strcmp (received->path, "/files/out.glb?sig=1") == 0)
        write_answer (out, "302 Found", "Location: ../moved.glb\r\n", "", 0);
    else if (strcmp (received->path, "/moved.glb") == 0)
        write_file (out, server->file);
    else
        write_json (out, "404 Not Found", "{}");
}

static void
test_http_job (void)
{
    Server                          *server;
    g_autoptr(LrgHttpAssetGenerator) service = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "a \"duck\"\n${seed}");
    g_autoptr(LrgAssetRequest)       tile = lrg_asset_request_new (LRG_ASSET_KIND_TILE, "x");
    g_autoptr(GBytes)                png = sample_png ();
    g_autoptr(GBytes)                part = NULL;
    g_autoptr(JsonParser)            parser = json_parser_new ();
    g_autoptr(GError)                error = NULL;
    g_autofree gchar                *yaml = NULL;
    g_autofree gchar                *label = NULL;
    g_autofree guint8               *decoded = NULL;
    JsonObject                      *body;
    JsonObject                      *input;
    const Received                  *submit;
    LrgGeneratedAsset               *none;
    Run                              run = { 0 };
    gsize                            size;
    guint                            i;

    SKIP_WITHOUT_HTTP ();
    server = server_new (answer_job);
    server->file = sample_glb ();
    service = service_new (server, JOB_SERVICE);
    g_assert_true (lrg_asset_request_add_reference (request, png, NULL, "duck.png", &error));
    lrg_asset_request_set_parameter (request, "steps", "30");
    lrg_asset_request_set_parameter (request, "fast", "true");
    lrg_asset_request_set_parameter (request, "postcode", "01067");
    lrg_asset_request_set_parameter (request, "code", "0x1F");
    lrg_asset_request_set_parameter (request, "scale", "-7.5e-1");

    /* a kind it does not make is refused before anything is sent */
    none = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), tile, NULL, &error);
    g_assert_null (none);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
    g_clear_error (&error);
    /* so is a missing key */
    g_unsetenv ("LRG_TEST_ASSET_KEY");
    none = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error);
    g_assert_null (none);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_CONFIG);
    g_clear_error (&error);
    g_assert_cmpuint (server->received->len, ==, 0);

    g_setenv ("LRG_TEST_ASSET_KEY", "  " SECRET "\n", TRUE);
    run_generation (&run, service, request, NULL);
    g_assert_no_error (run.error);
    g_assert_cmpfloat (run.at_callback, ==, 1.0);
    g_assert_true (g_bytes_equal (lrg_generated_asset_get_data (run.asset), server->file));

    /* what was sent */
    submit = g_ptr_array_index (server->received, 0);
    g_assert_cmpstr (submit->method, ==, "POST");
    g_assert_cmpstr (submit->path, ==, "/api/jobs?kind=model");
    g_assert_true (json_parser_load_from_data (parser, submit->body, -1, &error));
    g_assert_no_error (error);
    body = json_node_get_object (json_parser_get_root (parser));
    input = json_object_get_object_member (body, "input");
    g_assert_cmpstr (json_object_get_string_member (input, "text"), ==, "a \"duck\"\n${seed}");
    g_assert_false (json_object_has_member (input, "not"));
    g_assert_true (g_str_has_prefix (json_object_get_string_member (input, "image"), "data:image/png;base64,"));
    decoded = g_base64_decode (json_array_get_string_element (json_object_get_array_member (body, "images"), 0), &size);
    part = g_bytes_new (decoded, size);
    g_assert_true (g_bytes_equal (part, png));
    g_assert_cmpint (json_object_get_int_member (body, "steps"), ==, 30);
    g_assert_true (json_node_get_value_type (json_object_get_member (body, "steps")) == G_TYPE_INT64);
    g_assert_true (json_object_get_boolean_member (body, "fast"));
    /* what only looks like a number is not changed */
    g_assert_cmpstr (json_object_get_string_member (body, "postcode"), ==, "01067");
    g_assert_cmpstr (json_object_get_string_member (body, "code"), ==, "0x1F");
    g_assert_cmpfloat (json_object_get_double_member (body, "scale"), ==, -0.75);
    g_assert_false (json_object_has_member (body, "missing"));
    g_assert_cmpfloat (json_object_get_double_member (body, "constant"), ==, 1.5);
    g_assert_cmpstr (json_object_get_string_member (body, "model"), ==, "m-default");
    /* the seed was chosen here, once, and is recorded */
    g_assert_cmpint (json_object_get_int_member (body, "seed"), ==, lrg_generated_asset_get_seed (run.asset));
    g_assert_cmpint (lrg_generated_asset_get_seed (run.asset), >=, 0);
    label = g_strdup_printf ("n-%" G_GINT64_FORMAT "-!", lrg_generated_asset_get_seed (run.asset));
    g_assert_cmpstr (json_object_get_string_member (body, "label"), ==, label);
    /* the key went with every request, in its header only */
    for (i = 0; i < server->received->len; i++)
    {
        const Received *received = g_ptr_array_index (server->received, i);

        g_assert_nonnull (strstr (received->head, "X-Service-Key: " SECRET "\n"));
        g_assert_nonnull (strstr (received->head, "X-Client: game\n"));
        g_assert_null (strstr (received->path, SECRET));
        g_assert_null (strstr (received->body, SECRET));
    }
    g_assert_cmpint (server->polls, ==, 4);
    g_assert_cmpuint (server_count (server, "DELETE", "/api/jobs/a%2Fb%20c"), ==, 0);

    /* and is nowhere in the record, though the server sent it back */
    yaml = lrg_generated_asset_dup_provenance (run.asset);
    g_assert_null (strstr (yaml, SECRET));
    g_assert_null (strstr (yaml, "127.0.0.1"));
    g_assert_cmpstr (lrg_generated_asset_get_model (run.asset), ==, "m-2 ***");
    g_assert_cmpstr (lrg_generated_asset_get_licence (run.asset), ==, "MIT, own server");
    g_assert_cmpstr (lrg_generated_asset_get_generator (run.asset), ==, "local");
    g_object_unref (run.asset);
    server_free (server);
}

static gpointer
cancel_later (gpointer data)
{
    g_usleep (200000);
    g_cancellable_cancel (data);
    return NULL;
}

static void
test_http_job_ends (void)
{
    Server                          *server;
    g_autoptr(LrgHttpAssetGenerator) service = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "x");
    g_autoptr(GCancellable)          cancellable = g_cancellable_new ();
    GThread                         *thread;
    Run                              run = { 0 };

    SKIP_WITHOUT_HTTP ();
    g_setenv ("LRG_TEST_ASSET_KEY", SECRET, TRUE);
    server = server_new (answer_job);

    /* it failed, and says why (with our key in it) */
    server->text = "{\"job\":{\"state\":\"FAILED\"},\"detail\":{\"message\":\"no memory for\\n" SECRET "\"}}";
    expect_failure (server, JOB_SERVICE, LRG_ASSET_KIND_MODEL, LRG_ASSET_GENERATION_ERROR_REMOTE,
                    "the job failed: no memory for ***");

    /* it never ends: cancelled, and the service is told */
    server->text = "{\"job\":{\"state\":\"running\"}}";
    service = service_new (server, JOB_SERVICE);
    thread = g_thread_new ("cancel", cancel_later, cancellable);
    run_generation (&run, service, request, cancellable);
    g_thread_join (thread);
    g_assert_error (run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error (&run.error);
    g_assert_cmpuint (server_count (server, "DELETE", "/api/jobs/a%2Fb%20c"), ==, 1);

    /* or the deadline passes */
    expect_failure (server, "limits: {deadline: 1, poll-interval: 0.1}\nsubmit: {path: /jobs, id: job.id}\n"
                            "poll: {path: '/jobs/${id}', status: job.state}\nresult: {url: x}\n",
                    LRG_ASSET_KIND_MODEL, LRG_ASSET_GENERATION_ERROR_TIMEOUT, "within 1 seconds");
    server_free (server);
}

/* --- answers at once --- */

static void
answer_simple (Server        *server,
               Received      *received,
               GOutputStream *out)
{
    if (strcmp (received->path, "/api/raw") == 0)
        write_file (out, server->file);
    else if (strcmp (received->path, "/api/base64") == 0)
    {
        gsize             size;
        gconstpointer     data = g_bytes_get_data (server->file, &size);
        g_autofree gchar *text = g_base64_encode (data, size);
        g_autofree gchar *json = g_strdup_printf ("{\"images\":[\"%s%s\"],\"info\":{\"seed\":77}}",
                                                  server->text != NULL ? server->text : "", text);

        write_json (out, "200 OK", json);
    }
    else if (strcmp (received->path, "/api/json") == 0)
        write_json (out, "200 OK", server->text);
    else if (strcmp (received->path, "/api/refuse") == 0)
        write_json (out, "401 Unauthorized", "bad key " SECRET);
    else
        write_json (out, "404 Not Found", "");
}

static void
test_http_direct (void)
{
    Server                          *server;
    g_autoptr(LrgHttpAssetGenerator) raw = NULL;
    g_autoptr(LrgHttpAssetGenerator) base64 = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "a square");
    g_autoptr(GError)                error = NULL;
    LrgGeneratedAsset               *asset;

    SKIP_WITHOUT_HTTP ();
    server = server_new (answer_simple);
    server->file = sample_png ();
    g_object_set (request, "width", 16, "height", 16, "seed", (gint64) 3, NULL);

    raw = service_new (server, "submit: {path: /raw, body: {p: '${user_prompt}'}}\nresult: {body: true}\n");
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (raw), request, NULL, &error);
    g_assert_no_error (error);
    /* cleaned like any image: background gone, 16 x 16 */
    g_assert_cmpint (grl_image_get_width (lrg_generated_asset_get_image (asset)), ==, 16);
    g_assert_cmpuint (pixel_at (lrg_generated_asset_get_image (asset), 0, 0)[3], ==, 0);
    g_assert_cmpuint (pixel_at (lrg_generated_asset_get_image (asset), 8, 8)[0], ==, 0xc0);
    g_assert_cmpint (lrg_generated_asset_get_seed (asset), ==, 3);
    g_object_unref (asset);
    g_assert_cmpstr (((Received *) g_ptr_array_index (server->received, 0))->body, ==, "{\"p\":\"a square\"}");

    base64 = service_new (server, "submit: {path: /base64}\nresult: {base64: images.0, seed: info.seed}\n");
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (base64), request, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpint (lrg_generated_asset_get_seed (asset), ==, 77);
    g_object_unref (asset);
    server->text = "data:image/png;base64,";
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (base64), request, NULL, &error);
    g_assert_no_error (error);
    g_object_unref (asset);
    server_free (server);
}

static void
test_http_bad_answers (void)
{
    Server *server;

    SKIP_WITHOUT_HTTP ();
    g_setenv ("LRG_TEST_ASSET_KEY", SECRET, TRUE);
    server = server_new (answer_simple);
    server->file = sample_png ();

#define EXPECT(rest, code, message) \
    expect_failure (server, rest, LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_##code, message)

    /* the wrong kind of file */
    expect_failure (server, "submit: {path: /raw}\nresult: {body: true}\n", LRG_ASSET_KIND_MODEL,
                    LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "GLB");
    EXPECT ("submit: {path: /raw}\nresult: {url: x}\n", REMOTE, "JSON");
    EXPECT ("submit: {path: /raw}\nresult: {body: true}\nlimits: {max-bytes: 50}\n", TOO_LARGE, "50 bytes");
    EXPECT ("submit: {path: /base64}\nresult: {base64: images.0}\nlimits: {max-bytes: 50}\n", TOO_LARGE, "50 bytes");
    EXPECT ("submit: {path: /raw}\nresult: {body: true}\nlimits: {max-dimension: 32}\n", TOO_LARGE, "64 x 64");
    EXPECT ("submit: {path: /base64}\nresult: {base64: images.1}\n", REMOTE, "images.1");
    EXPECT ("auth: {env: LRG_TEST_ASSET_KEY}\nsubmit: {path: /refuse}\nresult: {body: true}\n",
            REMOTE, "HTTP 401: bad key ***");
    EXPECT ("submit: {path: /nowhere}\nresult: {body: true}\n", REMOTE, "HTTP 404");

    /* results elsewhere */
    server->text = "{\"out\":\"http://evil.invalid/x.png\"}";
    EXPECT ("submit: {path: /json}\nresult: {url: out}\n", NETWORK, "evil.invalid");
    server->text = "{\"out\":\"file:///etc/passwd\"}";
    EXPECT ("submit: {path: /json}\nresult: {url: out}\n", NETWORK, "only http and https");
    server->text = "{\"out\":\"//evil.invalid/x.png\"}";
    EXPECT ("submit: {path: /json}\nresult: {url: out}\n", NETWORK, "evil.invalid");

    /* an id that would climb out of its place */
    server->text = "{\"id\":\"..\"}";
    EXPECT ("submit: {path: /json, id: id}\nresult: {path: '/r/${id}/file'}\n", REMOTE, "no usable value");
    /* a number as an id reads the same where people write 1,5 */
    if (setlocale (LC_NUMERIC, "de_DE.UTF-8") == NULL)
        g_test_message ("no German locale: checked in the C locale only");
    server->text = "{\"id\":1.5}";
    EXPECT ("submit: {path: /json, id: id}\nresult: {path: '/r/${id}/file'}\n", REMOTE, "HTTP 404");
    setlocale (LC_NUMERIC, "C");
    g_assert_cmpuint (server_count (server, "GET", "/api/r/1.5/file"), ==, 1);

    server->text = "{\"id\":null}";
    EXPECT ("submit: {path: /json, id: id}\nresult: {path: '/r/${id}/file'}\n", REMOTE, "no job id");
#undef EXPECT
    server_free (server);
}

/* --- other hosts --- */

static void
answer_redirect (Server        *server,
                 Received      *received,
                 GOutputStream *out)
{
    if (g_str_has_prefix (received->path, "/api/away") || strcmp (received->method, "POST") == 0)
    {
        if (strcmp (received->path, "/api/ok") == 0)
            write_json (out, "200 OK", server->text != NULL ? server->text : "{}");
        else
            write_answer (out, "307 Away", server->text, "", 0);
    }
    else if (strcmp (received->path, "/api/loop") == 0)
        write_answer (out, "302 Again", "Location: /api/loop\r\n", "", 0);
    else
        write_file (out, server->file);
}

static void
test_http_other_hosts (void)
{
    Server                          *server;
    Server                          *other;
    g_autoptr(LrgHttpAssetGenerator) service = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_CONCEPT, "x");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(GError)                error = NULL;
    g_autofree gchar                *location = NULL;
    g_autofree gchar                *link = NULL;
    const Received                  *received;

    SKIP_WITHOUT_HTTP ();
    g_setenv ("LRG_TEST_ASSET_KEY", SECRET, TRUE);
    server = server_new (answer_redirect);
    other = server_new (answer_redirect);
    server->file = sample_png ();
    other->file = sample_png ();

    /* the same machine on another port is another host: neither a redirected
     * download nor a redirected submit gets there */
    location = g_strdup_printf ("Location: http://127.0.0.1:%u/x.png\r\n", other->port);
    server->text = NULL;
    expect_failure (server, "auth: {env: LRG_TEST_ASSET_KEY}\nsubmit: {path: /ok}\nresult: {path: /loop}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_NETWORK, "too often");
    server->text = location;
    expect_failure (server, "auth: {env: LRG_TEST_ASSET_KEY}\nsubmit: {path: /away}\nresult: {body: true}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_NETWORK, "another host");
    server->text = "Location: /api/elsewhere\r\n";
    expect_failure (server, "submit: {path: /away}\nresult: {body: true}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_NETWORK, "redirects a POST");
    g_assert_cmpuint (other->received->len, ==, 0);

    /* a listed host gets the download, but neither key nor headers */
    link = g_strdup_printf ("{\"out\":\"http://127.0.0.1:%u/x.png\"}", other->port);
    server->text = link;
    service = service_new (server, "auth: {env: LRG_TEST_ASSET_KEY}\nheaders: {X-Client: game}\n"
                                   "download-hosts: [127.0.0.1]\nsubmit: {path: /ok}\nresult: {url: out}\n");
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (other->received->len, ==, 1);
    received = g_ptr_array_index (other->received, 0);
    g_assert_null (strstr (received->head, SECRET));
    g_assert_null (strstr (received->head, "X-Client"));
    received = g_ptr_array_index (server->received, server->received->len - 1);
    g_assert_nonnull (strstr (received->head, "Authorization: Bearer " SECRET "\n"));
    server_free (server);
    server_free (other);
}

/* --- slow and endless --- */

static void
answer_slow (Server        *server,
             Received      *received,
             GOutputStream *out)
{
    static const gchar head[] = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n";
    g_autofree gchar  *block = g_strnfill (65536, 'x');

    if (strcmp (received->path, "/api/silent") != 0)
        g_output_stream_write_all (out, head, sizeof (head) - 1, NULL, NULL, NULL);
    while (!g_atomic_int_get (&server->stop))
    {
        if (strcmp (received->path, "/api/endless") == 0)
        {
            if (!g_output_stream_write_all (out, block, 65536, NULL, NULL, NULL))
                return;
        }
        else
        {
            g_usleep (50000);
            /* a trickle never trips the idle timeout */
            if (strcmp (received->path, "/api/trickle") == 0 &&
                !g_output_stream_write_all (out, "x", 1, NULL, NULL, NULL))
                return;
        }
    }
}

static void
test_http_slow (void)
{
    Server                          *server;
    g_autoptr(LrgHttpAssetGenerator) silent = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_CONCEPT, "x");
    g_autoptr(GCancellable)          cancellable = g_cancellable_new ();
    GThread                         *thread;
    Run                              run = { 0 };
    gint64                           begin;

    SKIP_WITHOUT_HTTP ();
    server = server_new (answer_slow);
    begin = g_get_monotonic_time ();
    expect_failure (server, "submit: {path: /silent}\nresult: {body: true}\nlimits: {timeout: 1}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_TIMEOUT, "too long");
    expect_failure (server, "submit: {path: /trickle}\nresult: {body: true}\nlimits: {deadline: 1}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_TIMEOUT, "too long");
    expect_failure (server, "submit: {path: /endless}\nresult: {body: true}\nlimits: {max-bytes: 1000000}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_TOO_LARGE, "1000000 bytes");

    /* cancelled while it waits for an answer */
    silent = service_new (server, "submit: {path: /silent}\nresult: {body: true}\n");
    thread = g_thread_new ("cancel", cancel_later, cancellable);
    run_generation (&run, silent, request, cancellable);
    g_thread_join (thread);
    g_assert_error (run.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error (&run.error);
    g_assert_cmpint (g_get_monotonic_time () - begin, <, 15 * G_USEC_PER_SEC);
    server_free (server);

    /* nobody listens */
    server = server_new (answer_slow);
    server_close (server);
    expect_failure (server, "submit: {path: /x}\nresult: {body: true}\n",
                    LRG_ASSET_KIND_CONCEPT, LRG_ASSET_GENERATION_ERROR_NETWORK, "127.0.0.1");
    server_free (server);
}

static void
test_http_key_file (void)
{
    Server                          *server;
    g_autoptr(LrgHttpAssetGenerator) service = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_CONCEPT, "x");
    g_autoptr(LrgGeneratedAsset)     asset = NULL;
    g_autoptr(GError)                error = NULL;
    g_autofree gchar                *dir = NULL;
    g_autofree gchar                *key = NULL;
    g_autofree gchar                *path = NULL;
    g_autofree gchar                *yaml = NULL;

    SKIP_WITHOUT_HTTP ();
    server = server_new (answer_simple);
    server->file = sample_png ();
    dir = make_temp_dir ();
    key = g_build_filename (dir, "key", NULL);
    path = g_build_filename (dir, "service.yaml", NULL);
    yaml = g_strdup_printf ("name: local\nkinds: concept\nendpoint: http://127.0.0.1:%u/api\n"
                            "auth: {file: key, prefix: 'Key '}\nsubmit: {path: /raw}\nresult: {body: true}\n",
                            server->port);
    g_assert_true (g_file_set_contents (path, yaml, -1, NULL));

    /* the file is looked for beside the description, at every request */
    service = lrg_http_asset_generator_new_from_file (path, &error);
    g_assert_no_error (error);
    g_assert_null (lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_CONFIG);
    g_clear_error (&error);
    g_assert_true (g_file_set_contents (key, SECRET "\nX-Injected: 1\n", -1, NULL));
    g_assert_null (lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_CONFIG);
    g_assert_null (strstr (error->message, SECRET));
    g_clear_error (&error);
    g_assert_cmpuint (server->received->len, ==, 0);
    g_assert_true (g_file_set_contents (key, SECRET "\n", -1, NULL));
    asset = lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error);
    g_assert_no_error (error);
    g_assert_nonnull (strstr (((Received *) g_ptr_array_index (server->received, 0))->head,
                              "Authorization: Key " SECRET "\n"));
    remove_dir (dir);
    server_free (server);
}

static void
test_http_without_soup (void)
{
    g_autoptr(LrgHttpAssetGenerator) service = NULL;
    g_autoptr(LrgAssetRequest)       request = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "x");
    g_autoptr(GError)                error = NULL;

    if (lrg_http_asset_generator_is_built_in ())
    {
        g_test_skip ("built with libsoup (SOUP=1)");
        return;
    }
    service = lrg_http_asset_generator_new_from_data (SERVICE_HEAD SERVICE_TAIL, NULL, &error);
    g_assert_no_error (error);
    g_assert_null (lrg_asset_generator_generate (LRG_ASSET_GENERATOR (service), request, NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
    g_assert_nonnull (strstr (error->message, "SOUP=0"));
}

/* ==========================================================================
 * Image models through ai-glib
 * ========================================================================== */

static void
answer_openai (Server        *server,
               Received      *received,
               GOutputStream *out)
{
    if (g_str_has_prefix (received->path, "/v1/images/"))
    {
        gsize             size;
        gconstpointer     data = g_bytes_get_data (server->file, &size);
        g_autofree gchar *text = g_base64_encode (data, size);
        g_autofree gchar *json = NULL;

        if (server->text != NULL && *server->text != '/')
            json = g_strdup_printf ("{\"created\":1,\"data\":[{\"url\":\"%s\"}]}", server->text);
        else if (server->text != NULL)
            json = g_strdup_printf ("{\"created\":1,\"data\":[{\"url\":\"http://127.0.0.1:%u%s\"}]}",
                                    server->port, server->text);
        else
            json = g_strdup_printf ("{\"created\":1,\"data\":[{\"b64_json\":\"%s\"}]}", text);
        write_json (out, "200 OK", json);
    }
    else if (strcmp (received->path, "/image.png") == 0)
        write_file (out, server->file);
    else
        write_json (out, "404 Not Found", "{}");
}

static void
test_ai (void)
{
    Server                        *server;
    Server                        *outsider;
    gchar                         *addresses[7] = { NULL };
    guint                          i;
    g_autoptr(LrgAiAssetGenerator) openai = NULL;
    g_autoptr(LrgAiAssetGenerator) other = NULL;
    g_autoptr(LrgAssetRequest)     request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "a square");
    g_autoptr(LrgAssetRequest)     model = lrg_asset_request_new (LRG_ASSET_KIND_MODEL, "a cube");
    g_autoptr(GBytes)              png = sample_png ();
    g_autoptr(JsonParser)          parser = json_parser_new ();
    g_autoptr(GError)              error = NULL;
    g_autofree gchar              *base = NULL;
    const Received                *received;
    JsonObject                    *body;
    Run                            run = { 0 };
    Run                            linked = { 0 };
    Run                            edited = { 0 };
    Run                            missing = { 0 };

    if (!lrg_ai_asset_generator_is_built_in ())
    {
        openai = lrg_ai_asset_generator_new ("openai", &error);
        g_assert_null (openai);
        g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
        g_clear_error (&error);
        other = lrg_ai_asset_generator_new_for_client (G_OBJECT (request), "x", &error);
        g_assert_null (other);
        g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
        return;
    }

    other = lrg_ai_asset_generator_new ("somebody", &error);
    g_assert_null (other);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
    g_clear_error (&error);
    other = lrg_ai_asset_generator_new_for_client (G_OBJECT (request), "x", &error);
    g_assert_null (other);
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
    g_clear_error (&error);

    /* ai-glib's OpenAI client, talking to this process */
    server = server_new (answer_openai);
    server->file = sample_png ();
    base = g_strdup_printf ("http://127.0.0.1:%u", server->port);
    g_setenv ("OPENAI_BASE_URL", base, TRUE);
    g_setenv ("OPENAI_API_KEY", SECRET, TRUE);
    openai = lrg_ai_asset_generator_new ("openai", &error);
    g_assert_no_error (error);
    lrg_ai_asset_generator_set_licence (openai, "the provider's terms");
    g_assert_false (lrg_asset_generator_supports_kind (LRG_ASSET_GENERATOR (openai), LRG_ASSET_KIND_MODEL));
    g_assert_null (lrg_asset_generator_generate (LRG_ASSET_GENERATOR (openai), model, NULL, &error));
    g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED);
    g_clear_error (&error);

    g_object_set (request, "negative-prompt", "circles", "width", 16, "height", 16, "seed", (gint64) 5, NULL);
    run_generation (&run, openai, request, NULL);
    g_assert_no_error (run.error);
    g_assert_cmpfloat (run.at_callback, ==, 1.0);
    g_assert_cmpuint (server->received->len, ==, 1);
    received = g_ptr_array_index (server->received, 0);
    g_assert_cmpstr (received->path, ==, "/v1/images/generations");
    g_assert_true (json_parser_load_from_data (parser, received->body, -1, &error));
    body = json_node_get_object (json_parser_get_root (parser));
    g_assert_cmpstr (json_object_get_string_member (body, "prompt"), ==, lrg_generated_asset_get_sent_prompt (run.asset));
    g_assert_nonnull (strstr (lrg_generated_asset_get_sent_prompt (run.asset), "magenta"));
    g_assert_true (g_str_has_suffix (lrg_generated_asset_get_sent_prompt (run.asset), "Leave out: circles."));
    g_assert_cmpstr (json_object_get_string_member (body, "size"), ==, "1024x1024");
    /* this model takes no seed, so none is recorded */
    g_assert_cmpint (lrg_generated_asset_get_seed (run.asset), ==, -1);
    g_assert_nonnull (lrg_generated_asset_get_model (run.asset));
    g_assert_cmpstr (lrg_generated_asset_get_licence (run.asset), ==, "the provider's terms");
    g_assert_cmpint (grl_image_get_width (lrg_generated_asset_get_image (run.asset)), ==, 16);
    g_assert_cmpuint (pixel_at (lrg_generated_asset_get_image (run.asset), 0, 0)[3], ==, 0);
    g_object_unref (run.asset);

    /* an address instead of the image */
    server->text = "/image.png";
    run_generation (&linked, openai, request, NULL);
    g_assert_no_error (linked.error);
    g_assert_cmpuint (server_count (server, "GET", "/image.png"), ==, 1);
    received = g_ptr_array_index (server->received, server->received->len - 1);
    g_assert_null (strstr (received->head, SECRET));
    g_object_unref (linked.asset);
    server->text = "/gone.png";
    run_generation (&missing, openai, request, NULL);
    g_assert_error (missing.error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE);
    g_clear_error (&missing.error);

    /* an address is text from outside: not another server of this machine or
     * of the local network, encrypted or not, and nothing but http */
    outsider = server_new (answer_openai);
    outsider->file = sample_png ();
    addresses[0] = g_strdup_printf ("http://127.0.0.1:%u/image.png", outsider->port);
    addresses[1] = g_strdup_printf ("https://127.0.0.1:%u/image.png", outsider->port);
    addresses[2] = g_strdup_printf ("https://[::ffff:127.0.0.1]:%u/image.png", outsider->port);
    addresses[3] = g_strdup ("https://169.254.169.254/latest/meta-data");
    addresses[4] = g_strdup ("https://[fd00::1]/image.png");
    addresses[5] = g_strdup ("file:///etc/passwd");
    for (i = 0; addresses[i] != NULL; i++)
    {
        Run refused = { 0 };

        server->text = addresses[i];
        run_generation (&refused, openai, request, NULL);
        g_test_message ("%s: %s", addresses[i], refused.error != NULL ? refused.error->message : "downloaded");
        g_assert_error (refused.error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK);
        g_assert_null (refused.asset);
        g_assert_nonnull (strstr (refused.error->message, i < 5 ? "neither the provider's own server" : "only http"));
        g_clear_error (&refused.error);
        g_free (addresses[i]);
    }
    g_assert_cmpuint (outsider->received->len, ==, 0);
    server_free (outsider);

    /* with a picture to start from */
    server->text = NULL;
    g_assert_true (lrg_asset_request_add_reference (request, png, "style", "ref.png", &error));
    run_generation (&edited, openai, request, NULL);
    g_assert_no_error (edited.error);
    g_assert_cmpuint (server_count (server, "POST", "/v1/images/edits"), ==, 1);
    g_object_unref (edited.asset);
    server_free (server);
}

int
main (int   argc,
      char *argv[])
{
    /* a proxy of the environment must not see the loopback requests */
    g_setenv ("no_proxy", "127.0.0.1,localhost", TRUE);
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/asset-generation/safe-name", test_safe_name);
    g_test_add_func ("/asset-generation/prompt", test_prompt);
    g_test_add_func ("/asset-generation/request", test_request);
    g_test_add_func ("/asset-generation/validate/image", test_validate_image);
    g_test_add_func ("/asset-generation/validate/hostile", test_validate_hostile);
    g_test_add_func ("/asset-generation/validate/model", test_validate_model);
    g_test_add_func ("/asset-generation/cleanup/key", test_cleanup_key);
    g_test_add_func ("/asset-generation/cleanup/edges", test_cleanup_edges);
    g_test_add_func ("/asset-generation/cleanup/sprite", test_cleanup_sprite);
    g_test_add_func ("/asset-generation/cleanup/seamless", test_cleanup_seamless);
    g_test_add_func ("/asset-generation/cleanup/post-process", test_cleanup_post_process);
    g_test_add_func ("/asset-generation/mock/images", test_mock_images);
    g_test_add_func ("/asset-generation/mock/model", test_mock_model);
    g_test_add_func ("/asset-generation/mock/script", test_mock_script);
    g_test_add_func ("/asset-generation/progress-and-cancel", test_progress_and_cancel);
    g_test_add_func ("/asset-generation/save", test_save);
    g_test_add_func ("/asset-generation/http/description", test_description);
    g_test_add_func ("/asset-generation/http/job", test_http_job);
    g_test_add_func ("/asset-generation/http/job-ends", test_http_job_ends);
    g_test_add_func ("/asset-generation/http/direct", test_http_direct);
    g_test_add_func ("/asset-generation/http/bad-answers", test_http_bad_answers);
    g_test_add_func ("/asset-generation/http/other-hosts", test_http_other_hosts);
    g_test_add_func ("/asset-generation/http/slow", test_http_slow);
    g_test_add_func ("/asset-generation/http/key-file", test_http_key_file);
    g_test_add_func ("/asset-generation/http/without-soup", test_http_without_soup);
    g_test_add_func ("/asset-generation/ai", test_ai);

    return g_test_run ();
}
