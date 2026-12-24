/* lrg-post-effect.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-post-effect.h"
#include <raylib.h>
#include <rlgl.h>
#include <string.h>
#include <math.h>
#include <gio/gio.h>
#include "graphics/lrg-glsl.h"

/**
 * SECTION:lrg-post-effect
 * @Title: LrgPostEffect
 * @Short_description: Base class for post-processing effects
 *
 * #LrgPostEffect is an abstract base class for implementing post-processing
 * effects. Subclasses implement specific effects like bloom, vignette,
 * color grading, etc.
 *
 * Effects have a lifecycle managed by the #LrgPostProcessor:
 * 1. Construction (g_object_new)
 * 2. Initialization (lrg_post_effect_initialize) - create GPU resources
 * 3. Application (lrg_post_effect_apply) - called each frame
 * 4. Resize (lrg_post_effect_resize) - called when render target changes
 * 5. Shutdown (lrg_post_effect_shutdown) - release GPU resources
 *
 * Effects that implement #LrgPostEffectClass.apply_cpu also run on a
 * float image in memory without a GL context (lrg_post_effect_has_cpu(),
 * lrg_post_effect_apply_cpu(), lrg_post_processor_apply_to_image()).
 *
 * Example of a custom effect:
 * |[<!-- language="C" -->
 * struct _MyEffect
 * {
 *     LrgPostEffect parent_instance;
 *     GrlShader *shader;
 * };
 *
 * G_DEFINE_TYPE (MyEffect, my_effect, LRG_TYPE_POST_EFFECT)
 *
 * static gboolean
 * my_effect_initialize (LrgPostEffect *self, guint w, guint h, GError **error)
 * {
 *     MyEffect *effect = MY_EFFECT (self);
 *     effect->shader = grl_shader_new_from_files ("my_effect.vs", "my_effect.fs", error);
 *     return effect->shader != NULL;
 * }
 *
 * static void
 * my_effect_apply (LrgPostEffect *self, guint src, guint dst, guint w, guint h, gfloat dt)
 * {
 *     MyEffect *effect = MY_EFFECT (self);
 *     // Bind shader, set uniforms, render fullscreen quad
 * }
 * ]|
 */

typedef struct
{
    gboolean enabled;
    gboolean initialized;
    gfloat   intensity;
    gint     priority;
    guint    width;
    guint    height;
    LrgPostQuality quality;
} LrgPostEffectPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgPostEffect, lrg_post_effect, G_TYPE_OBJECT)

GType
lrg_post_quality_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_POST_QUALITY_LOW, "LRG_POST_QUALITY_LOW", "low" },
            { LRG_POST_QUALITY_MEDIUM, "LRG_POST_QUALITY_MEDIUM", "medium" },
            { LRG_POST_QUALITY_HIGH, "LRG_POST_QUALITY_HIGH", "high" },
            { LRG_POST_QUALITY_ULTRA, "LRG_POST_QUALITY_ULTRA", "ultra" },
            { 0, NULL, NULL }
        };
        GType id = g_enum_register_static (g_intern_static_string ("LrgPostQuality"), values);

        g_once_init_leave (&type_id, id);
    }
    return (GType)type_id;
}

enum
{
    PROP_0,
    PROP_ENABLED,
    PROP_INTENSITY,
    PROP_PRIORITY,
    PROP_INITIALIZED,
    PROP_QUALITY_TIER,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Default implementations */

static gboolean
lrg_post_effect_real_initialize (LrgPostEffect  *self,
                                 guint           width,
                                 guint           height,
                                 GError        **error)
{
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    priv->width = width;
    priv->height = height;
    priv->initialized = TRUE;

    return TRUE;
}

static void
lrg_post_effect_real_shutdown (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    priv->initialized = FALSE;
}

static void
lrg_post_effect_real_apply (LrgPostEffect *self,
                            guint          source_texture_id,
                            guint          target_texture_id,
                            guint          width,
                            guint          height,
                            gfloat         delta_time)
{
    /* Default implementation does nothing - subclasses must override */
}

static void
lrg_post_effect_real_resize (LrgPostEffect *self,
                             guint          width,
                             guint          height)
{
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    priv->width = width;
    priv->height = height;
}

static const gchar *
lrg_post_effect_real_get_name (LrgPostEffect *self)
{
    return "Unknown Effect";
}

/* Shut down in dispose, not finalize: the subclass shutdown vfunc must
 * run while the subclass fields are still alive. */
static void
lrg_post_effect_dispose (GObject *object)
{
    LrgPostEffect        *self = LRG_POST_EFFECT (object);
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    if (priv->initialized)
        lrg_post_effect_shutdown (self);

    G_OBJECT_CLASS (lrg_post_effect_parent_class)->dispose (object);
}

static void
lrg_post_effect_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    LrgPostEffect        *self = LRG_POST_EFFECT (object);
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_ENABLED:
        g_value_set_boolean (value, priv->enabled);
        break;
    case PROP_INTENSITY:
        g_value_set_float (value, priv->intensity);
        break;
    case PROP_PRIORITY:
        g_value_set_int (value, priv->priority);
        break;
    case PROP_INITIALIZED:
        g_value_set_boolean (value, priv->initialized);
        break;
    case PROP_QUALITY_TIER:
        g_value_set_enum (value, (gint)priv->quality);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_post_effect_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    LrgPostEffect        *self = LRG_POST_EFFECT (object);

    switch (prop_id)
    {
    case PROP_ENABLED:
        lrg_post_effect_set_enabled (self, g_value_get_boolean (value));
        break;
    case PROP_INTENSITY:
        lrg_post_effect_set_intensity (self, g_value_get_float (value));
        break;
    case PROP_PRIORITY:
        lrg_post_effect_set_priority (self, g_value_get_int (value));
        break;
    case PROP_QUALITY_TIER:
        lrg_post_effect_set_quality_tier (self, (LrgPostQuality)g_value_get_enum (value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_post_effect_class_init (LrgPostEffectClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = lrg_post_effect_dispose;
    object_class->get_property = lrg_post_effect_get_property;
    object_class->set_property = lrg_post_effect_set_property;

    /* Virtual methods */
    klass->initialize = lrg_post_effect_real_initialize;
    klass->shutdown = lrg_post_effect_real_shutdown;
    klass->apply = lrg_post_effect_real_apply;
    klass->resize = lrg_post_effect_real_resize;
    klass->get_name = lrg_post_effect_real_get_name;

    /**
     * LrgPostEffect:enabled:
     *
     * Whether the effect is enabled.
     */
    properties[PROP_ENABLED] =
        g_param_spec_boolean ("enabled",
                              "Enabled",
                              "Whether the effect is enabled",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_EXPLICIT_NOTIFY);

    /**
     * LrgPostEffect:intensity:
     *
     * Effect intensity (0.0 = off, 1.0 = full).
     */
    properties[PROP_INTENSITY] =
        g_param_spec_float ("intensity",
                            "Intensity",
                            "Effect intensity (0.0 - 1.0)",
                            0.0f, 1.0f, 1.0f,
                            G_PARAM_READWRITE |
                            G_PARAM_STATIC_STRINGS |
                            G_PARAM_EXPLICIT_NOTIFY);

    /**
     * LrgPostEffect:priority:
     *
     * Effect priority (higher = applied later).
     */
    properties[PROP_PRIORITY] =
        g_param_spec_int ("priority",
                          "Priority",
                          "Effect priority (higher = later in chain)",
                          G_MININT, G_MAXINT, 0,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_EXPLICIT_NOTIFY);

    /**
     * LrgPostEffect:initialized:
     *
     * Whether the effect has been initialized.
     */
    properties[PROP_INITIALIZED] =
        g_param_spec_boolean ("initialized",
                              "Initialized",
                              "Whether the effect is initialized",
                              FALSE,
                              G_PARAM_READABLE |
                              G_PARAM_STATIC_STRINGS);

    /**
     * LrgPostEffect:quality-tier:
     *
     * The quality tier the effect renders at (set by the owning
     * #LrgPostProcessor from its own tier).
     */
    properties[PROP_QUALITY_TIER] =
        g_param_spec_enum ("quality-tier",
                           "Quality Tier",
                           "Quality tier",
                           LRG_TYPE_POST_QUALITY,
                           LRG_POST_QUALITY_HIGH,
                           G_PARAM_READWRITE |
                           G_PARAM_STATIC_STRINGS |
                           G_PARAM_EXPLICIT_NOTIFY);

    g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_post_effect_init (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv = lrg_post_effect_get_instance_private (self);

    priv->enabled = TRUE;
    priv->initialized = FALSE;
    priv->intensity = 1.0f;
    priv->priority = 0;
    priv->width = 0;
    priv->height = 0;
    priv->quality = LRG_POST_QUALITY_HIGH;
}

/*
 * lrg_post_effect_initialize:
 * @self: A #LrgPostEffect
 * @width: Render target width
 * @height: Render target height
 * @error: (nullable): Return location for error
 *
 * Initializes the effect's GPU resources.
 *
 * Returns: %TRUE on success
 */
gboolean
lrg_post_effect_initialize (LrgPostEffect  *self,
                            guint           width,
                            guint           height,
                            GError        **error)
{
    LrgPostEffectClass   *klass;
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);
    g_return_val_if_fail (width > 0 && height > 0, FALSE);

    klass = LRG_POST_EFFECT_GET_CLASS (self);

    /* Subclasses need not chain up: the wrapper keeps the bookkeeping so
     * lrg_post_effect_apply() runs once initialisation succeeded. */
    if (klass->initialize != NULL && !klass->initialize (self, width, height, error))
        return FALSE;

    priv = lrg_post_effect_get_instance_private (self);
    priv->width = width;
    priv->height = height;
    priv->initialized = TRUE;
    return TRUE;
}

/*
 * lrg_post_effect_shutdown:
 * @self: A #LrgPostEffect
 *
 * Releases the effect's GPU resources.
 */
void
lrg_post_effect_shutdown (LrgPostEffect *self)
{
    LrgPostEffectClass *klass;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    klass = LRG_POST_EFFECT_GET_CLASS (self);

    if (klass->shutdown != NULL)
        klass->shutdown (self);
    ((LrgPostEffectPrivate *)lrg_post_effect_get_instance_private (self))->initialized = FALSE;
}

/*
 * lrg_post_effect_apply:
 * @self: A #LrgPostEffect
 * @source_texture_id: OpenGL texture ID of the input
 * @target_texture_id: OpenGL texture ID of the output
 * @width: Texture width
 * @height: Texture height
 * @delta_time: Time since last frame
 *
 * Applies the effect.
 */
void
lrg_post_effect_apply (LrgPostEffect *self,
                       guint          source_texture_id,
                       guint          target_texture_id,
                       guint          width,
                       guint          height,
                       gfloat         delta_time)
{
    LrgPostEffectClass   *klass;
    LrgPostEffectPrivate *priv;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    priv = lrg_post_effect_get_instance_private (self);

    if (!priv->enabled || !priv->initialized)
        return;

    klass = LRG_POST_EFFECT_GET_CLASS (self);

    if (klass->apply != NULL)
        klass->apply (self, source_texture_id, target_texture_id,
                      width, height, delta_time);
}

/*
 * lrg_post_effect_resize:
 * @self: A #LrgPostEffect
 * @width: New width
 * @height: New height
 *
 * Notifies the effect of a render target size change.
 */
void
lrg_post_effect_resize (LrgPostEffect *self,
                        guint          width,
                        guint          height)
{
    LrgPostEffectClass *klass;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    klass = LRG_POST_EFFECT_GET_CLASS (self);

    if (klass->resize != NULL)
        klass->resize (self, width, height);
}

/*
 * lrg_post_effect_get_name:
 * @self: A #LrgPostEffect
 *
 * Gets the display name of the effect.
 *
 * Returns: (transfer none): The effect name
 */
const gchar *
lrg_post_effect_get_name (LrgPostEffect *self)
{
    LrgPostEffectClass *klass;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), NULL);

    klass = LRG_POST_EFFECT_GET_CLASS (self);

    if (klass->get_name != NULL)
        return klass->get_name (self);

    return "Unknown Effect";
}

gboolean
lrg_post_effect_wants_depth (LrgPostEffect *self)
{
    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);

    return LRG_POST_EFFECT_GET_CLASS (self)->set_scene_depth != NULL && lrg_post_effect_is_enabled (self);
}

void
lrg_post_effect_set_scene_depth (LrgPostEffect *self,
                                 guint          depth_texture_id,
                                 const gfloat  *projection,
                                 guint          frame_height)
{
    LrgPostEffectClass *klass;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    klass = LRG_POST_EFFECT_GET_CLASS (self);
    if (klass->set_scene_depth != NULL)
        klass->set_scene_depth (self, depth_texture_id, projection, frame_height);
}

/*
 * lrg_post_effect_is_enabled:
 * @self: A #LrgPostEffect
 *
 * Checks if the effect is enabled.
 *
 * Returns: %TRUE if enabled
 */
gboolean
lrg_post_effect_is_enabled (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);

    priv = lrg_post_effect_get_instance_private (self);

    return priv->enabled;
}

/*
 * lrg_post_effect_set_enabled:
 * @self: A #LrgPostEffect
 * @enabled: Whether to enable the effect
 *
 * Enables or disables the effect.
 */
void
lrg_post_effect_set_enabled (LrgPostEffect *self,
                             gboolean       enabled)
{
    LrgPostEffectPrivate *priv;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    priv = lrg_post_effect_get_instance_private (self);

    if (priv->enabled == enabled)
        return;

    priv->enabled = enabled;
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENABLED]);
}

/*
 * lrg_post_effect_get_intensity:
 * @self: A #LrgPostEffect
 *
 * Gets the effect intensity.
 *
 * Returns: The intensity value
 */
gfloat
lrg_post_effect_get_intensity (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), 0.0f);

    priv = lrg_post_effect_get_instance_private (self);

    return priv->intensity;
}

/*
 * lrg_post_effect_set_intensity:
 * @self: A #LrgPostEffect
 * @intensity: Intensity value (0.0 - 1.0)
 *
 * Sets the effect intensity.
 */
void
lrg_post_effect_set_intensity (LrgPostEffect *self,
                               gfloat         intensity)
{
    LrgPostEffectPrivate *priv;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    priv = lrg_post_effect_get_instance_private (self);

    intensity = CLAMP (intensity, 0.0f, 1.0f);

    if (priv->intensity == intensity)
        return;

    priv->intensity = intensity;
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_INTENSITY]);
}

/*
 * lrg_post_effect_is_initialized:
 * @self: A #LrgPostEffect
 *
 * Checks if the effect has been initialized.
 *
 * Returns: %TRUE if initialized
 */
gboolean
lrg_post_effect_is_initialized (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);

    priv = lrg_post_effect_get_instance_private (self);

    return priv->initialized;
}

/*
 * lrg_post_effect_get_priority:
 * @self: A #LrgPostEffect
 *
 * Gets the effect's priority.
 *
 * Returns: The priority value
 */
gint
lrg_post_effect_get_priority (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), 0);

    priv = lrg_post_effect_get_instance_private (self);

    return priv->priority;
}

/*
 * lrg_post_effect_set_priority:
 * @self: A #LrgPostEffect
 * @priority: Priority value
 *
 * Sets the effect's priority.
 */
void
lrg_post_effect_set_priority (LrgPostEffect *self,
                              gint           priority)
{
    LrgPostEffectPrivate *priv;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));

    priv = lrg_post_effect_get_instance_private (self);

    if (priv->priority == priority)
        return;

    priv->priority = priority;
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PRIORITY]);
}

LrgPostQuality
lrg_post_effect_get_quality_tier (LrgPostEffect *self)
{
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), LRG_POST_QUALITY_HIGH);

    priv = lrg_post_effect_get_instance_private (self);
    return priv->quality;
}

void
lrg_post_effect_set_quality_tier (LrgPostEffect  *self,
                             LrgPostQuality  quality)
{
    LrgPostEffectPrivate *priv;

    g_return_if_fail (LRG_IS_POST_EFFECT (self));
    g_return_if_fail (quality <= LRG_POST_QUALITY_ULTRA);

    priv = lrg_post_effect_get_instance_private (self);
    if (priv->quality == quality)
        return;
    priv->quality = quality;
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_QUALITY_TIER]);
}

/* ==========================================================================
 * The CPU path
 * ========================================================================== */

gboolean
lrg_post_effect_has_cpu (LrgPostEffect *self)
{
    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);

    return LRG_POST_EFFECT_GET_CLASS (self)->apply_cpu != NULL;
}

gboolean
lrg_post_effect_apply_cpu (LrgPostEffect *self,
                           gfloat        *rgba,
                           guint          width,
                           guint          height,
                           gfloat         time)
{
    LrgPostEffectClass   *klass;
    LrgPostEffectPrivate *priv;

    g_return_val_if_fail (LRG_IS_POST_EFFECT (self), FALSE);
    g_return_val_if_fail (rgba != NULL, FALSE);
    g_return_val_if_fail (width > 0 && height > 0, FALSE);

    /* As lrg_post_effect_apply(): a disabled effect is skipped. Unlike
     * the GPU path no initialisation is needed (there are no GPU
     * resources); the intensity is the implementation's business, as it
     * is for the shaders. */
    priv = lrg_post_effect_get_instance_private (self);
    if (!priv->enabled)
        return FALSE;

    klass = LRG_POST_EFFECT_GET_CLASS (self);
    if (klass->apply_cpu == NULL)
        return FALSE;

    /* a non-finite clock would make the grain frame undefined */
    if (!isfinite (time))
        time = 0.0f;
    return klass->apply_cpu (self, rgba, width, height, time);
}

/* ==========================================================================
 * Helpers for effect implementations
 * ========================================================================== */

GrlShader *
lrg_post_effect_compile_shader (const gchar  *fragment_source,
                                GError      **error)
{
    g_autoptr(GrlShader) shader = NULL;
    Shader *handle;

    g_return_val_if_fail (fragment_source != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    if (!IsWindowReady ())
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
                             "no GL context (open a window first)");
        return NULL;
    }

    /* NULL vertex source: raylib's default vertex shader */
    shader = lrg_glsl_shader_new_from_memory (NULL, fragment_source, error);
    if (shader == NULL)
        return NULL;

    /* On a compile failure raylib hands back its default shader */
    handle = grl_shader_get_handle (shader);
    if (handle == NULL || handle->id == 0 || handle->id == rlGetShaderIdDefault ())
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                             "the post-effect shader did not compile (GLSL 330 needed; see the raylib log)");
        return NULL;
    }
    return g_steal_pointer (&shader);
}

void
lrg_post_effect_draw_fullscreen (guint texture_id,
                                 guint width,
                                 guint height)
{
    Texture2D tex;
    Rectangle src;
    Rectangle dst;
    Vector2   origin = { 0.0f, 0.0f };

    if (texture_id == 0 || width == 0 || height == 0)
        return;

    /* Only the id and size matter to the draw; the format is nominal */
    tex.id = texture_id;
    tex.width = (int)width;
    tex.height = (int)height;
    tex.mipmaps = 1;
    tex.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;

    /* Negative source height: render textures are stored bottom up */
    src.x = 0.0f;
    src.y = 0.0f;
    src.width = (float)width;
    src.height = -(float)height;
    dst.x = 0.0f;
    dst.y = 0.0f;
    dst.width = (float)width;
    dst.height = (float)height;
    DrawTexturePro (tex, src, dst, origin, 0.0f, WHITE);
}

void
lrg_post_effect_bind_framebuffer (guint framebuffer_id,
                                  guint width,
                                  guint height)
{
    RenderTexture2D rt;

    if (framebuffer_id == 0)
    {
        /* Back to the window: EndTextureMode() also restores the
         * viewport and the screen-scale modelview of BeginDrawing() */
        EndTextureMode ();
        return;
    }

    /* BeginTextureMode() reads only the id and the colour size */
    memset (&rt, 0, sizeof rt);
    rt.id = framebuffer_id;
    rt.texture.width = (int)MAX (width, 1u);
    rt.texture.height = (int)MAX (height, 1u);
    BeginTextureMode (rt);
}
