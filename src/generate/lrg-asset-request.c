/* lrg-asset-request.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-asset-request.h"
#include "lrg-asset-validation.h"

/* the largest sides that can be asked for, pixels */
#define MAX_SIZE        (16384)
#define MAX_SOURCE_SIZE (8192)
#define DEFAULT_SOURCE  (1024)

typedef struct
{
    GBytes      *data;
    const gchar *mime_type;      /* static */
    gchar       *role;
    gchar       *name;
} Reference;

struct _LrgAssetRequest
{
    GObject          parent_instance;

    LrgAssetKind     kind;
    gchar           *prompt;
    gchar           *negative_prompt;
    gchar           *style;
    gchar           *template;
    gchar           *model;
    gchar           *licence;
    gint64           seed;
    guint            width;
    guint            height;
    guint            source_width;
    guint            source_height;
    LrgAssetCleanup *cleanup;
    GPtrArray       *references;     /* Reference */
    GHashTable      *parameters;     /* name -> value */
};

enum
{
    PROP_0,
    PROP_KIND,
    PROP_PROMPT,
    PROP_NEGATIVE_PROMPT,
    PROP_STYLE,
    PROP_TEMPLATE,
    PROP_MODEL,
    PROP_LICENCE,
    PROP_SEED,
    PROP_WIDTH,
    PROP_HEIGHT,
    PROP_SOURCE_WIDTH,
    PROP_SOURCE_HEIGHT,
    PROP_CLEANUP,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgAssetRequest, lrg_asset_request, G_TYPE_OBJECT)

static void
reference_free (gpointer data)
{
    Reference *reference = data;

    g_bytes_unref (reference->data);
    g_free (reference->role);
    g_free (reference->name);
    g_free (reference);
}

static void
add_reference (LrgAssetRequest *self,
               GBytes          *data,
               const gchar     *mime_type,
               const gchar     *role,
               const gchar     *name)
{
    Reference *reference;

    reference = g_new0 (Reference, 1);
    reference->data = g_bytes_ref (data);
    reference->mime_type = mime_type;
    /* a file's name can be any bytes */
    reference->role = role != NULL ? g_utf8_make_valid (role, -1) : NULL;
    reference->name = name != NULL ? g_utf8_make_valid (name, -1) : NULL;
    g_ptr_array_add (self->references, reference);
}

static void
lrg_asset_request_constructed (GObject *object)
{
    LrgAssetRequest *self = LRG_ASSET_REQUEST (object);

    G_OBJECT_CLASS (lrg_asset_request_parent_class)->constructed (object);

    if (self->cleanup == NULL)
        self->cleanup = lrg_asset_cleanup_new_for_kind (self->kind);
}

static void
lrg_asset_request_finalize (GObject *object)
{
    LrgAssetRequest *self = LRG_ASSET_REQUEST (object);

    g_free (self->prompt);
    g_free (self->negative_prompt);
    g_free (self->style);
    g_free (self->template);
    g_free (self->model);
    g_free (self->licence);
    g_clear_object (&self->cleanup);
    g_ptr_array_unref (self->references);
    g_hash_table_unref (self->parameters);

    G_OBJECT_CLASS (lrg_asset_request_parent_class)->finalize (object);
}

static void
lrg_asset_request_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    LrgAssetRequest *self = LRG_ASSET_REQUEST (object);

    switch (prop_id)
    {
    case PROP_KIND:
        g_value_set_enum (value, self->kind);
        break;
    case PROP_PROMPT:
        g_value_set_string (value, self->prompt);
        break;
    case PROP_NEGATIVE_PROMPT:
        g_value_set_string (value, self->negative_prompt);
        break;
    case PROP_STYLE:
        g_value_set_string (value, self->style);
        break;
    case PROP_TEMPLATE:
        g_value_set_string (value, self->template);
        break;
    case PROP_MODEL:
        g_value_set_string (value, self->model);
        break;
    case PROP_LICENCE:
        g_value_set_string (value, self->licence);
        break;
    case PROP_SEED:
        g_value_set_int64 (value, self->seed);
        break;
    case PROP_WIDTH:
        g_value_set_uint (value, self->width);
        break;
    case PROP_HEIGHT:
        g_value_set_uint (value, self->height);
        break;
    case PROP_SOURCE_WIDTH:
        g_value_set_uint (value, self->source_width);
        break;
    case PROP_SOURCE_HEIGHT:
        g_value_set_uint (value, self->source_height);
        break;
    case PROP_CLEANUP:
        g_value_set_object (value, self->cleanup);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

/* an empty string is the same as none */
static void
take_string (gchar       **field,
             const GValue *value)
{
    const gchar *text = g_value_get_string (value);

    g_free (*field);
    *field = text != NULL && *text != '\0' ? g_strdup (text) : NULL;
}

static void
lrg_asset_request_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    LrgAssetRequest *self = LRG_ASSET_REQUEST (object);

    switch (prop_id)
    {
    case PROP_KIND:
        self->kind = g_value_get_enum (value);
        break;
    case PROP_PROMPT:
        take_string (&self->prompt, value);
        break;
    case PROP_NEGATIVE_PROMPT:
        take_string (&self->negative_prompt, value);
        break;
    case PROP_STYLE:
        take_string (&self->style, value);
        break;
    case PROP_TEMPLATE:
        take_string (&self->template, value);
        break;
    case PROP_MODEL:
        take_string (&self->model, value);
        break;
    case PROP_LICENCE:
        take_string (&self->licence, value);
        break;
    case PROP_SEED:
        self->seed = g_value_get_int64 (value);
        break;
    case PROP_WIDTH:
        self->width = g_value_get_uint (value);
        break;
    case PROP_HEIGHT:
        self->height = g_value_get_uint (value);
        break;
    case PROP_SOURCE_WIDTH:
        self->source_width = g_value_get_uint (value);
        break;
    case PROP_SOURCE_HEIGHT:
        self->source_height = g_value_get_uint (value);
        break;
    case PROP_CLEANUP:
        g_set_object (&self->cleanup, g_value_get_object (value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        break;
    }
}

static void
lrg_asset_request_class_init (LrgAssetRequestClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS (klass);
    const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

    object_class->constructed = lrg_asset_request_constructed;
    object_class->finalize = lrg_asset_request_finalize;
    object_class->get_property = lrg_asset_request_get_property;
    object_class->set_property = lrg_asset_request_set_property;

    /**
     * LrgAssetRequest:kind:
     *
     * What to make.
     *
     * Since: 0.34
     */
    properties[PROP_KIND] =
        g_param_spec_enum ("kind", NULL, NULL, LRG_TYPE_ASSET_KIND, LRG_ASSET_KIND_SPRITE,
                           flags | G_PARAM_CONSTRUCT_ONLY);
    /**
     * LrgAssetRequest:prompt:
     *
     * What the asset shows.
     *
     * Since: 0.34
     */
    properties[PROP_PROMPT] = g_param_spec_string ("prompt", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:negative-prompt:
     *
     * What must not be in it.
     *
     * Since: 0.34
     */
    properties[PROP_NEGATIVE_PROMPT] = g_param_spec_string ("negative-prompt", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:style:
     *
     * The style, kept apart so that a game can use one for all its assets.
     *
     * Since: 0.34
     */
    properties[PROP_STYLE] = g_param_spec_string ("style", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:template:
     *
     * How the prompt is put together (lrg_asset_request_build_prompt()),
     * %NULL for lrg_asset_request_get_default_template(). "${prompt}" sends
     * the prompt as it is.
     *
     * Since: 0.34
     */
    properties[PROP_TEMPLATE] = g_param_spec_string ("template", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:model:
     *
     * The generator's model, %NULL for its default.
     *
     * Since: 0.34
     */
    properties[PROP_MODEL] = g_param_spec_string ("model", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:licence:
     *
     * The licence note to record with the asset, %NULL for the
     * generator's.
     *
     * Since: 0.34
     */
    properties[PROP_LICENCE] = g_param_spec_string ("licence", NULL, NULL, NULL, flags);
    /**
     * LrgAssetRequest:seed:
     *
     * The seed, -1 to let the generator choose.
     *
     * Since: 0.34
     */
    properties[PROP_SEED] = g_param_spec_int64 ("seed", NULL, NULL, -1, G_MAXINT64, -1, flags);
    /**
     * LrgAssetRequest:width:
     *
     * Width of the finished image, 0 for whatever comes out of the
     * clean-up.
     *
     * Since: 0.34
     */
    properties[PROP_WIDTH] = g_param_spec_uint ("width", NULL, NULL, 0, MAX_SIZE, 0, flags);
    /**
     * LrgAssetRequest:height:
     *
     * Height of the finished image, 0 for whatever comes out of the
     * clean-up.
     *
     * Since: 0.34
     */
    properties[PROP_HEIGHT] = g_param_spec_uint ("height", NULL, NULL, 0, MAX_SIZE, 0, flags);
    /**
     * LrgAssetRequest:source-width:
     *
     * Width to generate in. Image models have sizes they were trained on;
     * a 32 pixel sprite is painted large and scaled.
     *
     * Since: 0.34
     */
    properties[PROP_SOURCE_WIDTH] =
        g_param_spec_uint ("source-width", NULL, NULL, 16, MAX_SOURCE_SIZE, DEFAULT_SOURCE, flags);
    /**
     * LrgAssetRequest:source-height:
     *
     * Height to generate in.
     *
     * Since: 0.34
     */
    properties[PROP_SOURCE_HEIGHT] =
        g_param_spec_uint ("source-height", NULL, NULL, 16, MAX_SOURCE_SIZE, DEFAULT_SOURCE, flags);
    /**
     * LrgAssetRequest:cleanup:
     *
     * What is done to the image, %NULL to only scale it.
     *
     * Since: 0.34
     */
    properties[PROP_CLEANUP] =
        g_param_spec_object ("cleanup", NULL, NULL, LRG_TYPE_ASSET_CLEANUP, flags);

    g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_asset_request_init (LrgAssetRequest *self)
{
    self->seed = -1;
    self->source_width = DEFAULT_SOURCE;
    self->source_height = DEFAULT_SOURCE;
    self->references = g_ptr_array_new_with_free_func (reference_free);
    self->parameters = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgAssetRequest *
lrg_asset_request_new (LrgAssetKind  kind,
                       const gchar  *prompt)
{
    return g_object_new (LRG_TYPE_ASSET_REQUEST, "kind", kind, "prompt", prompt, NULL);
}

LrgAssetRequest *
lrg_asset_request_copy (LrgAssetRequest *self)
{
    LrgAssetRequest *copy;
    GHashTableIter   iter;
    gpointer         key;
    gpointer         value;
    guint            i;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);

    copy = lrg_asset_request_new (self->kind, self->prompt);
    copy->negative_prompt = g_strdup (self->negative_prompt);
    copy->style = g_strdup (self->style);
    copy->template = g_strdup (self->template);
    copy->model = g_strdup (self->model);
    copy->licence = g_strdup (self->licence);
    copy->seed = self->seed;
    copy->width = self->width;
    copy->height = self->height;
    copy->source_width = self->source_width;
    copy->source_height = self->source_height;
    g_clear_object (&copy->cleanup);
    if (self->cleanup != NULL)
        copy->cleanup = lrg_asset_cleanup_copy (self->cleanup);
    for (i = 0; i < self->references->len; i++)
    {
        const Reference *reference = g_ptr_array_index (self->references, i);

        add_reference (copy, reference->data, reference->mime_type, reference->role, reference->name);
    }
    g_hash_table_iter_init (&iter, self->parameters);
    while (g_hash_table_iter_next (&iter, &key, &value))
        g_hash_table_insert (copy->parameters, g_strdup (key), g_strdup (value));
    return copy;
}

/* ==========================================================================
 * Prompt
 * ========================================================================== */

const gchar *
lrg_asset_request_get_default_template (LrgAssetKind kind)
{
    switch (kind)
    {
    case LRG_ASSET_KIND_SPRITE:
        return "${prompt}[, ${style}]. A single game sprite: one subject, all of it visible and centred, "
               "with a clear silhouette and even light; no text, no frame, no shadow on the ground"
               "[, on a completely flat and even ${key_color} background that appears nowhere in the subject].";
    case LRG_ASSET_KIND_TILE:
        return "${prompt}[, ${style}]. A square game tile seen straight on that repeats in all directions: "
               "even light, no single feature that stands out, no text, no frame, no perspective.";
    case LRG_ASSET_KIND_TEXTURE:
        return "${prompt}[, ${style}]. A seamless surface texture photographed straight on: even, shadowless "
               "light, the same scale everywhere, no text, no frame, no perspective.";
    case LRG_ASSET_KIND_MODEL:
        return "${prompt}[, ${style}]";
    case LRG_ASSET_KIND_CONCEPT:
    default:
        return "${prompt}[, ${style}]. Concept art for a game.";
    }
}

/* the background as an image model understands it best: by name */
static gchar *
describe_key_color (LrgAssetCleanup *cleanup)
{
    static const struct
    {
        guint        rgb;
        const gchar *name;
    } names[] = {
        { 0xff00ff, "magenta" }, { 0x00ff00, "green" }, { 0x0000ff, "blue" }, { 0x00ffff, "cyan" },
        { 0xffffff, "white" }, { 0x000000, "black" }
    };
    guint8 r;
    guint8 g;
    guint8 b;
    guint  i;

    if (cleanup == NULL || lrg_asset_cleanup_get_key_mode (cleanup) == LRG_ASSET_KEY_MODE_NONE)
        return NULL;
    lrg_asset_cleanup_get_key_color (cleanup, &r, &g, &b);
    for (i = 0; i < G_N_ELEMENTS (names); i++)
        if (names[i].rgb == (((guint) r << 16) | ((guint) g << 8) | b))
            return g_strdup_printf ("%s (#%02X%02X%02X)", names[i].name, r, g, b);
    return g_strdup_printf ("#%02X%02X%02X", r, g, b);
}

/* a template variable; NULL and @known FALSE for an unknown name */
static gchar *
lookup_variable (LrgAssetRequest *self,
                 const gchar     *name,
                 gboolean        *known)
{
    *known = TRUE;
    if (strcmp (name, "prompt") == 0)
        return g_strdup (self->prompt);
    if (strcmp (name, "style") == 0)
        return g_strdup (self->style);
    if (strcmp (name, "width") == 0)
        return self->width != 0 ? g_strdup_printf ("%u", self->width) : NULL;
    if (strcmp (name, "height") == 0)
        return self->height != 0 ? g_strdup_printf ("%u", self->height) : NULL;
    if (strcmp (name, "key_color") == 0)
        return describe_key_color (self->cleanup);
    if (strcmp (name, "kind") == 0)
    {
        g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);

        return g_strdup (g_enum_get_value (klass, self->kind)->value_nick);
    }
    *known = FALSE;
    return NULL;
}

gchar *
lrg_asset_request_build_prompt (LrgAssetRequest  *self,
                                GError          **error)
{
    g_autoptr(GString) out = NULL;
    const gchar       *template;
    const gchar       *p;
    gboolean           bracket;
    gboolean           empty;
    gsize              start;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    template = self->template != NULL ? self->template : lrg_asset_request_get_default_template (self->kind);
    out = g_string_new (NULL);
    bracket = FALSE;
    empty = FALSE;
    start = 0;
    for (p = template; *p != '\0'; p++)
    {
        if (*p == '$' && p[1] == '{')
        {
            const gchar      *end = strchr (p, '}');
            g_autofree gchar *name = end != NULL ? g_strndup (p + 2, (gsize) (end - p - 2)) : NULL;
            g_autofree gchar *value = NULL;
            gboolean          known = FALSE;

            if (name != NULL)
                value = lookup_variable (self, name, &known);
            if (!known)
            {
                g_set_error (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST,
                             "the prompt template has no variable \"%s\"", name != NULL ? name : p);
                return NULL;
            }
            if (value == NULL || *value == '\0')
                empty = TRUE;
            else
                g_string_append (out, value);
            p = end;
        }
        else if (*p == '$' && (p[1] == '$' || p[1] == '[' || p[1] == ']'))
        {
            g_string_append_c (out, *++p);
        }
        else if (*p == '[' && !bracket)
        {
            bracket = TRUE;
            empty = FALSE;
            start = out->len;
        }
        else if (*p == ']' && bracket)
        {
            if (empty)
                g_string_truncate (out, start);
            bracket = FALSE;
        }
        else
        {
            g_string_append_c (out, *p);
        }
    }
    /* a picture alone: no separators for a prompt that is not there */
    if (self->prompt == NULL)
        g_string_erase (out, 0, (gssize) strspn (out->str, " ,.;:"));
    if (bracket)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST,
                             "the prompt template has a [ without its ]");
        return NULL;
    }
    return g_string_free (g_steal_pointer (&out), FALSE);
}

static gboolean
is_text (const gchar *text)
{
    return text == NULL || g_utf8_validate (text, -1, NULL);
}

gboolean
lrg_asset_request_validate (LrgAssetRequest  *self,
                            GError          **error)
{
    g_autofree gchar *prompt = NULL;
    GHashTableIter    iter;
    gpointer          key;
    gpointer          value;
    gboolean          valid = TRUE;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    if (self->prompt == NULL && self->references->len == 0)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST,
                             "the request has neither a prompt nor a reference image");
        return FALSE;
    }
    if (!is_text (self->prompt) || !is_text (self->negative_prompt) || !is_text (self->style) ||
        !is_text (self->template) || !is_text (self->model) || !is_text (self->licence))
        valid = FALSE;
    g_hash_table_iter_init (&iter, self->parameters);
    while (valid && g_hash_table_iter_next (&iter, &key, &value))
        valid = is_text (key) && is_text (value);
    if (!valid)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR,
                             LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST,
                             "the request has a text that is not UTF-8");
        return FALSE;
    }
    prompt = lrg_asset_request_build_prompt (self, error);
    return prompt != NULL;
}

/* ==========================================================================
 * Fields
 * ========================================================================== */

LrgAssetKind
lrg_asset_request_get_kind (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), LRG_ASSET_KIND_SPRITE);
    return self->kind;
}

const gchar *
lrg_asset_request_get_prompt (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->prompt;
}

const gchar *
lrg_asset_request_get_negative_prompt (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->negative_prompt;
}

const gchar *
lrg_asset_request_get_style (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->style;
}

const gchar *
lrg_asset_request_get_model (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->model;
}

gint64
lrg_asset_request_get_seed (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), -1);
    return self->seed;
}

void
lrg_asset_request_get_size (LrgAssetRequest *self,
                            guint           *width,
                            guint           *height)
{
    g_return_if_fail (LRG_IS_ASSET_REQUEST (self));

    if (width != NULL)
        *width = self->width;
    if (height != NULL)
        *height = self->height;
}

void
lrg_asset_request_get_source_size (LrgAssetRequest *self,
                                   guint           *width,
                                   guint           *height)
{
    g_return_if_fail (LRG_IS_ASSET_REQUEST (self));

    if (width != NULL)
        *width = self->source_width;
    if (height != NULL)
        *height = self->source_height;
}

const gchar *
lrg_asset_request_get_licence (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->licence;
}

LrgAssetCleanup *
lrg_asset_request_get_cleanup (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    return self->cleanup;
}

void
lrg_asset_request_set_cleanup (LrgAssetRequest *self,
                               LrgAssetCleanup *cleanup)
{
    g_return_if_fail (LRG_IS_ASSET_REQUEST (self));
    g_return_if_fail (cleanup == NULL || LRG_IS_ASSET_CLEANUP (cleanup));

    if (g_set_object (&self->cleanup, cleanup))
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CLEANUP]);
}

gboolean
lrg_asset_request_add_reference (LrgAssetRequest  *self,
                                 GBytes           *data,
                                 const gchar      *role,
                                 const gchar      *name,
                                 GError          **error)
{
    g_autoptr(GrlImage) image = NULL;
    g_autofree gchar   *base = NULL;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), FALSE);
    g_return_val_if_fail (data != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    image = lrg_asset_validate_image (data, NULL, error);
    if (image == NULL)
    {
        g_prefix_error_literal (error, "reference image: ");
        return FALSE;
    }
    if (name != NULL && *name != '\0')
        base = g_path_get_basename (name);
    add_reference (self, data, lrg_asset_sniff_type (data), role, base);
    return TRUE;
}

gboolean
lrg_asset_request_add_reference_file (LrgAssetRequest  *self,
                                      const gchar      *path,
                                      const gchar      *role,
                                      GError          **error)
{
    g_autoptr(GBytes) data = NULL;
    g_autoptr(GError) local = NULL;
    gchar            *contents;
    gsize             length;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), FALSE);
    g_return_val_if_fail (path != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    if (!g_file_get_contents (path, &contents, &length, &local))
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO,
                     "reference image: %s", local->message);
        return FALSE;
    }
    data = g_bytes_new_take (contents, length);
    return lrg_asset_request_add_reference (self, data, role, path, error);
}

guint
lrg_asset_request_get_n_references (LrgAssetRequest *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), 0);
    return self->references->len;
}

GBytes *
lrg_asset_request_get_reference (LrgAssetRequest  *self,
                                 guint             index,
                                 const gchar     **mime_type,
                                 const gchar     **role,
                                 const gchar     **name)
{
    const Reference *reference = NULL;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);

    if (index < self->references->len)
        reference = g_ptr_array_index (self->references, index);
    if (mime_type != NULL)
        *mime_type = reference != NULL ? reference->mime_type : NULL;
    if (role != NULL)
        *role = reference != NULL ? reference->role : NULL;
    if (name != NULL)
        *name = reference != NULL ? reference->name : NULL;
    return reference != NULL ? reference->data : NULL;
}

void
lrg_asset_request_set_parameter (LrgAssetRequest *self,
                                 const gchar     *name,
                                 const gchar     *value)
{
    g_return_if_fail (LRG_IS_ASSET_REQUEST (self));
    g_return_if_fail (name != NULL && *name != '\0');

    if (value != NULL)
        g_hash_table_insert (self->parameters, g_strdup (name), g_strdup (value));
    else
        g_hash_table_remove (self->parameters, name);
}

const gchar *
lrg_asset_request_get_parameter (LrgAssetRequest *self,
                                 const gchar     *name)
{
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);
    g_return_val_if_fail (name != NULL, NULL);
    return g_hash_table_lookup (self->parameters, name);
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
    return strcmp (*(const gchar * const *) a, *(const gchar * const *) b);
}

gchar **
lrg_asset_request_list_parameters (LrgAssetRequest *self)
{
    GPtrArray     *names;
    GHashTableIter iter;
    gpointer       key;

    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (self), NULL);

    names = g_ptr_array_new ();
    g_hash_table_iter_init (&iter, self->parameters);
    while (g_hash_table_iter_next (&iter, &key, NULL))
        g_ptr_array_add (names, g_strdup (key));
    g_ptr_array_sort (names, compare_names);
    g_ptr_array_add (names, NULL);
    return (gchar **) g_ptr_array_free (names, FALSE);
}
