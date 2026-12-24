/* lrg-ai-asset-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * ai-glib's types stay in this file. A generation has two halves: ai-glib
 * asks the model on the caller's main context; decoding, a download and
 * the clean-up follow on a worker thread.
 */

#include "config.h"

#include <string.h>

#include "lrg-ai-asset-generator.h"
#include "lrg-asset-generation-private.h"

#ifdef LRG_ENABLE_AI
#include <ai-glib.h>
#endif

/* for an image the model hands out as an address, seconds */
#define DOWNLOAD_TIMEOUT  (60)
#define DOWNLOAD_DEADLINE (300)

struct _LrgAiAssetGenerator
{
    GObject   parent_instance;

    gchar    *name;
    GObject  *client;       /* AiImageGenerator */
    gchar    *licence;
};

static void lrg_ai_asset_generator_iface_init (LrgAssetGeneratorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAiAssetGenerator, lrg_ai_asset_generator, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ASSET_GENERATOR,
                                                      lrg_ai_asset_generator_iface_init))

static void
lrg_ai_asset_generator_finalize (GObject *object)
{
    LrgAiAssetGenerator *self = LRG_AI_ASSET_GENERATOR (object);

    g_free (self->name);
    g_clear_object (&self->client);
    g_free (self->licence);

    G_OBJECT_CLASS (lrg_ai_asset_generator_parent_class)->finalize (object);
}

static void
lrg_ai_asset_generator_class_init (LrgAiAssetGeneratorClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_ai_asset_generator_finalize;
}

static void
lrg_ai_asset_generator_init (LrgAiAssetGenerator *self)
{
}

gboolean
lrg_ai_asset_generator_is_built_in (void)
{
#ifdef LRG_ENABLE_AI
    return TRUE;
#else
    return FALSE;
#endif
}

const gchar *
lrg_ai_asset_generator_get_licence (LrgAiAssetGenerator *self)
{
    g_return_val_if_fail (LRG_IS_AI_ASSET_GENERATOR (self), NULL);
    return self->licence;
}

void
lrg_ai_asset_generator_set_licence (LrgAiAssetGenerator *self,
                                    const gchar         *licence)
{
    gchar *copy;

    g_return_if_fail (LRG_IS_AI_ASSET_GENERATOR (self));

    copy = g_strdup (licence);
    g_free (self->licence);
    self->licence = copy;
}

LrgAiAssetGenerator *
lrg_ai_asset_generator_new_for_client (GObject      *client,
                                       const gchar  *name,
                                       GError      **error)
{
    g_return_val_if_fail (G_IS_OBJECT (client), NULL);
    g_return_val_if_fail (name != NULL && *name != '\0', NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

#ifdef LRG_ENABLE_AI
    if (AI_IS_IMAGE_GENERATOR (client))
    {
        LrgAiAssetGenerator *self = g_object_new (LRG_TYPE_AI_ASSET_GENERATOR, NULL);

        self->name = g_strdup (name);
        self->client = g_object_ref (client);
        return self;
    }
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                 "%s is no AiImageGenerator", G_OBJECT_TYPE_NAME (client));
#else
    g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                         "this libregnum was built without image models (AI=0)");
#endif
    return NULL;
}

LrgAiAssetGenerator *
lrg_ai_asset_generator_new (const gchar  *provider,
                            GError      **error)
{
    g_return_val_if_fail (provider != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

#ifdef LRG_ENABLE_AI
    {
        g_autoptr(GObject) client = NULL;

        /* made directly: ai-glib's factory would link every client it has */
        if (strcmp (provider, "openai") == 0)
            client = G_OBJECT (ai_openai_client_new ());
        else if (strcmp (provider, "openai-compatible") == 0)
            client = G_OBJECT (ai_openai_compatible_client_new ());
        else if (strcmp (provider, "gemini") == 0)
            client = G_OBJECT (ai_gemini_client_new ());
        else if (strcmp (provider, "grok") == 0)
            client = G_OBJECT (ai_grok_client_new ());
        if (client != NULL)
            return lrg_ai_asset_generator_new_for_client (client, provider, error);
    }
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                 "unknown image provider \"%s\" (openai, openai-compatible, gemini, grok)", provider);
#else
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                 "this libregnum was built without image models (AI=0): no \"%s\"", provider);
#endif
    return NULL;
}

static const gchar *
ai_asset_get_name (LrgAssetGenerator *generator)
{
    return LRG_AI_ASSET_GENERATOR (generator)->name;
}

static gboolean
ai_asset_supports_kind (LrgAssetGenerator *generator,
                        LrgAssetKind       kind)
{
    return kind != LRG_ASSET_KIND_MODEL;
}

#ifdef LRG_ENABLE_AI

/* one generation; also what its second half needs */
typedef struct
{
    LrgAssetRequest  *request;
    LrgAssetProgress *progress;      /* or NULL */
    gchar            *licence;
    gchar            *sent_prompt;
    gchar            *model;
    gint64            seed;          /* -1 when the model takes none */
    GBytes           *data;          /* the image, or */
    gchar            *url;           /* where it is */
    gchar            *base_url;      /* of the server that was asked, or NULL */
} Job;

static void
job_free (gpointer data)
{
    Job *job = data;

    g_object_unref (job->request);
    g_clear_object (&job->progress);
    g_free (job->licence);
    g_free (job->sent_prompt);
    g_free (job->model);
    g_clear_pointer (&job->data, g_bytes_unref);
    g_free (job->url);
    g_free (job->base_url);
    g_free (job);
}

static void
report (Job         *job,
        gdouble      fraction,
        const gchar *stage)
{
    if (job->progress != NULL)
        lrg_asset_progress_report (job->progress, fraction, stage);
}

/* The size as the model takes it: one of its pixel sizes, or else the
 * aspect ratio, when it has the one asked for.  Otherwise the model
 * decides; the clean-up scales the result anyway. */
static void
apply_size (Job                    *job,
            AiImageRequest         *wire,
            const AiImageModelInfo *info)
{
    static const struct
    {
        const gchar *name;
        gdouble      ratio;
    } ratios[] = {
        { "1:1", 1.0 }, { "4:3", 4.0 / 3.0 }, { "3:4", 0.75 }, { "3:2", 1.5 }, { "2:3", 2.0 / 3.0 },
        { "16:9", 16.0 / 9.0 }, { "9:16", 9.0 / 16.0 }
    };
    const gchar * const *sizes = info != NULL ? ai_image_model_info_get_sizes (info) : NULL;
    const gchar * const *aspects = info != NULL ? ai_image_model_info_get_aspect_ratios (info) : NULL;
    g_autofree gchar    *size = NULL;
    guint                width;
    guint                height;
    guint                i;

    lrg_asset_request_get_source_size (job->request, &width, &height);
    size = g_strdup_printf ("%ux%u", width, height);
    if (sizes != NULL && g_strv_contains (sizes, size))
    {
        ai_image_request_set_custom_size (wire, size);
        return;
    }
    for (i = 0; aspects != NULL && i < G_N_ELEMENTS (ratios); i++)
    {
        if (ABS ((gdouble) width / height - ratios[i].ratio) < 0.01 && g_strv_contains (aspects, ratios[i].name))
        {
            ai_image_request_set_aspect_ratio (wire, ratios[i].name);
            return;
        }
    }
}

/* The address the client asks its model at, or NULL. */
static gchar *
client_base_url (GObject *client)
{
    GParamSpec *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (client), "base-url");
    gchar      *url = NULL;

    if (pspec != NULL && G_IS_PARAM_SPEC_STRING (pspec))
        g_object_get (client, "base-url", &url, NULL);
    else if (AI_IS_CLIENT (client) && AI_IS_PROVIDER (client))
        url = g_strdup (ai_config_get_base_url (ai_client_get_config (AI_CLIENT (client)),
                                                ai_provider_get_provider_type (AI_PROVIDER (client))));
    return url;
}

/* A model may answer with the address of the image.  It is text from outside:
 * it leads to the server that was asked, or to one of the public internet over
 * https, never into the local network. */
static gboolean
check_download (LrgAiAssetGenerator  *self,
                const gchar          *url,
                const gchar          *base_url,
                GCancellable         *cancellable,
                GError              **error)
{
    g_autoptr(GUri) uri = _lrg_asset_http_parse_url (url, error);
    g_autoptr(GUri) base = base_url != NULL ? _lrg_asset_http_parse_url (base_url, NULL) : NULL;

    if (uri == NULL)
    {
        g_prefix_error (error, "%s: the address of the image: ", self->name);
        return FALSE;
    }
    if (base != NULL && _lrg_asset_http_same_origin (uri, base))
        return TRUE;
    if (strcmp (g_uri_get_scheme (uri), "https") == 0 && _lrg_asset_http_is_public (uri, cancellable))
        return TRUE;
    g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                 "%s: the image is on %s, which is neither the provider's own server nor a public https one",
                 self->name, g_uri_get_host (uri));
    return FALSE;
}

/* the second half, on a worker thread */
static void
finish_job (GTask        *task,
            gpointer      source,
            gpointer      task_data,
            GCancellable *cancellable)
{
    LrgAiAssetGenerator         *self = source;
    Job                         *job = task_data;
    g_autoptr(LrgGeneratedAsset) asset = NULL;
    g_autoptr(LrgAssetLimits)    limits = lrg_asset_limits_new ();
    GError                      *error = NULL;

    if (job->data == NULL)
    {
        LrgAssetHttpExchange exchange = { "GET", NULL, NULL, NULL, NULL, 0, DOWNLOAD_TIMEOUT, 0 };
        guint                status = 0;

        if (!check_download (self, job->url, job->base_url, cancellable, &error))
        {
            g_task_return_error (task, error);
            return;
        }
        report (job, 0.8, "downloading");
        exchange.url = job->url;
        exchange.max_bytes = (gsize) limits->max_bytes;
        exchange.deadline = g_get_monotonic_time () + (gint64) DOWNLOAD_DEADLINE * G_USEC_PER_SEC;
        job->data = _lrg_asset_http_send (&exchange, cancellable, &status, &error);
        if (job->data != NULL && (status < 200 || status >= 300))
            g_set_error (&error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                         "%s: the image could not be downloaded: HTTP %u", self->name, status);
        if (error != NULL)
        {
            g_task_return_error (task, error);
            return;
        }
    }

    report (job, 0.9, "processing");
    asset = lrg_generated_asset_new (job->request, self->name, job->data, limits, &error);
    if (asset == NULL)
    {
        g_task_return_error (task, error);
        return;
    }
    lrg_generated_asset_set_default_licence (asset, job->licence);
    lrg_generated_asset_set_sent_prompt (asset, job->sent_prompt);
    lrg_generated_asset_set_model (asset, job->model);
    lrg_generated_asset_set_seed (asset, job->seed);
    report (job, 1.0, "done");
    g_task_return_pointer (task, g_steal_pointer (&asset), g_object_unref);
}

/* the model answered */
static void
image_made (GObject      *source,
            GAsyncResult *result,
            gpointer      user_data)
{
    g_autoptr(GTask)           task = G_TASK (user_data);
    LrgAiAssetGenerator       *self = g_task_get_source_object (task);
    Job                       *job = g_task_get_task_data (task);
    g_autoptr(AiImageResponse) response = NULL;
    g_autoptr(GError)          error = NULL;
    AiGeneratedImage          *image;

    response = ai_image_generator_generate_image_finish (AI_IMAGE_GENERATOR (source), result, &error);
    if (response == NULL)
    {
        if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_task_return_error (task, g_steal_pointer (&error));
        else
            g_task_return_new_error (task, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                                     "%s: %s", self->name, error->message);
        return;
    }
    if (ai_image_response_get_image_count (response) == 0)
    {
        g_task_return_new_error (task, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                                 "%s: the model gave no image", self->name);
        return;
    }
    image = ai_image_response_get_image (response, 0);
    if (ai_generated_image_is_url (image))
    {
        job->url = g_strdup (ai_generated_image_get_url (image));
        job->base_url = client_base_url (self->client);
    }
    else
        job->data = ai_generated_image_get_bytes (image, &error);
    if (job->url == NULL && job->data == NULL)
    {
        g_task_return_new_error (task, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                                 "%s: %s", self->name, error != NULL ? error->message : "the image is empty");
        return;
    }
    if (ai_image_response_get_model (response) != NULL)
    {
        g_free (job->model);
        job->model = g_strdup (ai_image_response_get_model (response));
    }
    if (ai_generated_image_get_revised_prompt (image) != NULL)
    {
        g_free (job->sent_prompt);
        job->sent_prompt = g_strdup (ai_generated_image_get_revised_prompt (image));
    }
    g_task_run_in_thread (task, finish_job);
}

static void
ai_asset_generate_async (LrgAssetGenerator   *generator,
                         LrgAssetRequest     *request,
                         LrgAssetProgress    *progress,
                         GCancellable        *cancellable,
                         GAsyncReadyCallback  callback,
                         gpointer             user_data)
{
    LrgAiAssetGenerator       *self = LRG_AI_ASSET_GENERATOR (generator);
    AiImageGenerator          *client = AI_IMAGE_GENERATOR (self->client);
    g_autoptr(GTask)           task = NULL;
    g_autoptr(AiImageRequest)  wire = NULL;
    const AiImageModelInfo    *info;
    const gchar               *negative;
    const gchar               *model;
    GError                    *error = NULL;
    Job                       *job;
    guint                      i;

    task = g_task_new (self, cancellable, callback, user_data);
    g_task_set_source_tag (task, ai_asset_generate_async);
    job = g_new0 (Job, 1);
    job->request = g_object_ref (request);
    job->progress = progress != NULL ? g_object_ref (progress) : NULL;
    job->licence = g_strdup (self->licence);
    job->seed = -1;
    g_task_set_task_data (task, job, job_free);

    job->sent_prompt = lrg_asset_request_build_prompt (request, &error);
    if (job->sent_prompt == NULL)
    {
        g_task_return_error (task, error);
        return;
    }
    model = lrg_asset_request_get_model (request);
    if (model == NULL)
        model = ai_image_generator_get_default_model (client);
    job->model = g_strdup (model);
    info = model != NULL ? ai_image_generator_get_model_info (client, model) : NULL;

    /* ai-glib leaves out what a model does not take: say the negative
     * prompt in words, and record no seed that was never used */
    negative = lrg_asset_request_get_negative_prompt (request);
    if (negative != NULL && !(info != NULL && ai_image_model_info_supports (info, AI_IMAGE_CAP_NEGATIVE_PROMPT)))
    {
        gchar *both = g_strdup_printf ("%s Leave out: %s.", job->sent_prompt, negative);

        g_free (job->sent_prompt);
        job->sent_prompt = both;
        negative = NULL;
    }
    wire = ai_image_request_new (job->sent_prompt);
    if (negative != NULL)
        ai_image_request_set_negative_prompt (wire, negative);
    if (model != NULL)
        ai_image_request_set_model (wire, model);
    if (info != NULL && ai_image_model_info_supports (info, AI_IMAGE_CAP_SEED))
    {
        job->seed = lrg_asset_request_get_seed (request);
        if (job->seed < 0)
            job->seed = g_random_int_range (0, G_MAXINT32);
        ai_image_request_set_seed (wire, job->seed);
    }
    apply_size (job, wire, info);
    ai_image_request_set_count (wire, 1);
    ai_image_request_set_output_format (wire, AI_IMAGE_FORMAT_PNG);
    ai_image_request_set_response_format (wire, AI_IMAGE_RESPONSE_BASE64);
    for (i = 0; i < lrg_asset_request_get_n_references (request); i++)
    {
        g_autoptr(AiImage) reference = NULL;
        const gchar       *mime_type;
        const gchar       *role;
        const gchar       *name;
        GBytes            *file = lrg_asset_request_get_reference (request, i, &mime_type, &role, &name);

        reference = ai_image_new_from_bytes (file, mime_type);
        if (role != NULL)
            ai_image_set_role (reference, role);
        if (name != NULL)
            ai_image_set_filename (reference, name);
        ai_image_request_add_reference_image (wire, reference);
    }

    report (job, 0.05, "generating");
    ai_image_generator_generate_image_async (client, wire, cancellable, image_made, g_steal_pointer (&task));
}

#else /* LRG_ENABLE_AI */

/* never reached: without ai-glib no such object can be made */
static void
ai_asset_generate_async (LrgAssetGenerator   *generator,
                         LrgAssetRequest     *request,
                         LrgAssetProgress    *progress,
                         GCancellable        *cancellable,
                         GAsyncReadyCallback  callback,
                         gpointer             user_data)
{
    g_task_report_new_error (generator, callback, user_data, ai_asset_generate_async,
                             LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                             "this libregnum was built without image models (AI=0)");
}

#endif /* LRG_ENABLE_AI */

static void
lrg_ai_asset_generator_iface_init (LrgAssetGeneratorInterface *iface)
{
    iface->get_name = ai_asset_get_name;
    iface->supports_kind = ai_asset_supports_kind;
    iface->generate_async = ai_asset_generate_async;
}
