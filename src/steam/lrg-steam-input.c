/* lrg-steam-input.c - Steam Input (ISteamInput) wrapper
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Layout: the type-to-family mapping (pure, built in every configuration),
 * the GObject, then start/stop and the per-slot queries, whose Steam calls
 * only exist with LRG_ENABLE_STEAM.
 */

#include "config.h"

#include <string.h>

#include "lrg-steam-input.h"
#include "lrg-steam-types.h"

/* the ESteamInputType values this file maps; repeated here because the
 * enum in lrg-steam-types.h only exists with LRG_ENABLE_STEAM */
#define TYPE_STEAM_CONTROLLER      (1)
#define TYPE_XBOX_360              (2)
#define TYPE_XBOX_ONE              (3)
#define TYPE_GENERIC               (4)
#define TYPE_PS4                   (5)
#define TYPE_SWITCH_JOYCON_PAIR    (8)
#define TYPE_SWITCH_JOYCON_SINGLE  (9)
#define TYPE_SWITCH_PRO            (10)
#define TYPE_PS3                   (12)
#define TYPE_PS5                   (13)
#define TYPE_STEAM_DECK            (14)
#define TYPE_SWITCH2_PRO           (16)
#define TYPE_STEAM_CONTROLLER_2026 (17)
#define TYPE_STEAM_FRAME_PAIR      (18)

/* Steam's full scale: SHRT_MAX is 2000 degrees per second, or 2 g */
#define STEAM_GYRO_FULL_SCALE_DPS  (2000.0f)
#define STEAM_ACCEL_FULL_SCALE_G   (2.0f)
#define STEAM_SHRT_MAX             (32767.0f)

struct _LrgSteamInput
{
    GObject         parent_instance;
    LrgSteamClient *client;
    gboolean        running;
    gboolean        resolver_installed;

    LrgSteamInputManifest *manifest;      /* owned, NULL for none */
    gchar          *manifest_path;        /* the written manifest */
    gboolean        manifest_loaded;      /* Steam accepted it */
    GHashTable     *handles;              /* "d:name" / "a:name" / "s:name" -> guint64* */
};

G_DEFINE_FINAL_TYPE (LrgSteamInput, lrg_steam_input, G_TYPE_OBJECT)

/* ==========================================================================
 * Type to family
 * ========================================================================== */

/*
 * lrg_steam_input_family_from_type:
 *
 * A straight table of ESteamInputType (SDK 1.65); see the header.
 */
LrgControllerFamily
lrg_steam_input_family_from_type (gint steam_input_type)
{
    switch (steam_input_type)
    {
    case TYPE_STEAM_CONTROLLER:
        return LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER;
    case TYPE_STEAM_CONTROLLER_2026:
        return LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026;
    case TYPE_STEAM_DECK:
        return LRG_CONTROLLER_FAMILY_STEAM_DECK;
    case TYPE_STEAM_FRAME_PAIR:
        return LRG_CONTROLLER_FAMILY_STEAM_FRAME;
    case TYPE_XBOX_360:
        return LRG_CONTROLLER_FAMILY_XBOX_360;
    case TYPE_XBOX_ONE:
        return LRG_CONTROLLER_FAMILY_XBOX_ONE;
    case TYPE_GENERIC:
        return LRG_CONTROLLER_FAMILY_GENERIC;
    case TYPE_PS4:
    case TYPE_PS3:
        /* Steam Input gives the PS3 pad the PS4's origins */
        return LRG_CONTROLLER_FAMILY_DUALSHOCK4;
    case TYPE_PS5:
        return LRG_CONTROLLER_FAMILY_DUALSENSE;
    case TYPE_SWITCH_PRO:
    case TYPE_SWITCH_JOYCON_PAIR:
    case TYPE_SWITCH_JOYCON_SINGLE:
    case TYPE_SWITCH2_PRO:
        return LRG_CONTROLLER_FAMILY_SWITCH_PRO;
    default:
        /* unknown, mobile touch, other SteamOS handhelds, newer types:
         * let detection by name and ids decide */
        return LRG_CONTROLLER_FAMILY_UNKNOWN;
    }
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_steam_input_dispose (GObject *object)
{
    LrgSteamInput *self = LRG_STEAM_INPUT (object);

    lrg_steam_input_stop (self);
    g_clear_object (&self->client);
    g_clear_object (&self->manifest);
    g_clear_pointer (&self->manifest_path, g_free);
    g_clear_pointer (&self->handles, g_hash_table_unref);

    G_OBJECT_CLASS (lrg_steam_input_parent_class)->dispose (object);
}

static void
lrg_steam_input_class_init (LrgSteamInputClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = lrg_steam_input_dispose;
}

static void
lrg_steam_input_init (LrgSteamInput *self)
{
    self->handles = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgSteamInput *
lrg_steam_input_new (LrgSteamClient *client)
{
    LrgSteamInput *self;

    g_return_val_if_fail (LRG_IS_STEAM_CLIENT (client), NULL);

    self = g_object_new (LRG_TYPE_STEAM_INPUT, NULL);
    self->client = g_object_ref (client);

    return self;
}

/* ==========================================================================
 * Steam calls
 * ========================================================================== */

#ifdef LRG_ENABLE_STEAM

/* the controller handle of Steam's virtual pad @gamepad, 0 for none */
static InputHandle_t
handle_for (LrgSteamInput *self,
            gint           gamepad)
{
    ISteamInput *input;

    if (!self->running || gamepad < 0 || gamepad > 3)
        return 0;

    input = SteamAPI_SteamInput_v007 ();
    if (input == NULL)
        return 0;

    return SteamAPI_ISteamInput_GetControllerForGamepadIndex (input, gamepad);
}

/* the slot family resolver: what Steam Input says sits behind @gamepad */
static LrgControllerFamily
steam_input_resolver (gint     gamepad,
                      gpointer user_data)
{
    return lrg_steam_input_get_family (LRG_STEAM_INPUT (user_data), gamepad);
}

/*
 * load_manifest:
 *
 * Hands the written manifest to Steam (SetInputActionManifestFilePath,
 * which wants an absolute path) and forgets cached handles: they are
 * looked up again by name on the next query.
 */
static gboolean
load_manifest (LrgSteamInput  *self,
               GError        **error)
{
    ISteamInput *input;

    input = SteamAPI_SteamInput_v007 ();
    if (input == NULL ||
        !SteamAPI_ISteamInput_SetInputActionManifestFilePath (input, self->manifest_path))
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                     "Steam Input did not accept the action manifest %s", self->manifest_path);
        self->manifest_loaded = FALSE;
        return FALSE;
    }

    g_hash_table_remove_all (self->handles);
    self->manifest_loaded = TRUE;
    return TRUE;
}

/*
 * handle_lookup:
 * @kind: 's' (action set), 'd' (digital action) or 'a' (analog action)
 * @steam_name: the Steam name
 *
 * The Steam handle of a set or action, cached; 0 when Steam does not
 * know the name (the manifest lacks it, or is not loaded yet).
 */
static guint64
handle_lookup (LrgSteamInput *self,
               gchar          kind,
               const gchar   *steam_name)
{
    g_autofree gchar *key = NULL;
    ISteamInput *input;
    guint64 *cached;
    guint64 handle;

    key = g_strdup_printf ("%c:%s", kind, steam_name);
    cached = g_hash_table_lookup (self->handles, key);
    if (cached != NULL)
        return *cached;

    input = SteamAPI_SteamInput_v007 ();
    if (input == NULL)
        return 0;

    if (kind == 's')
        handle = SteamAPI_ISteamInput_GetActionSetHandle (input, steam_name);
    else if (kind == 'd')
        handle = SteamAPI_ISteamInput_GetDigitalActionHandle (input, steam_name);
    else
        handle = SteamAPI_ISteamInput_GetAnalogActionHandle (input, steam_name);

    /* Steam answers 0 until the manifest is in; do not cache that */
    if (handle != 0)
        g_hash_table_insert (self->handles, g_steal_pointer (&key), g_memdup2 (&handle, sizeof (handle)));

    return handle;
}

#endif /* LRG_ENABLE_STEAM */

gboolean
lrg_steam_input_start (LrgSteamInput  *self,
                       GError        **error)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    if (self->running)
        return TRUE;

#ifdef LRG_ENABLE_STEAM
    {
        ISteamInput *input;

        /* chunk 1: the client must be up */
        if (!lrg_steam_service_is_available (LRG_STEAM_SERVICE (self->client)))
        {
            g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
                                 "the Steam client is not initialised");
            return FALSE;
        }

        /* chunk 2: Steam Input, pumped by SteamAPI_RunCallbacks() */
        input = SteamAPI_SteamInput_v007 ();
        if (input == NULL || !SteamAPI_ISteamInput_Init (input, false))
        {
            g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                 "ISteamInput::Init failed");
            return FALSE;
        }

        self->running = TRUE;

        /*
         * chunk 3: name the virtual pads after the real controllers.  The
         * resolver holds a weak pointer: dispose stops this object, which
         * removes the resolver first.
         */
        lrg_controller_set_family_resolver (steam_input_resolver, self, NULL);
        self->resolver_installed = TRUE;

        /* chunk 4: a manifest set before starting is loaded now; a failure
         * leaves Steam Input running without actions */
        if (self->manifest_path != NULL)
        {
            g_autoptr(GError) local = NULL;

            if (!load_manifest (self, &local))
                g_warning ("steam input: %s", local->message);
        }

        return TRUE;
    }
#else
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                         "libregnum was built without Steam support (STEAM=0)");
    return FALSE;
#endif
}

void
lrg_steam_input_stop (LrgSteamInput *self)
{
    g_return_if_fail (LRG_IS_STEAM_INPUT (self));

#ifdef LRG_ENABLE_STEAM
    /* remove the resolver only if it is still ours */
    if (self->resolver_installed)
        lrg_controller_clear_family_resolver (steam_input_resolver, self);
#endif
    self->resolver_installed = FALSE;

    if (!self->running)
        return;

#ifdef LRG_ENABLE_STEAM
    {
        ISteamInput *input;

        input = SteamAPI_SteamInput_v007 ();
        if (input != NULL)
            SteamAPI_ISteamInput_Shutdown (input);
    }
#endif

    self->running = FALSE;
    self->manifest_loaded = FALSE;
    g_hash_table_remove_all (self->handles);
}

gboolean
lrg_steam_input_is_running (LrgSteamInput *self)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);

    return self->running;
}

gint
lrg_steam_input_get_controller_count (LrgSteamInput *self)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), 0);

#ifdef LRG_ENABLE_STEAM
    {
        InputHandle_t handles[LRG_STEAM_INPUT_MAX_COUNT];
        ISteamInput *input;

        if (!self->running)
            return 0;

        input = SteamAPI_SteamInput_v007 ();
        if (input == NULL)
            return 0;

        return SteamAPI_ISteamInput_GetConnectedControllers (input, handles);
    }
#else
    return 0;
#endif
}

LrgControllerFamily
lrg_steam_input_get_family (LrgSteamInput *self,
                            gint           gamepad)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), LRG_CONTROLLER_FAMILY_UNKNOWN);

#ifdef LRG_ENABLE_STEAM
    {
        InputHandle_t handle;

        handle = handle_for (self, gamepad);
        if (handle == 0)
            return LRG_CONTROLLER_FAMILY_UNKNOWN;

        return lrg_steam_input_family_from_type (
            (gint)SteamAPI_ISteamInput_GetInputTypeForHandle (SteamAPI_SteamInput_v007 (), handle));
    }
#else
    return LRG_CONTROLLER_FAMILY_UNKNOWN;
#endif
}

/*
 * lrg_steam_input_get_motion:
 *
 * Steam's axes are the ones LrgControllerMotion documents (X right, Y
 * forward, Z up through the sticks; rotVelX pitch, rotVelY roll, rotVelZ
 * yaw), so only the scale changes: SHRT_MAX is 2000 degrees per second
 * and 2 g.
 */
gboolean
lrg_steam_input_get_motion (LrgSteamInput       *self,
                            gint                 gamepad,
                            LrgControllerMotion *motion)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);
    g_return_val_if_fail (motion != NULL, FALSE);

    memset (motion, 0, sizeof (LrgControllerMotion));

#ifdef LRG_ENABLE_STEAM
    {
        InputMotionData_t data;
        InputHandle_t handle;

        handle = handle_for (self, gamepad);
        if (handle == 0)
            return FALSE;

        data = SteamAPI_ISteamInput_GetMotionData (SteamAPI_SteamInput_v007 (), handle);
        motion->gyro_x = data.rotVelX * STEAM_GYRO_FULL_SCALE_DPS / STEAM_SHRT_MAX;
        motion->gyro_y = data.rotVelY * STEAM_GYRO_FULL_SCALE_DPS / STEAM_SHRT_MAX;
        motion->gyro_z = data.rotVelZ * STEAM_GYRO_FULL_SCALE_DPS / STEAM_SHRT_MAX;
        motion->accel_x = data.posAccelX * STEAM_ACCEL_FULL_SCALE_G / STEAM_SHRT_MAX;
        motion->accel_y = data.posAccelY * STEAM_ACCEL_FULL_SCALE_G / STEAM_SHRT_MAX;
        motion->accel_z = data.posAccelZ * STEAM_ACCEL_FULL_SCALE_G / STEAM_SHRT_MAX;
        motion->timestamp_us = g_get_monotonic_time ();

        return TRUE;
    }
#else
    return FALSE;
#endif
}

gboolean
lrg_steam_input_trigger_vibration (LrgSteamInput *self,
                                   gint           gamepad,
                                   gdouble        left,
                                   gdouble        right)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);

#ifdef LRG_ENABLE_STEAM
    {
        InputHandle_t handle;

        handle = handle_for (self, gamepad);
        if (handle == 0)
            return FALSE;

        left = CLAMP (left, 0.0, 1.0);
        right = CLAMP (right, 0.0, 1.0);
        SteamAPI_ISteamInput_TriggerVibration (SteamAPI_SteamInput_v007 (), handle,
                                               (unsigned short)(left * 65535.0),
                                               (unsigned short)(right * 65535.0));
        return TRUE;
    }
#else
    return FALSE;
#endif
}

/* ==========================================================================
 * In-Game Actions
 * ========================================================================== */

/*
 * lrg_steam_input_set_manifest:
 *
 * Chunks: write the files; keep the manifest; load it now when Steam
 * Input runs (else at start).
 */
gboolean
lrg_steam_input_set_manifest (LrgSteamInput          *self,
                              LrgSteamInputManifest  *manifest,
                              const gchar            *directory,
                              GError                **error)
{
    g_autofree gchar *path = NULL;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);
    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (manifest), FALSE);
    g_return_val_if_fail (directory != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    /* chunk 1: the files */
    path = lrg_steam_input_manifest_write (manifest, directory, error);
    if (path == NULL)
        return FALSE;

    /* chunk 2: keep it */
    g_set_object (&self->manifest, manifest);
    g_free (self->manifest_path);
    self->manifest_path = g_steal_pointer (&path);
    self->manifest_loaded = FALSE;
    g_hash_table_remove_all (self->handles);

    /* chunk 3: Steam reads it now, or at start */
#ifdef LRG_ENABLE_STEAM
    if (self->running)
        return load_manifest (self, error);
#endif

    return TRUE;
}

LrgSteamInputManifest *
lrg_steam_input_get_manifest (LrgSteamInput *self)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), NULL);

    return self->manifest;
}

const gchar *
lrg_steam_input_get_manifest_path (LrgSteamInput *self)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), NULL);

    return self->manifest_path;
}

gboolean
lrg_steam_input_activate_action_set (LrgSteamInput *self,
                                     gint           gamepad,
                                     const gchar   *set_name)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);

#ifdef LRG_ENABLE_STEAM
    {
        const gchar *steam_name;
        InputHandle_t handle;
        guint64 set_handle;

        if (!self->running || !self->manifest_loaded || self->manifest == NULL)
            return FALSE;

        steam_name = lrg_steam_input_manifest_get_steam_name (self->manifest, set_name, NULL);
        if (steam_name == NULL)
            return FALSE;

        set_handle = handle_lookup (self, 's', steam_name);
        if (set_handle == 0)
            return FALSE;

        /* -1: every controller */
        handle = gamepad < 0 ? LRG_STEAM_INPUT_HANDLE_ALL_CONTROLLERS : handle_for (self, gamepad);
        if (handle == 0)
            return FALSE;

        SteamAPI_ISteamInput_ActivateActionSet (SteamAPI_SteamInput_v007 (), handle, set_handle);
        return TRUE;
    }
#else
    return FALSE;
#endif
}

gboolean
lrg_steam_input_is_action_down (LrgSteamInput *self,
                                gint           gamepad,
                                const gchar   *set_name,
                                const gchar   *action_name)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);

#ifdef LRG_ENABLE_STEAM
    {
        InputDigitalActionData_t data;
        const gchar *steam_name;
        InputHandle_t handle;
        guint64 action;

        if (!self->manifest_loaded || self->manifest == NULL ||
            lrg_steam_input_manifest_get_action_kind (self->manifest, set_name, action_name) !=
                LRG_STEAM_INPUT_ACTION_KIND_BUTTON)
            return FALSE;

        handle = handle_for (self, gamepad);
        steam_name = lrg_steam_input_manifest_get_steam_name (self->manifest, set_name, action_name);
        action = handle_lookup (self, 'd', steam_name);
        if (handle == 0 || action == 0)
            return FALSE;

        data = SteamAPI_ISteamInput_GetDigitalActionData (SteamAPI_SteamInput_v007 (), handle, action);
        return data.bActive && data.bState;
    }
#else
    return FALSE;
#endif
}

gboolean
lrg_steam_input_get_analog_action (LrgSteamInput *self,
                                   gint           gamepad,
                                   const gchar   *set_name,
                                   const gchar   *action_name,
                                   gfloat        *x,
                                   gfloat        *y)
{
    if (x != NULL)
        *x = 0.0f;
    if (y != NULL)
        *y = 0.0f;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT (self), FALSE);

#ifdef LRG_ENABLE_STEAM
    {
        InputAnalogActionData_t data;
        LrgSteamInputActionKind kind;
        const gchar *steam_name;
        InputHandle_t handle;
        guint64 action;

        if (!self->manifest_loaded || self->manifest == NULL)
            return FALSE;

        kind = lrg_steam_input_manifest_get_action_kind (self->manifest, set_name, action_name);
        if (kind != LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER && kind != LRG_STEAM_INPUT_ACTION_KIND_STICK)
            return FALSE;

        handle = handle_for (self, gamepad);
        steam_name = lrg_steam_input_manifest_get_steam_name (self->manifest, set_name, action_name);
        action = handle_lookup (self, 'a', steam_name);
        if (handle == 0 || action == 0)
            return FALSE;

        data = SteamAPI_ISteamInput_GetAnalogActionData (SteamAPI_SteamInput_v007 (), handle, action);
        if (!data.bActive)
            return FALSE;

        if (x != NULL)
            *x = data.x;
        if (y != NULL)
            *y = data.y;
        return TRUE;
    }
#else
    return FALSE;
#endif
}
