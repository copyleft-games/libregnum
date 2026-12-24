/* lrg-asset-generation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-asset-generation.h"

/* the longest name lrg_asset_safe_name() makes, bytes */
#define SAFE_NAME_MAX (64)

G_DEFINE_QUARK (lrg-asset-generation-error-quark, lrg_asset_generation_error)

GType
lrg_asset_kind_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_ASSET_KIND_SPRITE, "LRG_ASSET_KIND_SPRITE", "sprite" },
            { LRG_ASSET_KIND_TILE, "LRG_ASSET_KIND_TILE", "tile" },
            { LRG_ASSET_KIND_TEXTURE, "LRG_ASSET_KIND_TEXTURE", "texture" },
            { LRG_ASSET_KIND_CONCEPT, "LRG_ASSET_KIND_CONCEPT", "concept" },
            { LRG_ASSET_KIND_MODEL, "LRG_ASSET_KIND_MODEL", "model" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgAssetKind"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

GType
lrg_asset_generation_error_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST, "LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST", "invalid-request" },
            { LRG_ASSET_GENERATION_ERROR_UNSUPPORTED, "LRG_ASSET_GENERATION_ERROR_UNSUPPORTED", "unsupported" },
            { LRG_ASSET_GENERATION_ERROR_CONFIG, "LRG_ASSET_GENERATION_ERROR_CONFIG", "config" },
            { LRG_ASSET_GENERATION_ERROR_NETWORK, "LRG_ASSET_GENERATION_ERROR_NETWORK", "network" },
            { LRG_ASSET_GENERATION_ERROR_TIMEOUT, "LRG_ASSET_GENERATION_ERROR_TIMEOUT", "timeout" },
            { LRG_ASSET_GENERATION_ERROR_REMOTE, "LRG_ASSET_GENERATION_ERROR_REMOTE", "remote" },
            { LRG_ASSET_GENERATION_ERROR_TOO_LARGE, "LRG_ASSET_GENERATION_ERROR_TOO_LARGE", "too-large" },
            { LRG_ASSET_GENERATION_ERROR_INVALID_DATA, "LRG_ASSET_GENERATION_ERROR_INVALID_DATA", "invalid-data" },
            { LRG_ASSET_GENERATION_ERROR_IO, "LRG_ASSET_GENERATION_ERROR_IO", "io" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgAssetGenerationError"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

/* ==========================================================================
 * File names
 * ========================================================================== */

/* the device names Windows reserves, whatever the extension */
static gboolean
is_reserved_name (const gchar *name)
{
    static const gchar * const reserved[] = { "con", "prn", "aux", "nul", NULL };

    if (g_strv_contains (reserved, name))
        return TRUE;
    return strlen (name) == 4 && g_ascii_isdigit (name[3]) &&
           (g_str_has_prefix (name, "com") || g_str_has_prefix (name, "lpt"));
}

gchar *
lrg_asset_safe_name (const gchar *text)
{
    GString     *name;
    const gchar *p;

    name = g_string_new (NULL);
    for (p = text != NULL ? text : ""; *p != '\0' && name->len < SAFE_NAME_MAX; p++)
    {
        if (g_ascii_isalnum (*p) || *p == '_')
            g_string_append_c (name, g_ascii_tolower (*p));
        else if (name->len > 0 && name->str[name->len - 1] != '-')
            g_string_append_c (name, '-');
    }
    while (name->len > 0 && name->str[name->len - 1] == '-')
        g_string_truncate (name, name->len - 1);
    if (name->len == 0)
        g_string_assign (name, "asset");
    if (is_reserved_name (name->str))
        g_string_prepend_c (name, '_');
    return g_string_free (name, FALSE);
}

/* ==========================================================================
 * LrgAssetProgress
 * ========================================================================== */

struct _LrgAssetProgress
{
    GObject       parent_instance;

    GMainContext *context;     /* where ::changed is emitted */
    GMutex        lock;        /* the fields below */
    gdouble       fraction;
    gchar        *stage;
    gboolean      pending;     /* an emission is on its way */
};

enum
{
    SIGNAL_CHANGED,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgAssetProgress, lrg_asset_progress, G_TYPE_OBJECT)

static void
lrg_asset_progress_finalize (GObject *object)
{
    LrgAssetProgress *self = LRG_ASSET_PROGRESS (object);

    g_main_context_unref (self->context);
    g_free (self->stage);
    g_mutex_clear (&self->lock);

    G_OBJECT_CLASS (lrg_asset_progress_parent_class)->finalize (object);
}

static void
lrg_asset_progress_class_init (LrgAssetProgressClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_asset_progress_finalize;

    /**
     * LrgAssetProgress::changed:
     * @self: the #LrgAssetProgress
     * @fraction: the part that is done, 0 .. 1
     * @stage: (nullable): what is being done
     *
     * The generation moved on. Emitted on the main context the object was
     * created on.
     *
     * Since: 0.34
     */
    signals[SIGNAL_CHANGED] =
        g_signal_new ("changed", LRG_TYPE_ASSET_PROGRESS, G_SIGNAL_RUN_LAST, 0,
                      NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_STRING);
}

static void
lrg_asset_progress_init (LrgAssetProgress *self)
{
    self->context = g_main_context_ref_thread_default ();
    g_mutex_init (&self->lock);
}

LrgAssetProgress *
lrg_asset_progress_new (void)
{
    return g_object_new (LRG_TYPE_ASSET_PROGRESS, NULL);
}

static gboolean
emit_changed (gpointer data)
{
    LrgAssetProgress *self = LRG_ASSET_PROGRESS (data);
    g_autofree gchar *stage = NULL;
    gdouble           fraction;

    g_mutex_lock (&self->lock);
    self->pending = FALSE;
    fraction = self->fraction;
    stage = g_strdup (self->stage);
    g_mutex_unlock (&self->lock);

    g_signal_emit (self, signals[SIGNAL_CHANGED], 0, fraction, stage);
    return G_SOURCE_REMOVE;
}

void
lrg_asset_progress_report (LrgAssetProgress *self,
                           gdouble           fraction,
                           const gchar      *stage)
{
    gboolean emit;
    gboolean changed;

    g_return_if_fail (LRG_IS_ASSET_PROGRESS (self));

    changed = FALSE;
    g_mutex_lock (&self->lock);
    if (fraction > self->fraction)       /* false for NaN */
    {
        self->fraction = MIN (fraction, 1.0);
        changed = TRUE;
    }
    if (stage != NULL && g_strcmp0 (stage, self->stage) != 0)
    {
        g_free (self->stage);
        self->stage = g_strdup (stage);
        changed = TRUE;
    }
    emit = changed && !self->pending;
    if (emit)
        self->pending = TRUE;
    g_mutex_unlock (&self->lock);

    if (emit)
    {
        GSource *source;

        /* default priority, as GTask completes: the last report comes
         * before the generation's callback */
        source = g_idle_source_new ();
        g_source_set_priority (source, G_PRIORITY_DEFAULT);
        g_source_set_callback (source, emit_changed, g_object_ref (self), g_object_unref);
        g_source_attach (source, self->context);
        g_source_unref (source);
    }
}

gdouble
lrg_asset_progress_get_fraction (LrgAssetProgress *self)
{
    gdouble fraction;

    g_return_val_if_fail (LRG_IS_ASSET_PROGRESS (self), 0.0);

    g_mutex_lock (&self->lock);
    fraction = self->fraction;
    g_mutex_unlock (&self->lock);
    return fraction;
}

gchar *
lrg_asset_progress_dup_stage (LrgAssetProgress *self)
{
    gchar *stage;

    g_return_val_if_fail (LRG_IS_ASSET_PROGRESS (self), NULL);

    g_mutex_lock (&self->lock);
    stage = g_strdup (self->stage);
    g_mutex_unlock (&self->lock);
    return stage;
}
