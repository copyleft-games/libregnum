/* lrg-steam-input-source.c - Steam Input actions as an LrgInput
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Two layers of state: the action states (per gamepad, by set and action
 * name), read from Steam or set by hand; and the frame they are turned
 * into at each poll (gamepad buttons and axes, keys, mouse buttons, mouse
 * delta), which the LrgInput queries answer from, with the previous
 * frame kept for pressed/released edges.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-steam-input-source.h"
#include "../input/lrg-input-action.h"
#include "../input/lrg-input-binding.h"

#define N_PADS     (4)
#define N_AXES     (6)        /* GrlGamepadAxis LEFT_X .. RIGHT_TRIGGER */

/* one action's state */
typedef struct
{
    gboolean down;
    gfloat   x;
    gfloat   y;
} ActionState;

/* what one gamepad shows this frame */
typedef struct
{
    guint32 buttons;          /* bit n: GrlGamepadButton n held */
    guint32 prev_buttons;
    gfloat  axes[N_AXES];
    gboolean connected;       /* any action of this pad has state */
} PadFrame;

struct _LrgSteamInputSource
{
    LrgInput       parent_instance;

    LrgSteamInput *steam_input;          /* owned */
    GHashTable    *actions[N_PADS];      /* "set\x1faction" -> ActionState */

    PadFrame       pads[N_PADS];
    GHashTable    *keys;                 /* GrlKey held this frame */
    GHashTable    *prev_keys;
    guint32        mouse;                /* bit n: GrlMouseButton n */
    guint32        prev_mouse;
    gfloat         mouse_dx;
    gfloat         mouse_dy;
};

G_DEFINE_FINAL_TYPE (LrgSteamInputSource, lrg_steam_input_source, LRG_TYPE_INPUT)

static gchar *
action_key (const gchar *set_name,
            const gchar *action_name)
{
    return g_strconcat (set_name, "\x1f", action_name, NULL);
}

/* ==========================================================================
 * Frame building
 * ========================================================================== */

/*
 * push_axis:
 *
 * Keeps the value of larger magnitude on a stick axis; on a trigger axis
 * (resting at -1) the more pulled value.
 */
static void
push_axis (PadFrame       *pad,
           GrlGamepadAxis  axis,
           gfloat          value)
{
    if ((gint)axis < 0 || (gint)axis >= N_AXES)
        return;

    if (axis == GRL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == GRL_GAMEPAD_AXIS_RIGHT_TRIGGER)
        pad->axes[axis] = MAX (pad->axes[axis], value);
    else if (fabsf (value) > fabsf (pad->axes[axis]))
        pad->axes[axis] = value;
}

/*
 * apply_digital:
 *
 * A held digital action holds every binding of the map's action: gamepad
 * buttons and stick directions on @pad, keys and mouse buttons.
 */
static void
apply_digital (LrgSteamInputSource *self,
               PadFrame            *pad,
               LrgInputAction      *action)
{
    guint n;
    guint i;

    n = lrg_input_action_get_binding_count (action);
    for (i = 0; i < n; i++)
    {
        const LrgInputBinding *binding = lrg_input_action_get_binding (action, i);

        switch (lrg_input_binding_get_binding_type (binding))
        {
        case LRG_INPUT_BINDING_GAMEPAD_BUTTON:
            {
                gint button = (gint)lrg_input_binding_get_gamepad_button (binding);

                if (button > 0 && button < 32)
                    pad->buttons |= 1u << button;
            }
            break;
        case LRG_INPUT_BINDING_GAMEPAD_AXIS:
            push_axis (pad, lrg_input_binding_get_gamepad_axis (binding),
                       lrg_input_binding_get_positive (binding) ? 1.0f : -1.0f);
            break;
        case LRG_INPUT_BINDING_KEYBOARD:
            g_hash_table_add (self->keys, GINT_TO_POINTER (lrg_input_binding_get_key (binding)));
            break;
        case LRG_INPUT_BINDING_MOUSE_BUTTON:
            {
                gint button = (gint)lrg_input_binding_get_mouse_button (binding);

                if (button >= 0 && button < 32)
                    self->mouse |= 1u << button;
            }
            break;
        default:
            break;
        }
    }
}

/* an analog trigger action: its trigger axes, -1 released .. 1 pulled */
static void
apply_trigger (PadFrame       *pad,
               LrgInputAction *action,
               gfloat          value)
{
    guint n;
    guint i;

    value = CLAMP (value, 0.0f, 1.0f);
    n = lrg_input_action_get_binding_count (action);
    for (i = 0; i < n; i++)
    {
        const LrgInputBinding *binding = lrg_input_action_get_binding (action, i);
        GrlGamepadAxis axis;

        if (lrg_input_binding_get_binding_type (binding) != LRG_INPUT_BINDING_GAMEPAD_AXIS)
            continue;
        axis = lrg_input_binding_get_gamepad_axis (binding);
        if (axis == GRL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == GRL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            push_axis (pad, axis, value * 2.0f - 1.0f);
    }
}

/*
 * rebuild_frame:
 *
 * Keeps the last frame's buttons, keys and mouse buttons for the edges,
 * then turns every pad's action states into the new frame.
 */
static void
rebuild_frame (LrgSteamInputSource *self)
{
    LrgSteamInputManifest *manifest;
    GHashTable *swap;
    gint p;

    /* chunk 1: the previous frame */
    swap = self->prev_keys;
    self->prev_keys = self->keys;
    self->keys = swap;
    g_hash_table_remove_all (self->keys);
    self->prev_mouse = self->mouse;
    self->mouse = 0;
    self->mouse_dx = 0.0f;
    self->mouse_dy = 0.0f;

    manifest = lrg_steam_input_get_manifest (self->steam_input);

    /* chunk 2: each pad's actions */
    for (p = 0; p < N_PADS; p++)
    {
        PadFrame *pad = &self->pads[p];
        GHashTableIter iter;
        gpointer key;
        gpointer value;
        gint a;

        pad->prev_buttons = pad->buttons;
        pad->buttons = 0;
        for (a = 0; a < N_AXES; a++)
            pad->axes[a] = 0.0f;
        /* triggers rest at -1 when nothing reports them */
        pad->axes[GRL_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
        pad->axes[GRL_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
        pad->connected = g_hash_table_size (self->actions[p]) > 0;

        if (manifest == NULL)
            continue;

        g_hash_table_iter_init (&iter, self->actions[p]);
        while (g_hash_table_iter_next (&iter, &key, &value))
        {
            g_auto(GStrv) parts = g_strsplit (key, "\x1f", 2);
            ActionState *state = value;
            LrgSteamInputActionKind kind;
            LrgInputMap *map;
            LrgInputAction *action;

            kind = lrg_steam_input_manifest_get_action_kind (manifest, parts[0], parts[1]);
            if (kind == LRG_STEAM_INPUT_ACTION_KIND_STICK)
            {
                gboolean left;

                left = lrg_steam_input_manifest_get_stick (manifest, parts[0], parts[1]) ==
                       LRG_CONTROLLER_CONTROL_LEFT_STICK;

                /* look: a mouse delta (y flipped to the mouse's down-
                 * positive); movement: the stick, y flipped to raylib's
                 * down-positive */
                if (lrg_steam_input_manifest_get_stick_mode (manifest, parts[0], parts[1]) ==
                    LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE)
                {
                    self->mouse_dx += state->x;
                    self->mouse_dy -= state->y;
                }
                else
                {
                    push_axis (pad, left ? GRL_GAMEPAD_AXIS_LEFT_X : GRL_GAMEPAD_AXIS_RIGHT_X, state->x);
                    push_axis (pad, left ? GRL_GAMEPAD_AXIS_LEFT_Y : GRL_GAMEPAD_AXIS_RIGHT_Y, -state->y);
                }
                continue;
            }

            map = lrg_steam_input_manifest_get_map (manifest, parts[0]);
            action = map != NULL ? lrg_input_map_get_action (map, parts[1]) : NULL;
            if (action == NULL)
                continue;

            if (kind == LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER)
                apply_trigger (pad, action, state->x);
            else if (state->down)
                apply_digital (self, pad, action);
        }
    }
}

/* ==========================================================================
 * Reading Steam
 * ========================================================================== */

/*
 * read_steam:
 *
 * While Steam Input runs with a manifest, every action of every set is
 * read for every pad Steam has, replacing the states set by hand.
 */
static void
read_steam (LrgSteamInputSource *self)
{
    LrgSteamInputManifest *manifest;
    g_auto(GStrv) sets = NULL;
    gint p;
    guint s;

    manifest = lrg_steam_input_get_manifest (self->steam_input);
    if (!lrg_steam_input_is_running (self->steam_input) || manifest == NULL)
        return;

    sets = lrg_steam_input_manifest_get_set_names (manifest);
    for (p = 0; p < N_PADS; p++)
    {
        g_hash_table_remove_all (self->actions[p]);
        if (lrg_steam_input_get_family (self->steam_input, p) == LRG_CONTROLLER_FAMILY_UNKNOWN)
            continue;

        for (s = 0; sets[s] != NULL; s++)
        {
            g_auto(GStrv) actions = lrg_steam_input_manifest_get_action_names (manifest, sets[s]);
            guint a;

            for (a = 0; actions != NULL && actions[a] != NULL; a++)
            {
                ActionState state;

                memset (&state, 0, sizeof (state));
                if (lrg_steam_input_manifest_get_action_kind (manifest, sets[s], actions[a]) ==
                    LRG_STEAM_INPUT_ACTION_KIND_BUTTON)
                    state.down = lrg_steam_input_is_action_down (self->steam_input, p, sets[s], actions[a]);
                else
                    lrg_steam_input_get_analog_action (self->steam_input, p, sets[s], actions[a],
                                                       &state.x, &state.y);

                g_hash_table_insert (self->actions[p], action_key (sets[s], actions[a]),
                                     g_memdup2 (&state, sizeof (state)));
            }
        }
    }
}

/* ==========================================================================
 * LrgInput vfuncs
 * ========================================================================== */

static void
source_poll (LrgInput *input)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    read_steam (self);
    rebuild_frame (self);
}

static gboolean
source_is_key_pressed (LrgInput *input,
                       GrlKey    key)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    return g_hash_table_contains (self->keys, GINT_TO_POINTER (key)) &&
           !g_hash_table_contains (self->prev_keys, GINT_TO_POINTER (key));
}

static gboolean
source_is_key_down (LrgInput *input,
                    GrlKey    key)
{
    return g_hash_table_contains (LRG_STEAM_INPUT_SOURCE (input)->keys, GINT_TO_POINTER (key));
}

static gboolean
source_is_key_released (LrgInput *input,
                        GrlKey    key)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    return !g_hash_table_contains (self->keys, GINT_TO_POINTER (key)) &&
           g_hash_table_contains (self->prev_keys, GINT_TO_POINTER (key));
}

/* bit @n of a 32-bit mask, FALSE out of range */
static gboolean
bit_set (guint32 mask,
         gint    n)
{
    return n >= 0 && n < 32 && (mask & (1u << n)) != 0;
}

static gboolean
source_is_mouse_button_pressed (LrgInput       *input,
                                GrlMouseButton  button)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    return bit_set (self->mouse, button) && !bit_set (self->prev_mouse, button);
}

static gboolean
source_is_mouse_button_down (LrgInput       *input,
                             GrlMouseButton  button)
{
    return bit_set (LRG_STEAM_INPUT_SOURCE (input)->mouse, button);
}

static gboolean
source_is_mouse_button_released (LrgInput       *input,
                                 GrlMouseButton  button)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    return !bit_set (self->mouse, button) && bit_set (self->prev_mouse, button);
}

static void
source_get_mouse_delta (LrgInput *input,
                        gfloat   *dx,
                        gfloat   *dy)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (input);

    if (dx != NULL)
        *dx = self->mouse_dx;
    if (dy != NULL)
        *dy = self->mouse_dy;
}

/* the frame of pad @gamepad, NULL out of range */
static PadFrame *
pad_frame (LrgSteamInputSource *self,
           gint                 gamepad)
{
    if (gamepad < 0 || gamepad >= N_PADS)
        return NULL;

    return &self->pads[gamepad];
}

static gboolean
source_is_gamepad_available (LrgInput *input,
                             gint      gamepad)
{
    PadFrame *pad = pad_frame (LRG_STEAM_INPUT_SOURCE (input), gamepad);

    return pad != NULL && pad->connected;
}

static gboolean
source_is_gamepad_button_pressed (LrgInput         *input,
                                  gint              gamepad,
                                  GrlGamepadButton  button)
{
    PadFrame *pad = pad_frame (LRG_STEAM_INPUT_SOURCE (input), gamepad);

    return pad != NULL && bit_set (pad->buttons, button) && !bit_set (pad->prev_buttons, button);
}

static gboolean
source_is_gamepad_button_down (LrgInput         *input,
                               gint              gamepad,
                               GrlGamepadButton  button)
{
    PadFrame *pad = pad_frame (LRG_STEAM_INPUT_SOURCE (input), gamepad);

    return pad != NULL && bit_set (pad->buttons, button);
}

static gboolean
source_is_gamepad_button_released (LrgInput         *input,
                                   gint              gamepad,
                                   GrlGamepadButton  button)
{
    PadFrame *pad = pad_frame (LRG_STEAM_INPUT_SOURCE (input), gamepad);

    return pad != NULL && !bit_set (pad->buttons, button) && bit_set (pad->prev_buttons, button);
}

static gfloat
source_get_gamepad_axis (LrgInput       *input,
                         gint            gamepad,
                         GrlGamepadAxis  axis)
{
    PadFrame *pad = pad_frame (LRG_STEAM_INPUT_SOURCE (input), gamepad);

    if (pad == NULL || (gint)axis < 0 || (gint)axis >= N_AXES)
        return 0.0f;

    return pad->axes[axis];
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_steam_input_source_finalize (GObject *object)
{
    LrgSteamInputSource *self = LRG_STEAM_INPUT_SOURCE (object);
    gint p;

    g_clear_object (&self->steam_input);
    for (p = 0; p < N_PADS; p++)
        g_clear_pointer (&self->actions[p], g_hash_table_unref);
    g_clear_pointer (&self->keys, g_hash_table_unref);
    g_clear_pointer (&self->prev_keys, g_hash_table_unref);

    G_OBJECT_CLASS (lrg_steam_input_source_parent_class)->finalize (object);
}

static void
lrg_steam_input_source_class_init (LrgSteamInputSourceClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    LrgInputClass *input_class = LRG_INPUT_CLASS (klass);

    object_class->finalize = lrg_steam_input_source_finalize;

    input_class->poll = source_poll;
    input_class->is_key_pressed = source_is_key_pressed;
    input_class->is_key_down = source_is_key_down;
    input_class->is_key_released = source_is_key_released;
    input_class->is_mouse_button_pressed = source_is_mouse_button_pressed;
    input_class->is_mouse_button_down = source_is_mouse_button_down;
    input_class->is_mouse_button_released = source_is_mouse_button_released;
    input_class->get_mouse_delta = source_get_mouse_delta;
    input_class->is_gamepad_available = source_is_gamepad_available;
    input_class->is_gamepad_button_pressed = source_is_gamepad_button_pressed;
    input_class->is_gamepad_button_down = source_is_gamepad_button_down;
    input_class->is_gamepad_button_released = source_is_gamepad_button_released;
    input_class->get_gamepad_axis = source_get_gamepad_axis;
}

static void
lrg_steam_input_source_init (LrgSteamInputSource *self)
{
    gint p;

    for (p = 0; p < N_PADS; p++)
    {
        self->actions[p] = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
        self->pads[p].axes[GRL_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
        self->pads[p].axes[GRL_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
    }
    self->keys = g_hash_table_new (g_direct_hash, g_direct_equal);
    self->prev_keys = g_hash_table_new (g_direct_hash, g_direct_equal);
}

LrgInput *
lrg_steam_input_source_new (LrgSteamInput *steam_input)
{
    LrgSteamInputSource *self;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT (steam_input), NULL);

    self = g_object_new (LRG_TYPE_STEAM_INPUT_SOURCE, "name", "Steam Input", NULL);
    self->steam_input = g_object_ref (steam_input);

    return LRG_INPUT (self);
}

gboolean
lrg_steam_input_source_set_action (LrgSteamInputSource *self,
                                   gint                 gamepad,
                                   const gchar         *set_name,
                                   const gchar         *action_name,
                                   gboolean             down,
                                   gfloat               x,
                                   gfloat               y)
{
    LrgSteamInputManifest *manifest;
    ActionState state;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_SOURCE (self), FALSE);

    manifest = lrg_steam_input_get_manifest (self->steam_input);
    if (gamepad < 0 || gamepad >= N_PADS || manifest == NULL ||
        lrg_steam_input_manifest_get_action_kind (manifest, set_name, action_name) ==
            LRG_STEAM_INPUT_ACTION_KIND_NONE)
        return FALSE;

    state.down = !!down;
    state.x = x;
    state.y = y;
    g_hash_table_insert (self->actions[gamepad], action_key (set_name, action_name),
                         g_memdup2 (&state, sizeof (state)));

    return TRUE;
}

void
lrg_steam_input_source_clear (LrgSteamInputSource *self)
{
    gint p;

    g_return_if_fail (LRG_IS_STEAM_INPUT_SOURCE (self));

    for (p = 0; p < N_PADS; p++)
        g_hash_table_remove_all (self->actions[p]);
}
