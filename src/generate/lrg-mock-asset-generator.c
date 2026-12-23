/* lrg-mock-asset-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mock-asset-generator.h"

/* reports made while the delay passes */
#define STEPS          (10)
/* how often a waiting generation looks whether it was cancelled, us */
#define CHECK_INTERVAL (5000)

/* the ball of a model */
#define BALL_RINGS     (16)
#define BALL_SEGMENTS  (24)

struct _LrgMockAssetGenerator
{
    GObject  parent_instance;

    guint    delay;
    GBytes  *response;
    GError  *failure;
};

/* what one generation needs; the generator may change meanwhile */
typedef struct
{
    LrgAssetRequest  *request;
    LrgAssetProgress *progress;     /* or NULL */
    guint             delay;
    GBytes           *response;
    GError           *failure;
} Job;

static void lrg_mock_asset_generator_iface_init (LrgAssetGeneratorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMockAssetGenerator, lrg_mock_asset_generator, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ASSET_GENERATOR,
                                                      lrg_mock_asset_generator_iface_init))

static void
job_free (gpointer data)
{
    Job *job = data;

    g_object_unref (job->request);
    g_clear_object (&job->progress);
    g_clear_pointer (&job->response, g_bytes_unref);
    g_clear_error (&job->failure);
    g_free (job);
}

static void
lrg_mock_asset_generator_finalize (GObject *object)
{
    LrgMockAssetGenerator *self = LRG_MOCK_ASSET_GENERATOR (object);

    g_clear_pointer (&self->response, g_bytes_unref);
    g_clear_error (&self->failure);

    G_OBJECT_CLASS (lrg_mock_asset_generator_parent_class)->finalize (object);
}

static void
lrg_mock_asset_generator_class_init (LrgMockAssetGeneratorClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_mock_asset_generator_finalize;
}

static void
lrg_mock_asset_generator_init (LrgMockAssetGenerator *self)
{
}

LrgMockAssetGenerator *
lrg_mock_asset_generator_new (void)
{
    return g_object_new (LRG_TYPE_MOCK_ASSET_GENERATOR, NULL);
}

void
lrg_mock_asset_generator_set_delay (LrgMockAssetGenerator *self,
                                    guint                  milliseconds)
{
    g_return_if_fail (LRG_IS_MOCK_ASSET_GENERATOR (self));
    self->delay = milliseconds;
}

void
lrg_mock_asset_generator_set_response (LrgMockAssetGenerator *self,
                                       GBytes                *data)
{
    g_return_if_fail (LRG_IS_MOCK_ASSET_GENERATOR (self));

    if (data != NULL)
        g_bytes_ref (data);
    g_clear_pointer (&self->response, g_bytes_unref);
    self->response = data;
}

void
lrg_mock_asset_generator_set_failure (LrgMockAssetGenerator *self,
                                      const GError          *failure)
{
    g_return_if_fail (LRG_IS_MOCK_ASSET_GENERATOR (self));

    g_clear_error (&self->failure);
    if (failure != NULL)
        self->failure = g_error_copy (failure);
}

/* ==========================================================================
 * Placeholders
 * ========================================================================== */

/* everything that makes one request differ from another */
static GRand *
request_random (LrgAssetRequest *request)
{
    g_autoptr(GChecksum) checksum = g_checksum_new (G_CHECKSUM_SHA256);
    g_autofree gchar    *head = NULL;
    guint8               digest[32];
    guint32              seed[8];
    gsize                length = sizeof (digest);
    guint                i;

    head = g_strdup_printf ("%d\n%s\n%s\n%s\n%s\n%" G_GINT64_FORMAT "\n",
                            (gint) lrg_asset_request_get_kind (request),
                            lrg_asset_request_get_prompt (request) != NULL ? lrg_asset_request_get_prompt (request) : "",
                            lrg_asset_request_get_negative_prompt (request) != NULL ? lrg_asset_request_get_negative_prompt (request) : "",
                            lrg_asset_request_get_style (request) != NULL ? lrg_asset_request_get_style (request) : "",
                            lrg_asset_request_get_model (request) != NULL ? lrg_asset_request_get_model (request) : "",
                            lrg_asset_request_get_seed (request));
    g_checksum_update (checksum, (const guchar *) head, -1);
    for (i = 0; i < lrg_asset_request_get_n_references (request); i++)
    {
        GBytes       *file = lrg_asset_request_get_reference (request, i, NULL, NULL, NULL);
        gconstpointer data;
        gsize         size;

        data = g_bytes_get_data (file, &size);
        g_checksum_update (checksum, data, (gssize) size);
    }
    g_checksum_get_digest (checksum, digest, &length);
    for (i = 0; i < 8; i++)
        seed[i] = ((guint32) digest[i * 4] << 24) | ((guint32) digest[i * 4 + 1] << 16) |
                  ((guint32) digest[i * 4 + 2] << 8) | digest[i * 4 + 3];
    return g_rand_new_with_seed_array (seed, 8);
}

static void
hue_color (gdouble  hue,
           gdouble  saturation,
           gdouble  value,
           guint8  *rgb)
{
    guint c;

    for (c = 0; c < 3; c++)
    {
        gdouble k = fmod (hue * 6.0 + (c == 0 ? 5.0 : c == 1 ? 3.0 : 1.0), 6.0);
        gdouble f = CLAMP (MIN (k, 4.0 - k), 0.0, 1.0);

        rgb[c] = (guint8) (255.0 * value * (1.0 - saturation * f) + 0.5);
    }
}

static void
put_pixel (guint8       *pixels,
           guint         at,
           const guint8 *rgb,
           gdouble       light)
{
    guint c;

    for (c = 0; c < 3; c++)
        pixels[at * 4 + c] = (guint8) CLAMP (rgb[c] * light, 0.0, 255.0);
    pixels[at * 4 + 3] = 255;
}

/* a creature of 6 x 12 mirrored cells with an outline and eyes */
static void
paint_sprite (GRand           *random,
              LrgAssetRequest *request,
              guint8          *pixels,
              guint            width,
              guint            height)
{
    LrgAssetCleanup *cleanup = lrg_asset_request_get_cleanup (request);
    guint8           cells[14][14];
    guint8           background[3] = { 255, 0, 255 };
    guint8           body[3];
    guint8           belly[3];
    guint8           outline[3];
    gdouble          hue = g_rand_double_range (random, 0.05, 0.7);   /* away from magenta */
    guint            x;
    guint            y;
    guint            eyes;

    memset (cells, 0, sizeof (cells));
    if (cleanup != NULL)
        lrg_asset_cleanup_get_key_color (cleanup, &background[0], &background[1], &background[2]);
    hue_color (hue, 0.65, 0.85, body);
    hue_color (hue + 0.08, 0.35, 0.95, belly);
    hue_color (hue, 0.7, 0.25, outline);
    for (y = 1; y <= 12; y++)
    {
        for (x = 1; x <= 6; x++)
        {
            /* full near the middle, ragged outside */
            gdouble away = hypot ((6.5 - x) / 6.0, (y - 6.5) / 6.5);
            guint8  cell = 0;

            if (away < 0.45)
                cell = g_rand_double (random) < 0.3 ? 2 : 1;
            else if (away < 1.0 && g_rand_double (random) < 1.3 - away)
                cell = 1;
            cells[y][x] = cells[y][13 - x] = cell;
        }
    }
    eyes = (guint) g_rand_int_range (random, 4, 6);
    cells[eyes][5] = cells[eyes][8] = 3;

    for (y = 0; y < height; y++)
    {
        for (x = 0; x < width; x++)
        {
            guint         side = MIN (width, height);
            gint          cx = (gint) floor (((gdouble) x - (width - side) * 0.5) * 16.0 / side) - 1;
            gint          cy = (gint) floor (((gdouble) y - (height - side) * 0.5) * 16.0 / side) - 1;
            const guint8 *color = background;
            gdouble       light = 1.0;

            if (cx >= 0 && cy >= 0 && cx < 14 && cy < 14)
            {
                switch (cells[cy][cx])
                {
                case 1:
                    color = body;
                    light = 1.1 - 0.03 * cy;
                    break;
                case 2:
                    color = belly;
                    light = 1.0;
                    break;
                case 3:
                    color = outline;
                    light = 0.3;
                    break;
                default:
                    if ((cx > 0 && cells[cy][cx - 1]) || (cx < 13 && cells[cy][cx + 1]) ||
                        (cy > 0 && cells[cy - 1][cx]) || (cy < 13 && cells[cy + 1][cx]))
                        color = outline;
                    break;
                }
            }
            put_pixel (pixels, y * width + x, color, light);
        }
    }
}

/* cells around random points, on a slope that does not repeat */
static void
paint_surface (GRand  *random,
               guint8 *pixels,
               guint   width,
               guint   height)
{
    gdouble points[24][2];
    guint8  colors[24][3];
    gdouble hue = g_rand_double (random);
    guint   i;
    guint   x;
    guint   y;

    for (i = 0; i < 24; i++)
    {
        points[i][0] = g_rand_double (random);
        points[i][1] = g_rand_double (random);
        hue_color (hue + g_rand_double_range (random, 0.0, 0.06), g_rand_double_range (random, 0.25, 0.4),
                   g_rand_double_range (random, 0.5, 0.75), colors[i]);
    }
    for (y = 0; y < height; y++)
    {
        for (x = 0; x < width; x++)
        {
            gdouble u = (x + 0.5) / width;
            gdouble v = (y + 0.5) / height;
            gdouble nearest = 10.0;
            gdouble second = 10.0;
            guint   which = 0;

            for (i = 0; i < 24; i++)
            {
                gdouble d = hypot (points[i][0] - u, points[i][1] - v);

                if (d < nearest)
                {
                    second = nearest;
                    nearest = d;
                    which = i;
                }
                else if (d < second)
                    second = d;
            }
            put_pixel (pixels, y * width + x, colors[which],
                       (0.55 + 0.45 * MIN ((second - nearest) * 30.0, 1.0)) * (0.85 + 0.3 * u));
        }
    }
}

/* a sky and three ranges of hills */
static void
paint_landscape (GRand  *random,
                 guint8 *pixels,
                 guint   width,
                 guint   height)
{
    gdouble phase[3][3];
    guint8  colors[4][3];
    gdouble hue = g_rand_double (random);
    guint   i;
    guint   k;
    guint   x;
    guint   y;

    for (i = 0; i < 4; i++)
        hue_color (hue + i * 0.05, 0.2 + 0.15 * i, 0.95 - 0.22 * i, colors[i]);
    for (i = 0; i < 3; i++)
        for (k = 0; k < 3; k++)
            phase[i][k] = g_rand_double_range (random, 0.0, 2.0 * G_PI);
    for (x = 0; x < width; x++)
    {
        gdouble u = (gdouble) x / width;
        gdouble ridge[3];

        for (i = 0; i < 3; i++)
            ridge[i] = 0.4 + 0.17 * i + 0.07 * sin (u * 5.0 + phase[i][0]) +
                       0.03 * sin (u * 13.0 + phase[i][1]) + 0.01 * sin (u * 41.0 + phase[i][2]);
        for (y = 0; y < height; y++)
        {
            gdouble v = (gdouble) y / height;
            guint   layer = v > ridge[2] ? 3 : v > ridge[1] ? 2 : v > ridge[0] ? 1 : 0;

            put_pixel (pixels, y * width + x, colors[layer], layer == 0 ? 0.8 + 0.4 * v : 1.0);
        }
    }
}

static GBytes *
make_image (LrgAssetRequest *request)
{
    g_autoptr(GRand)    random = request_random (request);
    g_autoptr(GrlImage) image = NULL;
    g_autofree guint8  *pixels = NULL;
    guint8             *png;
    guint               width;
    guint               height;
    gsize               size;

    lrg_asset_request_get_source_size (request, &width, &height);
    pixels = g_malloc ((gsize) width * height * 4);
    switch (lrg_asset_request_get_kind (request))
    {
    case LRG_ASSET_KIND_SPRITE:
        paint_sprite (random, request, pixels, width, height);
        break;
    case LRG_ASSET_KIND_CONCEPT:
        paint_landscape (random, pixels, width, height);
        break;
    case LRG_ASSET_KIND_TILE:
    case LRG_ASSET_KIND_TEXTURE:
    case LRG_ASSET_KIND_MODEL:
    default:
        paint_surface (random, pixels, width, height);
        break;
    }
    image = grl_image_new_from_pixels ((gint) width, (gint) height,
                                       GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
    png = grl_image_export_to_memory (image, ".png", &size);
    return g_bytes_new_take (png, size);
}

static void
append_le32 (GByteArray *out,
             guint32     value)
{
    value = GUINT32_TO_LE (value);
    g_byte_array_append (out, (const guint8 *) &value, 4);
}

static void
append_floats (GByteArray   *out,
               const gfloat *values,
               guint         n)
{
    guint i;

    for (i = 0; i < n; i++)
    {
        guint32 bits;

        memcpy (&bits, &values[i], 4);
        append_le32 (out, bits);
    }
}

/* A ball with bumps as a GLB: positions, uvs and indices in one buffer.
 * The smallest file that is a model, not a general writer. */
static GBytes *
make_model (LrgAssetRequest *request)
{
    g_autoptr(GRand)      random = request_random (request);
    g_autoptr(GByteArray) binary = g_byte_array_new ();
    g_autoptr(GString)    json = g_string_new (NULL);
    GByteArray           *glb;
    gfloat                min[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
    gfloat                max[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
    gdouble               bumps[4];
    guint8                rgb[3];
    gchar                 numbers[9][G_ASCII_DTOSTR_BUF_SIZE];
    const guint           n_vertices = (BALL_RINGS + 1) * (BALL_SEGMENTS + 1);
    const guint           n_indices = BALL_RINGS * BALL_SEGMENTS * 6;
    guint                 ring;
    guint                 segment;
    guint                 c;

    for (c = 0; c < 4; c++)
        bumps[c] = g_rand_double_range (random, 0.0, 2.0 * G_PI);
    hue_color (g_rand_double (random), 0.6, 0.8, rgb);

    for (ring = 0; ring <= BALL_RINGS; ring++)
    {
        for (segment = 0; segment <= BALL_SEGMENTS; segment++)
        {
            gdouble polar = G_PI * ring / BALL_RINGS;
            gdouble around = 2.0 * G_PI * (segment % BALL_SEGMENTS) / BALL_SEGMENTS;
            gdouble radius;
            gfloat  p[3];

            /* the bumps fade out at the poles, where every segment meets */
            radius = 0.5 + 0.08 * sin (polar) * (sin (around * 3.0 + bumps[0]) * sin (polar * 4.0 + bumps[1]) +
                                                 0.5 * sin (around * 5.0 + bumps[2]) * sin (polar * 7.0 + bumps[3]));
            p[0] = (gfloat) (radius * sin (polar) * cos (around));
            p[1] = (gfloat) (radius * cos (polar));
            p[2] = (gfloat) (radius * sin (polar) * sin (around));
            for (c = 0; c < 3; c++)
            {
                min[c] = MIN (min[c], p[c]);
                max[c] = MAX (max[c], p[c]);
            }
            append_floats (binary, p, 3);
        }
    }
    for (ring = 0; ring <= BALL_RINGS; ring++)
    {
        for (segment = 0; segment <= BALL_SEGMENTS; segment++)
        {
            gfloat uv[2];

            uv[0] = (gfloat) segment / BALL_SEGMENTS;
            uv[1] = (gfloat) ring / BALL_RINGS;
            append_floats (binary, uv, 2);
        }
    }
    for (ring = 0; ring < BALL_RINGS; ring++)
    {
        for (segment = 0; segment < BALL_SEGMENTS; segment++)
        {
            guint32 a = ring * (BALL_SEGMENTS + 1) + segment;
            guint32 b = a + BALL_SEGMENTS + 1;

            /* counter-clockwise from outside */
            append_le32 (binary, a);
            append_le32 (binary, a + 1);
            append_le32 (binary, b);
            append_le32 (binary, a + 1);
            append_le32 (binary, b + 1);
            append_le32 (binary, b);
        }
    }

    for (c = 0; c < 3; c++)
    {
        g_ascii_dtostr (numbers[c], G_ASCII_DTOSTR_BUF_SIZE, min[c]);
        g_ascii_dtostr (numbers[3 + c], G_ASCII_DTOSTR_BUF_SIZE, max[c]);
        g_ascii_dtostr (numbers[6 + c], G_ASCII_DTOSTR_BUF_SIZE, pow (rgb[c] / 255.0, 2.2));
    }
    g_string_append (json, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"libregnum mock\"},\"scene\":0,"
                           "\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"placeholder\",\"mesh\":0}],");
    g_string_append_printf (json, "\"materials\":[{\"name\":\"placeholder\",\"pbrMetallicRoughness\":"
                                  "{\"baseColorFactor\":[%s,%s,%s,1],\"metallicFactor\":0}}],",
                            numbers[6], numbers[7], numbers[8]);
    g_string_append (json, "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},"
                           "\"indices\":2,\"material\":0}]}],");
    g_string_append_printf (json, "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":%u,"
                                  "\"type\":\"VEC3\",\"min\":[%s,%s,%s],\"max\":[%s,%s,%s]},"
                                  "{\"bufferView\":1,\"componentType\":5126,\"count\":%u,\"type\":\"VEC2\"},"
                                  "{\"bufferView\":2,\"componentType\":5125,\"count\":%u,\"type\":\"SCALAR\"}],",
                            n_vertices, numbers[0], numbers[1], numbers[2], numbers[3], numbers[4], numbers[5],
                            n_vertices, n_indices);
    g_string_append_printf (json, "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":%u},"
                                  "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u},"
                                  "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u}],"
                                  "\"buffers\":[{\"byteLength\":%u}]}",
                            n_vertices * 12, n_vertices * 12, n_vertices * 8,
                            n_vertices * 20, n_indices * 4, binary->len);
    while (json->len % 4 != 0)
        g_string_append_c (json, ' ');

    glb = g_byte_array_new ();
    g_byte_array_append (glb, (const guint8 *) "glTF", 4);
    append_le32 (glb, 2);
    append_le32 (glb, 12 + 8 + (guint32) json->len + 8 + binary->len);
    append_le32 (glb, (guint32) json->len);
    g_byte_array_append (glb, (const guint8 *) "JSON", 4);
    g_byte_array_append (glb, (const guint8 *) json->str, (guint) json->len);
    append_le32 (glb, binary->len);
    g_byte_array_append (glb, (const guint8 *) "BIN\0", 4);
    g_byte_array_append (glb, binary->data, binary->len);
    return g_byte_array_free_to_bytes (glb);
}

/* ==========================================================================
 * Generating
 * ========================================================================== */

static void
run_job (GTask        *task,
         gpointer      source,
         gpointer      task_data,
         GCancellable *cancellable)
{
    Job                         *job = task_data;
    g_autoptr(LrgGeneratedAsset) asset = NULL;
    g_autoptr(GBytes)            data = NULL;
    GError                      *error = NULL;
    gint64                       begin = g_get_monotonic_time ();
    guint                        step;

    for (step = 1; step <= STEPS; step++)
    {
        gint64 until = begin + (gint64) job->delay * 1000 * step / STEPS;

        while (g_get_monotonic_time () < until && !g_cancellable_is_cancelled (cancellable))
            g_usleep ((gulong) CLAMP (until - g_get_monotonic_time (), 1, CHECK_INTERVAL));
        if (g_task_return_error_if_cancelled (task))
            return;
        if (job->progress != NULL)
            lrg_asset_progress_report (job->progress, 0.9 * step / STEPS, "generating");
    }
    if (job->failure != NULL)
    {
        g_task_return_error (task, g_error_copy (job->failure));
        return;
    }

    if (job->response != NULL)
        data = g_bytes_ref (job->response);
    else if (lrg_asset_request_get_kind (job->request) == LRG_ASSET_KIND_MODEL)
        data = make_model (job->request);
    else
        data = make_image (job->request);
    if (job->progress != NULL)
        lrg_asset_progress_report (job->progress, 0.95, "processing");
    asset = lrg_generated_asset_new (job->request, "mock", data, NULL, &error);
    if (asset == NULL)
    {
        g_task_return_error (task, error);
        return;
    }
    lrg_generated_asset_set_default_licence (asset, "placeholder, not generated by a model");
    if (job->progress != NULL)
        lrg_asset_progress_report (job->progress, 1.0, "done");
    g_task_return_pointer (task, g_steal_pointer (&asset), g_object_unref);
}

static const gchar *
mock_get_name (LrgAssetGenerator *generator)
{
    return "mock";
}

static void
mock_generate_async (LrgAssetGenerator   *generator,
                     LrgAssetRequest     *request,
                     LrgAssetProgress    *progress,
                     GCancellable        *cancellable,
                     GAsyncReadyCallback  callback,
                     gpointer             user_data)
{
    LrgMockAssetGenerator *self = LRG_MOCK_ASSET_GENERATOR (generator);
    g_autoptr(GTask)       task = NULL;
    Job                   *job;

    job = g_new0 (Job, 1);
    job->request = g_object_ref (request);
    job->progress = progress != NULL ? g_object_ref (progress) : NULL;
    job->delay = self->delay;
    job->response = self->response != NULL ? g_bytes_ref (self->response) : NULL;
    job->failure = self->failure != NULL ? g_error_copy (self->failure) : NULL;

    task = g_task_new (self, cancellable, callback, user_data);
    g_task_set_source_tag (task, mock_generate_async);
    g_task_set_task_data (task, job, job_free);
    g_task_run_in_thread (task, run_job);
}

static void
lrg_mock_asset_generator_iface_init (LrgAssetGeneratorInterface *iface)
{
    iface->get_name = mock_get_name;
    iface->generate_async = mock_generate_async;
}
