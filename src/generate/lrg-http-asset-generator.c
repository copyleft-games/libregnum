/* lrg-http-asset-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The description is read and checked once; after that the object never
 * changes, so generations read it from their worker threads without a
 * lock. A generation is one blocking function: submit, poll, download.
 *
 * The API key is read when a request is about to be sent, goes into one
 * header, only to the endpoint's own origin, and is cut out of every text
 * the server sends that could reach a log, an error or a record.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include <yaml-glib.h>

#include "lrg-http-asset-generator.h"
#include "lrg-asset-generation-private.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_GENERATE
#include "../lrg-log.h"

#define DEFAULT_TIMEOUT       (60)
#define DEFAULT_DEADLINE      (900)
#define DEFAULT_POLL_INTERVAL (2.0)
#define MIN_POLL_INTERVAL     (0.05)
/* failed polls in a row before giving up */
#define MAX_POLL_FAILURES     (5)
/* an answer that only holds text */
#define MAX_JSON_BYTES        (4 * 1024 * 1024)
#define MAX_KEY_FILE          (16 * 1024)
/* of a server's error message, characters */
#define MAX_REMOTE_MESSAGE    (300)

typedef enum
{
    RESULT_BODY,       /* the answer to submit is the file */
    RESULT_BASE64,     /* the file is in the JSON */
    RESULT_URL,        /* the JSON has its address */
    RESULT_PATH        /* it is at an address made from the job's id */
} ResultFrom;

struct _LrgHttpAssetGenerator
{
    GObject         parent_instance;

    gchar          *name;
    guint           kinds;               /* 1 << LrgAssetKind */
    gchar          *endpoint;            /* without a "/" at the end */
    GUri           *endpoint_uri;
    gchar          *model;
    gchar          *licence;

    gchar          *key_env;
    gchar          *key_file;
    gchar          *key_header;
    gchar          *key_prefix;
    GPtrArray      *headers;             /* name, value, ... */
    gchar         **download_hosts;

    guint           timeout;
    guint           deadline;
    gdouble         poll_interval;
    LrgAssetLimits *limits;

    gchar          *error_path;
    gchar          *submit_method;
    gchar          *submit_path;
    JsonNode       *submit_body;         /* or NULL */
    gchar          *submit_id;           /* or NULL */
    gchar          *poll_path;           /* NULL: the answer to submit has the result */
    gchar          *poll_status;
    gchar         **poll_done;
    gchar         **poll_failed;
    gchar          *poll_progress;
    gdouble         poll_scale;
    gchar          *cancel_method;
    gchar          *cancel_path;         /* or NULL */
    ResultFrom      result_from;
    gchar          *result_value;
    gchar          *result_model;
    gchar          *result_seed;
};

/* one generation, on its worker thread */
typedef struct
{
    LrgHttpAssetGenerator *self;
    LrgAssetRequest       *request;
    LrgAssetProgress      *progress;     /* or NULL */
    GCancellable          *cancellable;  /* or NULL */
    gint64                 deadline;
    gchar                 *key;          /* or NULL */
    gchar                 *prompt;
    gchar                 *id;           /* once submitted */
    gint64                 seed;
} Job;

static void lrg_http_asset_generator_iface_init (LrgAssetGeneratorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHttpAssetGenerator, lrg_http_asset_generator, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ASSET_GENERATOR,
                                                      lrg_http_asset_generator_iface_init))

static void
lrg_http_asset_generator_finalize (GObject *object)
{
    LrgHttpAssetGenerator *self = LRG_HTTP_ASSET_GENERATOR (object);

    g_free (self->name);
    g_free (self->endpoint);
    g_clear_pointer (&self->endpoint_uri, g_uri_unref);
    g_free (self->model);
    g_free (self->licence);
    g_free (self->key_env);
    g_free (self->key_file);
    g_free (self->key_header);
    g_free (self->key_prefix);
    g_ptr_array_unref (self->headers);
    g_strfreev (self->download_hosts);
    lrg_asset_limits_free (self->limits);
    g_free (self->error_path);
    g_free (self->submit_method);
    g_free (self->submit_path);
    g_clear_pointer (&self->submit_body, json_node_unref);
    g_free (self->submit_id);
    g_free (self->poll_path);
    g_free (self->poll_status);
    g_strfreev (self->poll_done);
    g_strfreev (self->poll_failed);
    g_free (self->poll_progress);
    g_free (self->cancel_method);
    g_free (self->cancel_path);
    g_free (self->result_value);
    g_free (self->result_model);
    g_free (self->result_seed);

    G_OBJECT_CLASS (lrg_http_asset_generator_parent_class)->finalize (object);
}

static void
lrg_http_asset_generator_class_init (LrgHttpAssetGeneratorClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_http_asset_generator_finalize;
}

static void
lrg_http_asset_generator_init (LrgHttpAssetGenerator *self)
{
    self->headers = g_ptr_array_new_with_free_func (g_free);
    self->limits = lrg_asset_limits_new ();
    self->timeout = DEFAULT_TIMEOUT;
    self->deadline = DEFAULT_DEADLINE;
    self->poll_interval = DEFAULT_POLL_INTERVAL;
    self->poll_scale = 1.0;
}

gboolean
lrg_http_asset_generator_is_built_in (void)
{
#ifdef LRG_WITHOUT_SOUP
    return FALSE;
#else
    return TRUE;
#endif
}

const gchar *
lrg_http_asset_generator_get_endpoint (LrgHttpAssetGenerator *self)
{
    g_return_val_if_fail (LRG_IS_HTTP_ASSET_GENERATOR (self), NULL);
    return self->endpoint;
}

/* ==========================================================================
 * Variables
 * ========================================================================== */

/* "reference.N.FIELD": N and FIELD */
static gboolean
parse_reference_name (const gchar  *name,
                      guint        *index,
                      const gchar **field)
{
    static const gchar * const fields[] = { "base64", "data_uri", "mime", "role", "name", NULL };
    gchar *end;
    guint64 value;

    if (!g_str_has_prefix (name, "reference.") || !g_ascii_isdigit (name[10]))
        return FALSE;
    value = g_ascii_strtoull (name + 10, &end, 10);
    if (value > 255 || *end != '.' || !g_strv_contains (fields, end + 1))
        return FALSE;
    *index = (guint) value;
    *field = end + 1;
    return TRUE;
}

static gboolean
variable_exists (const gchar *name,
                 gboolean     with_id)
{
    static const gchar * const names[] = {
        "prompt", "user_prompt", "negative_prompt", "style", "model", "kind", "seed", "width", "height",
        "source_width", "source_height", "references.base64", "references.data_uri", NULL
    };
    const gchar *field;
    guint        index;

    return g_strv_contains (names, name) || (with_id && strcmp (name, "id") == 0) ||
           (g_str_has_prefix (name, "param.") && name[6] != '\0') ||
           parse_reference_name (name, &index, &field);
}

static JsonNode *
string_node (const gchar *text)
{
    return text != NULL && *text != '\0' ? json_node_init_string (json_node_alloc (), text) : NULL;
}

static JsonNode *
int_node (gint64 value)
{
    return json_node_init_int (json_node_alloc (), value);
}

static gchar *
reference_base64 (GBytes      *file,
                  const gchar *mime_type,
                  gboolean     data_uri)
{
    g_autofree gchar *text = NULL;
    gconstpointer     data;
    gsize             size;

    data = g_bytes_get_data (file, &size);
    text = g_base64_encode (data, size);
    if (data_uri)
        return g_strdup_printf ("data:%s;base64,%s", mime_type, text);
    return g_steal_pointer (&text);
}

/* a number as JSON writes one: "007" and "0x10" are texts */
static gboolean
is_number (const gchar *text)
{
    const gchar *digits = *text == '-' ? text + 1 : text;

    if (strspn (text, "0123456789+-.eE") != strlen (text) || !g_ascii_isdigit (*digits))
        return FALSE;
    return *digits != '0' || !g_ascii_isdigit (digits[1]);
}

/* A variable as JSON: a number where it is one.  NULL: it has no value. */
static JsonNode *
variable_node (Job         *job,
               const gchar *name)
{
    LrgAssetRequest *request = job->request;
    const gchar     *field;
    guint            index;
    guint            width;
    guint            height;

    if (strcmp (name, "prompt") == 0)
        return string_node (job->prompt);
    if (strcmp (name, "user_prompt") == 0)
        return string_node (lrg_asset_request_get_prompt (request));
    if (strcmp (name, "negative_prompt") == 0)
        return string_node (lrg_asset_request_get_negative_prompt (request));
    if (strcmp (name, "style") == 0)
        return string_node (lrg_asset_request_get_style (request));
    if (strcmp (name, "id") == 0)
        return string_node (job->id);
    if (strcmp (name, "model") == 0)
        return string_node (lrg_asset_request_get_model (request) != NULL
                            ? lrg_asset_request_get_model (request) : job->self->model);
    if (strcmp (name, "kind") == 0)
    {
        g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);

        return string_node (g_enum_get_value (klass, lrg_asset_request_get_kind (request))->value_nick);
    }
    if (strcmp (name, "seed") == 0)
    {
        /* chosen here, so that it can be recorded */
        if (job->seed < 0)
            job->seed = g_random_int_range (0, G_MAXINT32);
        return int_node (job->seed);
    }
    if (strcmp (name, "width") == 0 || strcmp (name, "height") == 0)
    {
        lrg_asset_request_get_size (request, &width, &height);
        if (*name == 'h')
            width = height;
        return width != 0 ? int_node (width) : NULL;
    }
    if (strcmp (name, "source_width") == 0 || strcmp (name, "source_height") == 0)
    {
        lrg_asset_request_get_source_size (request, &width, &height);
        return int_node (name[7] == 'h' ? height : width);
    }
    if (g_str_has_prefix (name, "param."))
    {
        const gchar *value = lrg_asset_request_get_parameter (request, name + 6);
        gchar       *end;
        gdouble      number;
        gint64       integer;

        if (value == NULL)
            return NULL;
        if (strcmp (value, "true") == 0 || strcmp (value, "false") == 0)
            return json_node_init_boolean (json_node_alloc (), *value == 't');
        if (!is_number (value))
            return string_node (value);
        if (g_ascii_string_to_signed (value, 10, G_MININT64, G_MAXINT64, &integer, NULL))
            return int_node (integer);
        number = g_ascii_strtod (value, &end);
        if (*end == '\0' && isfinite (number))
            return json_node_init_double (json_node_alloc (), number);
        return string_node (value);
    }
    if (g_str_has_prefix (name, "references."))
    {
        JsonArray *array = json_array_new ();
        JsonNode  *node;

        for (index = 0; index < lrg_asset_request_get_n_references (request); index++)
        {
            const gchar      *mime_type;
            GBytes           *file = lrg_asset_request_get_reference (request, index, &mime_type, NULL, NULL);
            g_autofree gchar *text = reference_base64 (file, mime_type, strcmp (name + 11, "data_uri") == 0);

            json_array_add_string_element (array, text);
        }
        node = json_node_alloc ();
        json_node_init_array (node, array);
        json_array_unref (array);
        return node;
    }
    if (parse_reference_name (name, &index, &field))
    {
        g_autofree gchar *text = NULL;
        const gchar      *mime_type;
        const gchar      *role;
        const gchar      *label;
        GBytes           *file = lrg_asset_request_get_reference (request, index, &mime_type, &role, &label);

        if (file == NULL)
            return NULL;
        if (strcmp (field, "mime") == 0)
            return string_node (mime_type);
        if (strcmp (field, "role") == 0)
            return string_node (role);
        if (strcmp (field, "name") == 0)
            return string_node (label);
        text = reference_base64 (file, mime_type, strcmp (field, "data_uri") == 0);
        return string_node (text);
    }
    return NULL;
}

/* a scalar as text; NULL for null, objects and arrays */
static gchar *
node_text (JsonNode *node)
{
    gchar number[G_ASCII_DTOSTR_BUF_SIZE];

    if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
        return NULL;
    if (json_node_get_value_type (node) == G_TYPE_STRING)
        return json_node_dup_string (node);
    if (json_node_get_value_type (node) == G_TYPE_BOOLEAN)
        return g_strdup (json_node_get_boolean (node) ? "true" : "false");
    if (json_node_get_value_type (node) == G_TYPE_INT64)
        return g_strdup_printf ("%" G_GINT64_FORMAT, json_node_get_int (node));
    /* not printf: some languages write a decimal comma */
    return g_strdup (g_ascii_dtostr (number, sizeof (number), json_node_get_double (node)));
}

/* the name when @text is one variable and nothing else */
static gchar *
whole_variable (const gchar *text)
{
    const gchar *end;

    if (!g_str_has_prefix (text, "${"))
        return NULL;
    end = strchr (text, '}');
    return end != NULL && end[1] == '\0' ? g_strndup (text + 2, (gsize) (end - text - 2)) : NULL;
}

/* Replaces the variables in @text.  With @url their values are escaped and
 * must exist; else a variable without a value is left out. */
static gchar *
expand_text (Job          *job,
             const gchar  *text,
             gboolean      url,
             GError      **error)
{
    g_autoptr(GString) out = g_string_new (NULL);
    const gchar       *p;

    for (p = text; *p != '\0'; p++)
    {
        if (*p == '$' && p[1] == '$')
        {
            g_string_append_c (out, *++p);
        }
        else if (*p == '$' && p[1] == '{')
        {
            const gchar        *end = strchr (p, '}');       /* checked when loading */
            g_autofree gchar   *name = g_strndup (p + 2, (gsize) (end - p - 2));
            g_autoptr(JsonNode) node = variable_node (job, name);
            g_autofree gchar   *value = node_text (node);

            /* escaping leaves dots alone, and ".." would climb */
            if (url && (value == NULL || *value == '\0' || strcmp (value, ".") == 0 || strcmp (value, "..") == 0))
            {
                g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                             "no usable value for \"%s\" in the address %s", name, text);
                return NULL;
            }
            if (url)
                g_string_append_uri_escaped (out, value, NULL, FALSE);
            else if (value != NULL)
                g_string_append (out, value);
            p = end;
        }
        else
        {
            g_string_append_c (out, *p);
        }
    }
    return g_string_free (g_steal_pointer (&out), FALSE);
}

/* the body with its variables replaced; NULL: this value is to be left out */
static JsonNode *
expand_node (Job      *job,
             JsonNode *node)
{
    JsonNode *result;

    if (JSON_NODE_HOLDS_OBJECT (node))
    {
        JsonObject *object = json_object_new ();
        GList      *members = json_object_get_members (json_node_get_object (node));
        GList      *l;

        for (l = members; l != NULL; l = l->next)
        {
            JsonNode *value = expand_node (job, json_object_get_member (json_node_get_object (node), l->data));

            if (value != NULL)
                json_object_set_member (object, l->data, value);
        }
        g_list_free (members);
        result = json_node_init_object (json_node_alloc (), object);
        json_object_unref (object);
        return result;
    }
    if (JSON_NODE_HOLDS_ARRAY (node))
    {
        JsonArray *array = json_array_new ();
        guint      i;

        for (i = 0; i < json_array_get_length (json_node_get_array (node)); i++)
        {
            JsonNode *value = expand_node (job, json_array_get_element (json_node_get_array (node), i));

            if (value != NULL)
                json_array_add_element (array, value);
        }
        result = json_node_init_array (json_node_alloc (), array);
        json_array_unref (array);
        return result;
    }
    if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
    {
        g_autofree gchar *name = whole_variable (json_node_get_string (node));
        g_autofree gchar *text = NULL;

        if (name != NULL)
            return variable_node (job, name);
        text = expand_text (job, json_node_get_string (node), FALSE, NULL);
        return json_node_init_string (json_node_alloc (), text);
    }
    return json_node_copy (node);
}

/* The value at a path like "output.images.0.data"; @job, when given,
 * replaces variables in its parts (a history keyed by the job's id). */
static JsonNode *
find_node (Job         *job,
           JsonNode    *root,
           const gchar *path)
{
    g_auto(GStrv) parts = NULL;
    JsonNode     *node = root;
    guint         i;

    if (path == NULL)
        return NULL;
    /* a variable's own dots (${reference.0.name}) make no sense here:
     * check_text() allows only ${id} */
    parts = g_strsplit (path, ".", -1);
    for (i = 0; parts[i] != NULL && node != NULL; i++)
    {
        g_autofree gchar *part = expand_text (job, parts[i], FALSE, NULL);
        guint64           index;

        if (JSON_NODE_HOLDS_OBJECT (node))
            node = json_object_get_member (json_node_get_object (node), part);
        else if (JSON_NODE_HOLDS_ARRAY (node) &&
                 g_ascii_string_to_unsigned (part, 10, 0, G_MAXUINT32, &index, NULL) &&
                 index < json_array_get_length (json_node_get_array (node)))
            node = json_array_get_element (json_node_get_array (node), (guint) index);
        else
            node = NULL;
    }
    return node;
}

/* ==========================================================================
 * The description
 * ========================================================================== */

static gboolean
config_error (GError      **error,
              const gchar  *format,
              ...) G_GNUC_PRINTF (2, 3);

static gboolean
config_error (GError      **error,
              const gchar  *format,
              ...)
{
    g_autofree gchar *message = NULL;
    va_list           args;

    va_start (args, format);
    message = g_strdup_vprintf (format, args);
    va_end (args);
    g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_CONFIG, message);
    return FALSE;
}

/* only keys that mean something: a misspelt limit must not be ignored */
static gboolean
check_keys (YamlMapping          *mapping,
            const gchar          *where,
            const gchar * const  *allowed,
            GError              **error)
{
    guint i;

    for (i = 0; i < yaml_mapping_get_size (mapping); i++)
    {
        const gchar *key = yaml_mapping_get_key (mapping, i);

        if (!g_strv_contains (allowed, key))
            return config_error (error, "unknown key \"%s\" in %s", key, where);
    }
    return TRUE;
}

/* a section, NULL when it is missing */
static gboolean
get_section (YamlMapping           *root,
             const gchar           *name,
             const gchar * const   *allowed,
             YamlMapping          **section,
             GError               **error)
{
    YamlNode *node = yaml_mapping_get_member (root, name);

    *section = NULL;
    if (node == NULL)
        return TRUE;
    if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
        return config_error (error, "\"%s\" must be a mapping", name);
    *section = yaml_node_get_mapping (node);
    return check_keys (*section, name, allowed, error);
}

static gboolean
get_text (YamlMapping  *mapping,
          const gchar  *name,
          gchar       **value,
          GError      **error)
{
    YamlNode *node = mapping != NULL ? yaml_mapping_get_member (mapping, name) : NULL;

    if (node == NULL)
        return TRUE;
    if (yaml_node_get_node_type (node) != YAML_NODE_SCALAR || yaml_node_get_scalar (node) == NULL)
        return config_error (error, "\"%s\" must be text", name);
    g_free (*value);
    *value = g_strdup (yaml_node_get_scalar (node));
    return TRUE;
}

static gboolean
get_number (YamlMapping  *mapping,
            const gchar  *name,
            gdouble       min,
            gdouble       max,
            gdouble      *value,
            GError      **error)
{
    g_autofree gchar *text = NULL;
    gchar            *end;
    gdouble           number;

    if (!get_text (mapping, name, &text, error))
        return FALSE;
    if (text == NULL)
        return TRUE;
    number = g_ascii_strtod (text, &end);
    if (end == text || *end != '\0' || !(number >= min && number <= max))
        return config_error (error, "\"%s\" must be a number from %g to %g", name, min, max);
    *value = number;
    return TRUE;
}

/* a list of texts, or one text */
static gboolean
get_list (YamlMapping   *mapping,
          const gchar   *name,
          gchar       ***value,
          GError       **error)
{
    YamlNode            *node = mapping != NULL ? yaml_mapping_get_member (mapping, name) : NULL;
    g_autoptr(GPtrArray) list = NULL;
    guint                i;

    if (node == NULL)
        return TRUE;
    list = g_ptr_array_new_with_free_func (g_free);
    if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
    {
        g_ptr_array_add (list, g_strdup (yaml_node_get_scalar (node)));
    }
    else if (yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE)
    {
        YamlSequence *sequence = yaml_node_get_sequence (node);

        for (i = 0; i < yaml_sequence_get_length (sequence); i++)
        {
            YamlNode *element = yaml_sequence_get_element (sequence, i);

            if (yaml_node_get_node_type (element) != YAML_NODE_SCALAR)
                return config_error (error, "\"%s\" must be a list of texts", name);
            g_ptr_array_add (list, g_strdup (yaml_node_get_scalar (element)));
        }
    }
    else
        return config_error (error, "\"%s\" must be a list of texts", name);
    g_ptr_array_add (list, NULL);
    g_strfreev (*value);
    g_ptr_array_set_free_func (list, NULL);
    *value = (gchar **) g_ptr_array_free (g_steal_pointer (&list), FALSE);
    return TRUE;
}

/* every ${...} is closed and known; @only_id: nothing but ${id} */
static gboolean
check_text (const gchar  *text,
            const gchar  *where,
            gboolean      with_id,
            gboolean      only_id,
            GError      **error)
{
    const gchar *p;

    for (p = text; text != NULL && (p = strchr (p, '$')) != NULL; p++)
    {
        const gchar      *end;
        g_autofree gchar *name = NULL;

        if (p[1] == '$')
        {
            p++;
            continue;
        }
        if (p[1] != '{')
            continue;
        end = strchr (p, '}');
        if (end == NULL)
            return config_error (error, "\"%s\" has a ${ without its }", where);
        name = g_strndup (p + 2, (gsize) (end - p - 2));
        if (only_id ? strcmp (name, "id") != 0 : !variable_exists (name, with_id))
            return config_error (error, "\"%s\" uses the unknown variable \"%s\"", where, name);
        p = end;
    }
    return TRUE;
}

static gboolean
check_body (JsonNode  *node,
            GError   **error)
{
    guint i;

    if (JSON_NODE_HOLDS_OBJECT (node))
    {
        g_autoptr(GList) members = json_object_get_members (json_node_get_object (node));
        GList           *l;

        for (l = members; l != NULL; l = l->next)
            if (!check_body (json_object_get_member (json_node_get_object (node), l->data), error))
                return FALSE;
    }
    else if (JSON_NODE_HOLDS_ARRAY (node))
    {
        for (i = 0; i < json_array_get_length (json_node_get_array (node)); i++)
            if (!check_body (json_array_get_element (json_node_get_array (node), i), error))
                return FALSE;
    }
    else if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
        return check_text (json_node_get_string (node), "submit.body", FALSE, FALSE, error);
    return TRUE;
}

/* an address below the endpoint */
static gboolean
check_path (const gchar  *path,
            const gchar  *where,
            gboolean      with_id,
            GError      **error)
{
    if (path == NULL)
        return config_error (error, "\"%s\" is missing", where);
    if (path[0] != '/' || path[1] == '/')
        return config_error (error, "\"%s\" must start with a single \"/\"", where);
    if (strstr (path, "/../") != NULL || g_str_has_suffix (path, "/.."))
        return config_error (error, "\"%s\" must not climb with \"..\"", where);
    return check_text (path, where, with_id, FALSE, error);
}

static gboolean
check_header (const gchar  *name,
              const gchar  *value,
              GError      **error)
{
    const gchar *p;

    for (p = name; *p != '\0'; p++)
        if (!g_ascii_isalnum (*p) && *p != '-' && *p != '_')
            return config_error (error, "\"%s\" is no name for a header", name);
    if (*name == '\0')
        return config_error (error, "a header has no name");
    for (p = value; *p != '\0'; p++)
        if (g_ascii_iscntrl (*p))
            return config_error (error, "the header \"%s\" has a control character", name);
    return TRUE;
}

/* A header that usually carries a secret: those belong under "auth", which
 * reads them from elsewhere. */
static gboolean
is_secret_header (const gchar *name)
{
    static const gchar * const words[] = { "auth", "key", "token", "secret", "cookie", "password" };
    g_autofree gchar *lower = g_ascii_strdown (name, -1);
    guint             i;

    for (i = 0; i < G_N_ELEMENTS (words); i++)
        if (strstr (lower, words[i]) != NULL)
            return TRUE;
    return FALSE;
}

static gboolean
read_service (LrgHttpAssetGenerator  *self,
              YamlMapping            *root,
              GError                **error)
{
    g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);
    g_auto(GStrv)         kinds = NULL;
    g_autoptr(GError)     local = NULL;
    gsize                 length;
    guint                 i;

    if (!get_text (root, "name", &self->name, error) || !get_text (root, "endpoint", &self->endpoint, error) ||
        !get_text (root, "model", &self->model, error) || !get_text (root, "licence", &self->licence, error) ||
        !get_text (root, "error", &self->error_path, error) || !get_list (root, "kinds", &kinds, error) ||
        !get_list (root, "download-hosts", &self->download_hosts, error))
        return FALSE;
    if (self->name == NULL || *self->name == '\0')
        return config_error (error, "\"name\" is missing");
    if (self->endpoint == NULL)
        return config_error (error, "\"endpoint\" is missing");
    if (kinds == NULL || kinds[0] == NULL)
        return config_error (error, "\"kinds\" is missing: what the service makes");
    for (i = 0; kinds[i] != NULL; i++)
    {
        const GEnumValue *kind = g_enum_get_value_by_nick (klass, kinds[i]);

        if (kind == NULL)
            return config_error (error, "unknown kind \"%s\" (sprite, tile, texture, concept, model)", kinds[i]);
        self->kinds |= 1u << kind->value;
    }
    for (i = 0; self->download_hosts != NULL && self->download_hosts[i] != NULL; i++)
        if (*self->download_hosts[i] == '\0' || strpbrk (self->download_hosts[i], "/*:@") != NULL)
            return config_error (error, "\"%s\" in \"download-hosts\" is not the name of a host",
                                 self->download_hosts[i]);

    length = strlen (self->endpoint);
    while (length > 0 && self->endpoint[length - 1] == '/')
        self->endpoint[--length] = '\0';
    self->endpoint_uri = _lrg_asset_http_parse_url (self->endpoint, &local);
    if (self->endpoint_uri == NULL)
        return config_error (error, "\"endpoint\": %s", local->message);
    if (g_uri_get_query (self->endpoint_uri) != NULL || g_uri_get_fragment (self->endpoint_uri) != NULL)
        return config_error (error, "\"endpoint\" may not have a query or a fragment");
    return check_text (self->error_path, "error", TRUE, TRUE, error);
}

static gboolean
read_auth (LrgHttpAssetGenerator  *self,
           YamlMapping            *root,
           const gchar            *base_dir,
           GError                **error)
{
    static const gchar * const auth_keys[] = { "env", "file", "header", "prefix", "allow-http", NULL };
    YamlMapping *auth;
    YamlNode    *node;
    guint        i;

    node = yaml_mapping_get_member (root, "auth");
    if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING &&
        (yaml_mapping_has_member (yaml_node_get_mapping (node), "key") ||
         yaml_mapping_has_member (yaml_node_get_mapping (node), "token")))
        return config_error (error, "a key does not belong into this file: "
                                    "name an environment variable (env) or a file (file) that holds it");
    if (!get_section (root, "auth", auth_keys, &auth, error))
        return FALSE;
    if (auth != NULL)
    {
        g_autofree gchar *allow_http = NULL;

        self->key_header = g_strdup ("Authorization");
        if (!get_text (auth, "env", &self->key_env, error) || !get_text (auth, "file", &self->key_file, error) ||
            !get_text (auth, "header", &self->key_header, error) ||
            !get_text (auth, "prefix", &self->key_prefix, error))
            return FALSE;
        if ((self->key_env != NULL) == (self->key_file != NULL))
            return config_error (error, "\"auth\" needs either \"env\" or \"file\"");
        if (self->key_prefix == NULL)
            self->key_prefix = g_strdup (g_ascii_strcasecmp (self->key_header, "Authorization") == 0 ? "Bearer " : "");
        if (!check_header (self->key_header, self->key_prefix, error))
            return FALSE;
        if (self->key_file != NULL)
        {
            gchar *path = NULL;

            if (g_str_has_prefix (self->key_file, "~/"))
                path = g_build_filename (g_get_home_dir (), self->key_file + 2, NULL);
            else if (!g_path_is_absolute (self->key_file) && base_dir != NULL)
                path = g_build_filename (base_dir, self->key_file, NULL);
            if (path != NULL)
            {
                g_free (self->key_file);
                self->key_file = path;
            }
        }
        if (!get_text (auth, "allow-http", &allow_http, error))
            return FALSE;
        if (allow_http != NULL && strcmp (allow_http, "true") != 0 && strcmp (allow_http, "false") != 0)
            return config_error (error, "\"auth.allow-http\" is true or false, not \"%s\"", allow_http);
        if (g_strcmp0 (g_uri_get_scheme (self->endpoint_uri), "http") == 0 &&
            !_lrg_asset_http_is_loopback (self->endpoint_uri) && g_strcmp0 (allow_http, "true") != 0)
            return config_error (error, "the key would be sent unencrypted to %s: use https, or \"allow-http: true\" "
                                 "under \"auth\" in a network you trust", g_uri_get_host (self->endpoint_uri));
    }

    node = yaml_mapping_get_member (root, "headers");
    if (node != NULL && yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
        return config_error (error, "\"headers\" must be a mapping");
    for (i = 0; node != NULL && i < yaml_mapping_get_size (yaml_node_get_mapping (node)); i++)
    {
        YamlMapping *headers = yaml_node_get_mapping (node);
        const gchar *name = yaml_mapping_get_key (headers, i);
        gchar       *value = NULL;

        if (is_secret_header (name))
            return config_error (error, "the header \"%s\" looks like a secret: use \"auth\"", name);
        if (!get_text (headers, name, &value, error))
            return FALSE;
        g_ptr_array_add (self->headers, g_strdup (name));
        g_ptr_array_add (self->headers, value);
        if (!check_header (name, value, error))
            return FALSE;
    }
    return TRUE;
}

static gboolean
read_limits (LrgHttpAssetGenerator  *self,
             YamlMapping            *root,
             GError                **error)
{
    static const gchar * const limit_keys[] = {
        "timeout", "deadline", "poll-interval", "max-bytes", "max-dimension", "max-vertices",
        "max-triangles", "max-images", NULL
    };
    YamlMapping *limits;
    gdouble      timeout = self->timeout;
    gdouble      deadline = self->deadline;
    gdouble      bytes = (gdouble) self->limits->max_bytes;
    gdouble      dimension = self->limits->max_dimension;
    gdouble      vertices = self->limits->max_vertices;
    gdouble      triangles = self->limits->max_triangles;
    gdouble      images = self->limits->max_images;

    if (!get_section (root, "limits", limit_keys, &limits, error) ||
        !get_number (limits, "timeout", 1, 3600, &timeout, error) ||
        !get_number (limits, "deadline", 1, 86400, &deadline, error) ||
        !get_number (limits, "poll-interval", MIN_POLL_INTERVAL, 600, &self->poll_interval, error) ||
        !get_number (limits, "max-bytes", 1, 1073741824, &bytes, error) ||
        !get_number (limits, "max-dimension", 1, 16384, &dimension, error) ||
        !get_number (limits, "max-vertices", 3, 100000000, &vertices, error) ||
        !get_number (limits, "max-triangles", 1, 100000000, &triangles, error) ||
        !get_number (limits, "max-images", 0, 1024, &images, error))
        return FALSE;
    self->timeout = (guint) timeout;
    self->deadline = (guint) deadline;
    self->limits->max_bytes = (guint64) bytes;
    self->limits->max_dimension = (guint) dimension;
    self->limits->max_vertices = (guint) vertices;
    self->limits->max_triangles = (guint) triangles;
    self->limits->max_images = (guint) images;
    return TRUE;
}

static gboolean
read_requests (LrgHttpAssetGenerator  *self,
               YamlMapping            *root,
               GError                **error)
{
    static const gchar * const submit_keys[] = { "method", "path", "body", "id", NULL };
    static const gchar * const poll_keys[] = { "path", "status", "done", "failed", "progress", "progress-scale", NULL };
    static const gchar * const cancel_keys[] = { "method", "path", NULL };
    static const gchar * const done[] = { "succeeded", "success", "completed", "complete", "done", "finished", NULL };
    static const gchar * const failed[] = { "failed", "failure", "error", "cancelled", "canceled", NULL };
    YamlMapping *submit;
    YamlMapping *poll;
    YamlMapping *cancel;
    YamlNode    *body;

    if (!get_section (root, "submit", submit_keys, &submit, error) ||
        !get_section (root, "poll", poll_keys, &poll, error) ||
        !get_section (root, "cancel", cancel_keys, &cancel, error))
        return FALSE;
    if (submit == NULL)
        return config_error (error, "\"submit\" is missing");

    self->submit_method = g_strdup ("POST");
    if (!get_text (submit, "method", &self->submit_method, error) ||
        !get_text (submit, "path", &self->submit_path, error) ||
        !get_text (submit, "id", &self->submit_id, error) ||
        !check_path (self->submit_path, "submit.path", FALSE, error))
        return FALSE;
    if (strcmp (self->submit_method, "POST") != 0 && strcmp (self->submit_method, "PUT") != 0)
        return config_error (error, "\"submit.method\" must be POST or PUT");
    if (self->submit_id != NULL && strchr (self->submit_id, '$') != NULL)
        return config_error (error, "\"submit.id\" cannot use variables");
    body = yaml_mapping_get_member (submit, "body");
    if (body != NULL)
    {
        g_autoptr(GError) local = NULL;

        self->submit_body = yaml_node_to_json_node_full (body, &local);
        if (self->submit_body == NULL)
            return config_error (error, "\"submit.body\": %s", local != NULL ? local->message : "not JSON");
        if (!check_body (self->submit_body, error))
            return FALSE;
    }

    if (poll != NULL)
    {
        self->poll_done = g_strdupv ((gchar **) done);
        self->poll_failed = g_strdupv ((gchar **) failed);
        if (!get_text (poll, "path", &self->poll_path, error) ||
            !get_text (poll, "status", &self->poll_status, error) ||
            !get_text (poll, "progress", &self->poll_progress, error) ||
            !get_number (poll, "progress-scale", 1e-6, 1e6, &self->poll_scale, error) ||
            !get_list (poll, "done", &self->poll_done, error) ||
            !get_list (poll, "failed", &self->poll_failed, error) ||
            !check_path (self->poll_path, "poll.path", TRUE, error) ||
            !check_text (self->poll_status, "poll.status", TRUE, TRUE, error) ||
            !check_text (self->poll_progress, "poll.progress", TRUE, TRUE, error))
            return FALSE;
        if (self->submit_id == NULL)
            return config_error (error, "\"submit.id\" is missing: where the answer has the job's id");
        if (self->poll_status == NULL)
            return config_error (error, "\"poll.status\" is missing: where the answer has the job's state");
    }
    if (cancel != NULL)
    {
        self->cancel_method = g_strdup ("POST");
        if (!get_text (cancel, "method", &self->cancel_method, error) ||
            !get_text (cancel, "path", &self->cancel_path, error) ||
            !check_path (self->cancel_path, "cancel.path", TRUE, error))
            return FALSE;
        if (strcmp (self->cancel_method, "POST") != 0 && strcmp (self->cancel_method, "DELETE") != 0)
            return config_error (error, "\"cancel.method\" must be POST or DELETE");
    }
    return TRUE;
}

static gboolean
read_result (LrgHttpAssetGenerator  *self,
             YamlMapping            *root,
             GError                **error)
{
    static const gchar * const result_keys[] = { "body", "base64", "url", "path", "model", "seed", NULL };
    static const gchar * const sources[] = { "body", "base64", "url", "path" };
    YamlMapping *result;
    guint        n = 0;
    guint        i;

    if (!get_section (root, "result", result_keys, &result, error))
        return FALSE;
    for (i = 0; result != NULL && i < G_N_ELEMENTS (sources); i++)
    {
        if (!yaml_mapping_has_member (result, sources[i]))
            continue;
        self->result_from = (ResultFrom) i;
        if (!get_text (result, sources[i], &self->result_value, error))
            return FALSE;
        n++;
    }
    if (n != 1)
        return config_error (error, "\"result\" needs exactly one of body, base64, url and path");
    if (!get_text (result, "model", &self->result_model, error) ||
        !get_text (result, "seed", &self->result_seed, error) ||
        !check_text (self->result_model, "result.model", TRUE, TRUE, error) ||
        !check_text (self->result_seed, "result.seed", TRUE, TRUE, error))
        return FALSE;

    switch (self->result_from)
    {
    case RESULT_BODY:
        if (strcmp (self->result_value, "true") != 0)
            return config_error (error, "\"result.body\" can only be true");
        if (self->poll_path != NULL)
            return config_error (error, "\"result.body\" is for services that answer at once: "
                                        "with \"poll\" use \"path\"");
        if (self->result_model != NULL || self->result_seed != NULL)
            return config_error (error, "with \"result.body\" there is no JSON to read a model or seed from");
        return TRUE;
    case RESULT_PATH:
        if (self->submit_id == NULL && strstr (self->result_value, "${id}") != NULL)
            return config_error (error, "\"submit.id\" is missing: where the answer has the job's id");
        return check_path (self->result_value, "result.path", TRUE, error);
    case RESULT_BASE64:
    case RESULT_URL:
    default:
        return check_text (self->result_value, sources[self->result_from], TRUE, TRUE, error);
    }
}

LrgHttpAssetGenerator *
lrg_http_asset_generator_new_from_data (const gchar  *yaml,
                                        const gchar  *base_dir,
                                        GError      **error)
{
    static const gchar * const root_keys[] = {
        "name", "kinds", "endpoint", "model", "licence", "auth", "headers", "download-hosts", "limits",
        "error", "submit", "poll", "cancel", "result", NULL
    };
    g_autoptr(LrgHttpAssetGenerator) self = NULL;
    g_autoptr(YamlParser)            parser = NULL;
    g_autoptr(GError)                local = NULL;
    YamlMapping                     *root;
    YamlNode                        *node;

    g_return_val_if_fail (yaml != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    parser = yaml_parser_new ();
    if (!yaml_parser_load_from_data (parser, yaml, -1, &local))
    {
        config_error (error, "not valid YAML: %s", local->message);
        return NULL;
    }
    node = yaml_parser_get_root (parser);
    if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
    {
        config_error (error, "the description must be a mapping");
        return NULL;
    }
    root = yaml_node_get_mapping (node);
    self = g_object_new (LRG_TYPE_HTTP_ASSET_GENERATOR, NULL);
    if (!check_keys (root, "the description", root_keys, error) || !read_service (self, root, error) ||
        !read_auth (self, root, base_dir, error) || !read_limits (self, root, error) ||
        !read_requests (self, root, error) || !read_result (self, root, error))
        return NULL;
    return g_steal_pointer (&self);
}

LrgHttpAssetGenerator *
lrg_http_asset_generator_new_from_file (const gchar  *path,
                                        GError      **error)
{
    LrgHttpAssetGenerator *self;
    g_autofree gchar      *yaml = NULL;
    g_autofree gchar      *base_dir = NULL;
    g_autoptr(GError)      local = NULL;

    g_return_val_if_fail (path != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (!g_file_get_contents (path, &yaml, NULL, &local))
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_IO, local->message);
        return NULL;
    }
    base_dir = g_path_get_dirname (path);
    self = lrg_http_asset_generator_new_from_data (yaml, base_dir, error);
    if (self == NULL)
        g_prefix_error (error, "%s: ", path);
    return self;
}

/* ==========================================================================
 * Requests
 * ========================================================================== */

/* the key from the environment or its file; no message ever holds it */
static gboolean
load_key (Job     *job,
          GError **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autofree gchar      *key = NULL;
    const gchar           *p;
    gsize                  length;

    if (self->key_env != NULL)
    {
        key = g_strdup (g_getenv (self->key_env));
        if (key == NULL || *g_strstrip (key) == '\0')
            return config_error (error, "%s: the environment variable %s, which holds the API key, is not set",
                                 self->name, self->key_env);
    }
    else if (self->key_file != NULL)
    {
        g_autoptr(GError) local = NULL;

        if (!g_file_get_contents (self->key_file, &key, &length, &local))
            return config_error (error, "%s: the API key cannot be read: %s", self->name, local->message);
        if (length > MAX_KEY_FILE || strlen (key) != length || *g_strstrip (key) == '\0')
            return config_error (error, "%s: %s does not hold an API key", self->name, self->key_file);
    }
    else
        return TRUE;

    for (p = key; *p != '\0'; p++)
        if (g_ascii_iscntrl (*p))
            return config_error (error, "%s: the API key has more than one line", self->name);
    job->key = g_steal_pointer (&key);
    return TRUE;
}

/* text a server sent, fit for a message or a record: without the key,
 * without control characters, not too long */
static gchar *
clean_remote_text (Job         *job,
                   const gchar *text)
{
    g_autoptr(GString) out = NULL;
    g_autofree gchar  *valid = g_utf8_make_valid (text, -1);
    gchar             *p;

    out = g_string_new (valid);
    if (job->key != NULL)
        g_string_replace (out, job->key, "***", 0);
    for (p = out->str; *p != '\0'; p++)
        if (g_ascii_iscntrl (*p))
            *p = ' ';
    if (g_utf8_strlen (out->str, -1) > MAX_REMOTE_MESSAGE)
    {
        g_string_truncate (out, (gsize) (g_utf8_offset_to_pointer (out->str, MAX_REMOTE_MESSAGE) - out->str));
        g_string_append (out, "...");
    }
    return g_strstrip (g_string_free (g_steal_pointer (&out), FALSE));
}

static void
report (Job         *job,
        gdouble      fraction,
        const gchar *stage)
{
    if (job->progress != NULL)
        lrg_asset_progress_report (job->progress, fraction, stage);
}

/* Sends a request to @url; the key and the headers only go along to the
 * endpoint itself. */
static GBytes *
send_request (Job           *job,
              const gchar   *method,
              const gchar   *url,
              GBytes        *body,
              gsize          max_bytes,
              GCancellable  *cancellable,
              guint         *status,
              GError       **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autoptr(GUri)        uri = NULL;
    g_autoptr(GPtrArray)   headers = g_ptr_array_new ();
    g_autofree gchar      *authorization = NULL;
    LrgAssetHttpExchange   exchange = { NULL, NULL, NULL, NULL, NULL, 0, 0, 0 };
    guint                  i;

    uri = _lrg_asset_http_parse_url (url, error);
    if (uri == NULL)
        return NULL;
    if (_lrg_asset_http_same_origin (uri, self->endpoint_uri))
    {
        for (i = 0; i < self->headers->len; i++)
            g_ptr_array_add (headers, g_ptr_array_index (self->headers, i));
        if (job->key != NULL)
        {
            authorization = g_strconcat (self->key_prefix, job->key, NULL);
            g_ptr_array_add (headers, self->key_header);
            g_ptr_array_add (headers, authorization);
        }
    }
    g_ptr_array_add (headers, NULL);

    exchange.method = method;
    exchange.url = url;
    exchange.body = body;
    exchange.content_type = "application/json";
    exchange.headers = (const gchar * const *) headers->pdata;
    exchange.max_bytes = max_bytes;
    exchange.timeout = self->timeout;
    exchange.deadline = job->deadline;
    return _lrg_asset_http_send (&exchange, cancellable, status, error);
}

/* the message in a server's answer that says why it refused */
static void
set_remote_error (Job          *job,
                  guint         status,
                  GBytes       *body,
                  JsonNode     *root,
                  GError      **error)
{
    g_autoptr(JsonNode) parsed = NULL;
    g_autofree gchar   *text = NULL;
    g_autofree gchar   *clean = NULL;
    gconstpointer       data;
    gsize               size;

    data = g_bytes_get_data (body, &size);
    if (root == NULL && job->self->error_path != NULL)
        root = parsed = _lrg_asset_parse_json (data, size, NULL);
    if (root != NULL)
        text = node_text (find_node (job, root, job->self->error_path));
    else if (size > 0 && memchr (data, 0, size) == NULL)
        text = g_strndup (data, size);
    clean = clean_remote_text (job, text != NULL ? text : "");
    if (status >= 200 && status < 300)
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                     "%s: the job failed: %s", job->self->name, *clean != '\0' ? clean : "no reason given");
    else
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                     "%s: HTTP %u%s%s", job->self->name, status, *clean != '\0' ? ": " : "", clean);
}

static gboolean
is_success (guint status)
{
    return status >= 200 && status < 300;
}

static gchar *
build_url (Job          *job,
           const gchar  *path,
           GError      **error)
{
    g_autofree gchar *expanded = expand_text (job, path, TRUE, error);

    return expanded != NULL ? g_strconcat (job->self->endpoint, expanded, NULL) : NULL;
}

/* the most an answer with JSON may have; room for the file when it is in it */
static gsize
max_json_bytes (LrgHttpAssetGenerator *self)
{
    if (self->result_from == RESULT_BASE64 || self->result_from == RESULT_URL)
        return (gsize) (self->limits->max_bytes / 3 * 4) + MAX_JSON_BYTES;
    return MAX_JSON_BYTES;
}

static JsonNode *
parse_answer (Job     *job,
              GBytes  *body,
              GError **error)
{
    g_autoptr(GError) local = NULL;
    JsonNode         *root;
    gconstpointer     data;
    gsize             size;

    data = g_bytes_get_data (body, &size);
    root = _lrg_asset_parse_json (data != NULL ? data : "", size, &local);
    if (root == NULL)
    {
        g_autofree gchar *clean = clean_remote_text (job, local->message);

        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                     "%s: the answer is %s", job->self->name, clean);
    }
    return root;
}

/* sends the job; @body: the answer, @root: the same as JSON when it is */
static gboolean
submit_job (Job       *job,
            GBytes   **body,
            JsonNode **root,
            GError   **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autofree gchar      *url = build_url (job, self->submit_path, error);
    g_autoptr(GBytes)      request = NULL;
    guint                  status = 0;

    if (url == NULL)
        return FALSE;
    if (self->submit_body != NULL)
    {
        g_autoptr(JsonNode) node = expand_node (job, self->submit_body);
        gchar              *text = node != NULL ? json_to_string (node, FALSE) : g_strdup ("null");

        request = g_bytes_new_take (text, strlen (text));
    }
    *body = send_request (job, self->submit_method, url, request,
                          self->result_from == RESULT_BODY ? (gsize) self->limits->max_bytes : max_json_bytes (self),
                          job->cancellable, &status, error);
    if (*body == NULL)
        return FALSE;
    if (!is_success (status))
    {
        set_remote_error (job, status, *body, NULL, error);
        return FALSE;
    }
    if (self->result_from == RESULT_BODY)
        return TRUE;

    /* a service whose answer nobody reads may answer with nothing */
    if (self->submit_id == NULL && self->result_from == RESULT_PATH)
        return TRUE;
    *root = parse_answer (job, *body, error);
    if (*root == NULL)
        return FALSE;
    if (self->submit_id != NULL)
    {
        job->id = node_text (find_node (job, *root, self->submit_id));
        if (job->id == NULL || *job->id == '\0')
        {
            g_autofree gchar *text = node_text (find_node (job, *root, self->error_path));
            g_autofree gchar *clean = clean_remote_text (job, text != NULL ? text : "");

            g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                         "%s: the answer has no job id at \"%s\"%s%s", self->name, self->submit_id,
                         *clean != '\0' ? ": " : "", clean);
            return FALSE;
        }
    }
    return TRUE;
}

static gboolean
sleep_until_poll (Job     *job,
                  GError **error)
{
    GPollFD fd;
    gint64  left = job->deadline - g_get_monotonic_time ();
    gint    ms = (gint) (job->self->poll_interval * 1000.0);

    if (g_cancellable_set_error_if_cancelled (job->cancellable, error))
        return FALSE;
    if (left <= (gint64) ms * 1000)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TIMEOUT,
                     "%s did not finish within %u seconds", job->self->name, job->self->deadline);
        return FALSE;
    }
    if (job->cancellable != NULL && g_cancellable_make_pollfd (job->cancellable, &fd))
    {
        g_poll (&fd, 1, ms);
        g_cancellable_release_fd (job->cancellable);
    }
    else
        g_usleep ((gulong) ms * 1000);
    return !g_cancellable_set_error_if_cancelled (job->cancellable, error);
}

static gboolean
matches_state (gchar       **states,
               const gchar  *state)
{
    guint i;

    for (i = 0; states[i] != NULL; i++)
        if (g_ascii_strcasecmp (states[i], state) == 0)
            return TRUE;
    return FALSE;
}

/* asks until the job is done; the last answer is left in @root */
static gboolean
poll_job (Job       *job,
          JsonNode **root,
          GError   **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autofree gchar      *url = build_url (job, self->poll_path, error);
    guint                  failures = 0;

    if (url == NULL)
        return FALSE;
    while (TRUE)
    {
        g_autoptr(GBytes) body = NULL;
        g_autoptr(GError) local = NULL;
        g_autofree gchar *state = NULL;
        g_autofree gchar *done = NULL;
        guint             status = 0;

        if (!sleep_until_poll (job, error))
            return FALSE;
        body = send_request (job, "GET", url, NULL, max_json_bytes (self), job->cancellable, &status, &local);
        if (body != NULL && !is_success (status))
            set_remote_error (job, status, body, NULL, &local);
        if (local != NULL)
        {
            /* a hiccup of a busy server must not cost a long job */
            gboolean passing = body != NULL ? status == 429 || status >= 500
                               : g_error_matches (local, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK) ||
                                 g_error_matches (local, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TIMEOUT);

            if (passing && ++failures < MAX_POLL_FAILURES)
            {
                lrg_debug (LRG_LOG_DOMAIN_GENERATE, "%s: asking again: %s", self->name, local->message);
                continue;
            }
            g_propagate_error (error, g_steal_pointer (&local));
            return FALSE;
        }
        failures = 0;

        g_clear_pointer (root, json_node_unref);
        *root = parse_answer (job, body, error);
        if (*root == NULL)
            return FALSE;
        done = node_text (find_node (job, *root, self->poll_progress));
        report (job, 0.1 + 0.7 * CLAMP (done != NULL ? g_ascii_strtod (done, NULL) / self->poll_scale : 0.0, 0.0, 1.0),
                "generating");

        /* no state yet: a history that lists only finished jobs */
        state = node_text (find_node (job, *root, self->poll_status));
        if (state == NULL)
            continue;
        if (matches_state (self->poll_done, state))
            return TRUE;
        if (matches_state (self->poll_failed, state))
        {
            set_remote_error (job, status, body, *root, error);
            return FALSE;
        }
    }
}

static GBytes *
download (Job          *job,
          const gchar  *url,
          GError      **error)
{
    g_autoptr(GBytes) body = NULL;
    guint             status = 0;

    body = send_request (job, "GET", url, NULL, (gsize) job->self->limits->max_bytes,
                         job->cancellable, &status, error);
    if (body == NULL)
        return NULL;
    if (!is_success (status))
    {
        set_remote_error (job, status, body, NULL, error);
        return NULL;
    }
    return g_steal_pointer (&body);
}

/* a file in base64, with or without "data:...;base64," before it */
static GBytes *
decode_base64 (Job          *job,
               const gchar  *text,
               GError      **error)
{
    guint8 *data;
    gsize   size;

    if (g_ascii_strncasecmp (text, "data:", 5) == 0)
    {
        const gchar *comma = strchr (text, ',');

        text = comma != NULL ? comma + 1 : "";
    }
    if (strlen (text) / 4 * 3 > job->self->limits->max_bytes + 4)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                     "%s: the result has more than the %" G_GUINT64_FORMAT " bytes allowed",
                     job->self->name, job->self->limits->max_bytes);
        return NULL;
    }
    data = g_base64_decode (text, &size);
    return g_bytes_new_take (data, size);
}

/* the file at an address the service gave */
static GBytes *
download_link (Job          *job,
               const gchar  *link,
               GError      **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autoptr(GUri)        uri = NULL;
    g_autofree gchar      *base = NULL;
    g_autofree gchar      *url = NULL;

    if (g_ascii_strncasecmp (link, "data:", 5) == 0)
        return decode_base64 (job, link, error);
    base = g_strconcat (self->endpoint, "/", NULL);
    url = g_uri_resolve_relative (base, link, G_URI_FLAGS_ENCODED, NULL);
    uri = _lrg_asset_http_parse_url (url != NULL ? url : link, error);
    if (uri == NULL || url == NULL)
    {
        g_prefix_error (error, "%s: the address of the result: ", self->name);
        return NULL;
    }
    if (!_lrg_asset_http_same_origin (uri, self->endpoint_uri))
    {
        guint i;

        for (i = 0; self->download_hosts != NULL && self->download_hosts[i] != NULL; i++)
            if (g_ascii_strcasecmp (self->download_hosts[i], g_uri_get_host (uri)) == 0)
                break;
        if (self->download_hosts == NULL || self->download_hosts[i] == NULL)
        {
            g_autofree gchar *host = clean_remote_text (job, g_uri_get_host (uri));

            g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                         "%s: the result is on %s, which is neither the endpoint nor in \"download-hosts\"",
                         self->name, host);
            return NULL;
        }
    }
    return download (job, url, error);
}

static GBytes *
fetch_result (Job       *job,
              GBytes    *body,
              JsonNode  *root,
              GError   **error)
{
    LrgHttpAssetGenerator *self = job->self;
    g_autofree gchar      *text = NULL;

    if (self->result_from == RESULT_BODY)
        return g_bytes_ref (body);
    if (self->result_from == RESULT_PATH)
    {
        g_autofree gchar *url = build_url (job, self->result_value, error);

        return url != NULL ? download (job, url, error) : NULL;
    }
    text = node_text (find_node (job, root, self->result_value));
    if (text == NULL || *text == '\0')
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_REMOTE,
                     "%s: the answer has no result at \"%s\"", self->name, self->result_value);
        return NULL;
    }
    return self->result_from == RESULT_BASE64 ? decode_base64 (job, text, error)
                                              : download_link (job, text, error);
}

/* tells the service that nobody waits any more; its answer does not matter */
static void
cancel_job (Job *job)
{
    g_autofree gchar *url = NULL;
    g_autoptr(GBytes) body = NULL;
    guint             status = 0;

    if (job->id == NULL || job->self->cancel_path == NULL)
        return;
    url = build_url (job, job->self->cancel_path, NULL);
    if (url == NULL)
        return;
    job->deadline = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
    body = send_request (job, job->self->cancel_method, url, NULL, MAX_JSON_BYTES, NULL, &status, NULL);
}

static LrgGeneratedAsset *
generate (Job     *job,
          GError **error)
{
    LrgHttpAssetGenerator       *self = job->self;
    g_autoptr(LrgGeneratedAsset) asset = NULL;
    g_autoptr(GBytes)            body = NULL;
    g_autoptr(GBytes)            file = NULL;
    g_autoptr(JsonNode)          root = NULL;
    g_autofree gchar            *model = NULL;
    g_autofree gchar            *seed = NULL;
    gint64                       number;

    job->deadline = g_get_monotonic_time () + (gint64) self->deadline * G_USEC_PER_SEC;
    job->seed = lrg_asset_request_get_seed (job->request);
    job->prompt = lrg_asset_request_build_prompt (job->request, error);
    if (job->prompt == NULL || !load_key (job, error))
        return NULL;

    report (job, 0.02, "submitting");
    if (!submit_job (job, &body, &root, error))
        return NULL;
    report (job, 0.1, "generating");
    if (self->poll_path != NULL && !poll_job (job, &root, error))
        return NULL;
    report (job, 0.85, "downloading");
    file = fetch_result (job, body, root, error);
    if (file == NULL)
        return NULL;

    report (job, 0.95, "processing");
    asset = lrg_generated_asset_new (job->request, self->name, file, self->limits, error);
    if (asset == NULL)
    {
        g_prefix_error (error, "%s: ", self->name);
        return NULL;
    }
    lrg_generated_asset_set_default_licence (asset, self->licence);
    lrg_generated_asset_set_seed (asset, job->seed);
    if (lrg_generated_asset_get_model (asset) == NULL)
        lrg_generated_asset_set_model (asset, self->model);
    /* what the service says it used counts more than what it was asked */
    model = node_text (root != NULL ? find_node (job, root, self->result_model) : NULL);
    if (model != NULL)
    {
        g_autofree gchar *clean = clean_remote_text (job, model);

        lrg_generated_asset_set_model (asset, clean);
    }
    seed = node_text (root != NULL ? find_node (job, root, self->result_seed) : NULL);
    if (seed != NULL && g_ascii_string_to_signed (seed, 10, 0, G_MAXINT64, &number, NULL))
        lrg_generated_asset_set_seed (asset, number);
    report (job, 1.0, "done");
    return g_steal_pointer (&asset);
}

/* ==========================================================================
 * The interface
 * ========================================================================== */

static void
job_free (gpointer data)
{
    Job *job = data;

    g_object_unref (job->request);
    g_clear_object (&job->progress);
    g_free (job->key);
    g_free (job->prompt);
    g_free (job->id);
    g_free (job);
}

static void
run_job (GTask        *task,
         gpointer      source,
         gpointer      task_data,
         GCancellable *cancellable)
{
    Job               *job = task_data;
    LrgGeneratedAsset *asset;
    GError            *error = NULL;

    job->self = source;
    job->cancellable = cancellable;
    asset = generate (job, &error);
    if (asset == NULL && (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ||
                          g_error_matches (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TIMEOUT)))
        cancel_job (job);
    if (asset != NULL)
        g_task_return_pointer (task, asset, g_object_unref);
    else
        g_task_return_error (task, error);
}

static const gchar *
http_get_name (LrgAssetGenerator *generator)
{
    return LRG_HTTP_ASSET_GENERATOR (generator)->name;
}

static gboolean
http_supports_kind (LrgAssetGenerator *generator,
                    LrgAssetKind       kind)
{
    return (LRG_HTTP_ASSET_GENERATOR (generator)->kinds & (1u << kind)) != 0;
}

static void
http_generate_async (LrgAssetGenerator   *generator,
                     LrgAssetRequest     *request,
                     LrgAssetProgress    *progress,
                     GCancellable        *cancellable,
                     GAsyncReadyCallback  callback,
                     gpointer             user_data)
{
    g_autoptr(GTask) task = NULL;
    Job             *job;

    job = g_new0 (Job, 1);
    job->request = g_object_ref (request);
    job->progress = progress != NULL ? g_object_ref (progress) : NULL;
    task = g_task_new (generator, cancellable, callback, user_data);
    g_task_set_source_tag (task, http_generate_async);
    g_task_set_task_data (task, job, job_free);
    g_task_run_in_thread (task, run_job);
}

static void
lrg_http_asset_generator_iface_init (LrgAssetGeneratorInterface *iface)
{
    iface->get_name = http_get_name;
    iface->supports_kind = http_supports_kind;
    iface->generate_async = http_generate_async;
}
