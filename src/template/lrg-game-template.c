/* lrg-game-template.c - Base game template implementation
 *
 * Copyright 2025 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include "../config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_TEMPLATE

#include "lrg-game-template.h"
#include "lrg-game-template-private.h"
#include "../core/lrg-timer-manager.h"
#include "../lrg-log.h"
#include "../core/lrg-engine.h"
#include "../core/lrg-platform.h"
#include "../gamestate/lrg-game-state.h"
#include "../gamestate/lrg-game-state-manager.h"
#include "../input/lrg-input-map.h"
#include "../input/lrg-input-manager.h"
#include "../core/lrg-event-bus.h"
#include "../settings/lrg-settings.h"
#include "../ui/lrg-theme.h"
#include "../audio/lrg-audio-manager.h"
#include "../audio/lrg-sound-bank.h"
#include "../postprocess/effects/lrg-screen-shake.h"
#include "../graphics/lrg-grl-window.h"
#include "../graphics/lrg-window.h"
#include "../gamemodule/lrg-configurable.h"
#include "../gamemodule/lrg-game-host.h"
#include "../gamemodule/lrg-standalone-host.h"
#include "../gamemodule/lrg-headless-host.h"
#include "../input/lrg-input-action.h"
#include "../replay/lrg-simulation.h"
#include "../replay/lrg-replay.h"
#include <string.h>

#include <graylib.h>
#include <math.h>

/* Property IDs */
enum
{
    PROP_0,

    /* Window properties */
    PROP_TITLE,
    PROP_WINDOW_WIDTH,
    PROP_WINDOW_HEIGHT,
    PROP_MIN_WIDTH,
    PROP_MIN_HEIGHT,
    PROP_FULLSCREEN_MODE,
    PROP_VSYNC,
    PROP_TARGET_FPS,
    PROP_ALLOW_RESIZE,
    PROP_ALLOW_ALT_ENTER,
    PROP_MAX_FRAMES_IN_FLIGHT,

    /* Frame timing */
    PROP_USE_FIXED_TIMESTEP,
    PROP_FIXED_TIMESTEP,
    PROP_MAX_FRAME_TIME,
    PROP_MAX_UPDATES_PER_FRAME,
    PROP_STEPS_PER_FRAME,
    PROP_SNAP_FRAME_DELTA,
    PROP_INTERPOLATE,

    /* Application */
    PROP_APP_ID,
    PROP_ENABLE_SETTINGS,
    PROP_ENABLE_CRASH_REPORTER,
    PROP_ENABLE_AUTO_SAVE,
    PROP_AUTO_SAVE_INTERVAL,
    PROP_USE_ATOMIC_SAVES,

    /* Focus handling */
    PROP_PAUSE_ON_FOCUS_LOSS,
    PROP_DUCK_AUDIO_ON_FOCUS_LOSS,
    PROP_FOCUS_LOSS_DUCK_FACTOR,
    PROP_PAUSE_ON_CONTROLLER_DISCONNECT,

    /* Debug */
    PROP_ENABLE_DEBUG_OVERLAY,
    PROP_ENABLE_DEBUG_CONSOLE,
    PROP_LOG_FRAME_DROPS,

    /* Error handling */
    PROP_SHOW_ERROR_SCREEN_ON_CRASH,
    PROP_ERROR_SCREEN_ALLOW_RETRY,

    /* Theming */
    PROP_BACKGROUND_COLOR,
    PROP_BASE_FONT_PATH,
    PROP_UI_FONT_SIZE,
    PROP_THEME,

    /* Input buffering */
    PROP_ENABLE_INPUT_BUFFERING,
    PROP_INPUT_BUFFER_FRAMES,

    /* Deterministic simulation */
    PROP_DETERMINISTIC,
    PROP_SIMULATION_SEED,
    PROP_CHECKSUM_INTERVAL,

    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Signal IDs */
enum
{
    SIGNAL_WINDOW_SIZE_CHANGED,
    SIGNAL_ARGS_APPLIED,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_game_template_configurable_init (LrgConfigurableInterface *iface);

G_DEFINE_TYPE_WITH_CODE (LrgGameTemplate, lrg_game_template, G_TYPE_OBJECT,
                         G_ADD_PRIVATE (LrgGameTemplate)
                         G_IMPLEMENT_INTERFACE (LRG_TYPE_CONFIGURABLE,
                                                lrg_game_template_configurable_init))

/* ========================================================================== */
/* Error Quark                                                                */
/* ========================================================================== */

GQuark
lrg_template_error_quark (void)
{
    return g_quark_from_static_string ("lrg-template-error-quark");
}

/* ========================================================================== */
/* Deferred State Operations                                                  */
/* ========================================================================== */

LrgDeferredStateOp *
lrg_deferred_state_op_new (LrgStateOpType  op_type,
                           LrgGameState   *state)
{
    LrgDeferredStateOp *op;

    op = g_new0 (LrgDeferredStateOp, 1);
    op->op_type = op_type;
    op->state = (state != NULL) ? g_object_ref (state) : NULL;

    return op;
}

void
lrg_deferred_state_op_free (LrgDeferredStateOp *op)
{
    if (op == NULL)
        return;

    g_clear_object (&op->state);
    g_free (op);
}

/* ========================================================================== */
/* Private Helper Functions                                                   */
/* ========================================================================== */

static void
template_process_deferred_ops (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    guint i;

    priv = lrg_game_template_get_instance_private (self);

    if (priv->deferred_state_ops == NULL ||
        priv->deferred_state_ops->len == 0)
        return;

    for (i = 0; i < priv->deferred_state_ops->len; i++)
    {
        LrgDeferredStateOp *op;

        op = g_ptr_array_index (priv->deferred_state_ops, i);

        switch (op->op_type)
        {
        case LRG_STATE_OP_PUSH:
            lrg_game_state_manager_push (priv->state_manager, op->state);
            op->state = NULL; /* Manager took ownership */
            break;

        case LRG_STATE_OP_POP:
            lrg_game_state_manager_pop (priv->state_manager);
            break;

        case LRG_STATE_OP_REPLACE:
            lrg_game_state_manager_replace (priv->state_manager, op->state);
            op->state = NULL; /* Manager took ownership */
            break;
        }
    }

    g_ptr_array_set_size (priv->deferred_state_ops, 0);
}

static void
template_safe_state_update (LrgGameTemplate *self,
                            gdouble          delta)
{
    LrgGameTemplatePrivate *priv;
    LrgGameState *current;
    g_autoptr(GError) error = NULL;

    priv = lrg_game_template_get_instance_private (self);
    current = lrg_game_state_manager_get_current (priv->state_manager);

    if (current == NULL)
        return;

    /* Use safe update if available */
    if (!lrg_game_state_update_safe (current, delta, &error))
    {
        LrgGameTemplateClass *klass;

        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE,
                     "State update failed: %s", error->message);

        /* Push error state if available */
        klass = LRG_GAME_TEMPLATE_GET_CLASS (self);
        if (klass->create_error_state != NULL &&
            priv->show_error_screen_on_crash)
        {
            LrgGameState *error_state;

            error_state = klass->create_error_state (self, error);
            if (error_state != NULL)
            {
                lrg_game_state_manager_push (priv->state_manager, error_state);
            }
        }
    }
}

static void
template_check_gamepad_state (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;
    gboolean was_connected;

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    was_connected = priv->gamepad_connected;
    priv->gamepad_connected = grl_input_is_gamepad_available (0);

    if (was_connected && !priv->gamepad_connected)
    {
        /* Controller disconnected */
        if (klass->on_controller_disconnected != NULL)
            klass->on_controller_disconnected (self, 0);

        if (priv->pause_on_controller_disconnect)
        {
            LrgGameState *disconnect_state;

            if (klass->create_controller_disconnect_state != NULL)
            {
                disconnect_state = klass->create_controller_disconnect_state (self);
                if (disconnect_state != NULL)
                {
                    lrg_game_state_manager_push (priv->state_manager, disconnect_state);
                }
            }
        }
    }
    else if (!was_connected && priv->gamepad_connected)
    {
        /* Controller connected */
        if (klass->on_controller_connected != NULL)
            klass->on_controller_connected (self, 0);
    }
}

static void
template_check_focus_state (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;
    GrlWindow *raw_window;
    gboolean is_focused;

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    if (priv->window == NULL)
        return;

    raw_window = lrg_grl_window_get_grl_window (LRG_GRL_WINDOW (priv->window));
    is_focused = grl_window_is_focused (raw_window);

    if (priv->has_focus && !is_focused)
    {
        /* Lost focus */
        priv->has_focus = FALSE;

        if (klass->on_focus_lost != NULL)
            klass->on_focus_lost (self);

        /* Duck audio if configured */
        if (priv->duck_audio_on_focus_loss)
        {
            LrgAudioManager *audio;

            audio = lrg_audio_manager_get_default ();

            priv->saved_sfx_volume = lrg_audio_manager_get_sfx_volume (audio);
            priv->saved_music_volume = lrg_audio_manager_get_music_volume (audio);

            lrg_audio_manager_set_sfx_volume (audio,
                priv->saved_sfx_volume * priv->focus_loss_duck_factor);
            lrg_audio_manager_set_music_volume (audio,
                priv->saved_music_volume * priv->focus_loss_duck_factor);
        }

        /* Auto-pause if configured */
        if (priv->pause_on_focus_loss && !priv->is_paused)
        {
            lrg_game_template_pause (self);
        }
    }
    else if (!priv->has_focus && is_focused)
    {
        /* Gained focus */
        priv->has_focus = TRUE;

        if (klass->on_focus_gained != NULL)
            klass->on_focus_gained (self);

        /* Restore audio if ducked */
        if (priv->duck_audio_on_focus_loss)
        {
            LrgAudioManager *audio;

            audio = lrg_audio_manager_get_default ();

            lrg_audio_manager_set_sfx_volume (audio, priv->saved_sfx_volume);
            lrg_audio_manager_set_music_volume (audio, priv->saved_music_volume);
        }
    }
}

static gboolean
template_handle_global_input_default (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    priv = lrg_game_template_get_instance_private (self);

    /* Alt+Enter toggles fullscreen */
    if (priv->allow_alt_enter && priv->window != NULL)
    {
        if (grl_input_is_key_down (GRL_KEY_LEFT_ALT) &&
            grl_input_is_key_pressed (GRL_KEY_ENTER))
        {
            lrg_grl_window_toggle_fullscreen (LRG_GRL_WINDOW (priv->window));
            return TRUE;
        }
    }

    return FALSE;
}

/*
 * lrg_game_template_snap_delta:
 *
 * @delta snapped to the nearest whole number (1..@max_steps) of @step
 * when it is within LRG_FRAME_DELTA_SNAP_TOLERANCE of it; otherwise
 * @delta unchanged.
 */
gdouble
lrg_game_template_snap_delta (gdouble delta,
                              gdouble step,
                              gint    max_steps)
{
    gdouble steps;

    if (step <= 0.0 || delta <= 0.0)
        return delta;

    steps = floor (delta / step + 0.5);
    if (steps >= 1.0 && steps <= (gdouble) MAX (max_steps, 1) &&
        fabs (delta - steps * step) < LRG_FRAME_DELTA_SNAP_TOLERANCE)
        return steps * step;

    return delta;
}

/*
 * lrg_game_template_pace_fps:
 *
 * Walks the fractions of the refresh rate (refresh / 1, / 2, ...) down
 * to the first one at or below the target, and returns that one or
 * the fraction just above it, whichever is nearer (the higher on a tie).
 */
gint
lrg_game_template_pace_fps (gint target_fps,
                            gint refresh_rate)
{
    gint divisor;
    gint above;
    gint below;

    if (target_fps <= 0 || refresh_rate <= 0)
        return target_fps;

    /* the refresh rate itself (or more) is already even pacing */
    if (target_fps >= refresh_rate)
        return refresh_rate;

    /* first fraction at or below the target; the one before is above it.
     * Fractions are rounded up (144 / 5 = 28.8 -> 29): a cap a little
     * faster than n vblanks still waits for the n-th, a slower one would
     * miss it now and then */
    for (divisor = 2; refresh_rate > target_fps * divisor; divisor++)
        ;
    below = (refresh_rate + divisor - 1) / divisor;
    above = (refresh_rate + divisor - 2) / (divisor - 1);

    if (below == target_fps)
        return below;

    return (above - target_fps <= target_fps - below) ? above : below;
}

/*
 * template_run_fixed_step:
 *
 * The body of one fixed step: the fixed_update vfunc, then the state stack
 * at the fixed delta.
 */
static void
template_run_fixed_step (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);
    LrgGameTemplateClass *klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    if (klass->fixed_update != NULL)
        klass->fixed_update (self, priv->fixed_timestep);

    lrg_game_state_manager_update (priv->state_manager, priv->fixed_timestep);
}

/*
 * template_on_simulation_tick:
 *
 * LrgSimulation::tick handler in deterministic mode: the game's fixed step
 * plus the gameplay timers, advanced by exactly one step inside the tick
 * (never by the variable frame delta).
 */
static void
template_on_simulation_tick (LrgSimulation   *simulation,
                             guint64          tick,
                             gdouble          step,
                             LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);

    template_run_fixed_step (self);
    lrg_timer_manager_update (priv->timer_manager, step, step);
}

/*
 * template_latch_presses:
 *
 * Remembers actions pressed this host frame, so a tap that starts and ends
 * between two ticks (a frame that ran no tick) still reaches the next one.
 */
static void
template_latch_presses (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);
    const gchar * const *actions;
    guint i;

    actions = lrg_simulation_get_actions (priv->simulation);
    for (i = 0; actions[i] != NULL; i++)
    {
        LrgInputAction *action = lrg_input_map_get_action (priv->input_map, actions[i]);

        if (action != NULL && lrg_input_action_is_pressed (action))
            priv->input_latch |= G_GUINT64_CONSTANT (1) << i;
    }
}

/*
 * template_simulate_tick:
 *
 * One deterministic tick: the next recorded input during playback, the
 * live input map sampled once otherwise.
 */
static void
template_simulate_tick (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);
    g_autoptr(LrgInputSnapshot) snapshot = NULL;

    if (priv->playback != NULL)
    {
        GError *error = NULL;

        if (priv->playback_finished)
            return;
        if (!lrg_replay_step (priv->playback, priv->simulation, &error))
        {
            priv->playback_finished = TRUE;
            if (error != NULL)
            {
                lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Replay playback stopped: %s",
                             error->message);
                if (priv->replay_error == NULL)
                    priv->replay_error = error;
                else
                    g_error_free (error);
            }
            if (priv->quit_at_replay_end)
                priv->should_quit = TRUE;
        }
        return;
    }

    lrg_input_map_clear_overrides (priv->input_map);
    snapshot = lrg_input_snapshot_capture (priv->input_map,
                                           lrg_simulation_get_actions (priv->simulation));
    lrg_input_snapshot_set_down_mask (snapshot,
                                      lrg_input_snapshot_get_down_mask (snapshot) |
                                      priv->input_latch);
    priv->input_latch = 0;
    lrg_simulation_step (priv->simulation, &snapshot, 1);
}

void
lrg_game_template_update (LrgGameTemplate *self,
                          gdouble          delta)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;
    gdouble raw_delta;
    gdouble slack;
    gint max_updates;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    /* The host supplies the raw delta; clamp it to the configured max. */
    max_updates = priv->max_updates_per_frame;
    raw_delta = delta;
    delta = CLAMP (raw_delta, 0.0, priv->max_frame_time);

    /* Not by the clock: a frame is worth a set number of steps. The slack
     * keeps rounding from leaving a frame one step short. */
    slack = 0.0;
    if (priv->steps_per_frame > 0 && priv->use_fixed_timestep)
    {
        raw_delta = priv->steps_per_frame * priv->fixed_timestep;
        delta = raw_delta;
        max_updates = G_MAXINT;
        slack = priv->fixed_timestep * 1e-6;
    }

    /* Log frame drops if configured */
    if (priv->log_frame_drops && raw_delta > priv->max_frame_time)
    {
        lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
                   "Frame drop: delta %.3f clamped to %.3f",
                   raw_delta, delta);
    }

    /* Snap timing noise away so a display at the step rate gets exactly
     * one fixed update per frame (see LrgGameTemplate:snap-frame-delta) */
    if (priv->use_fixed_timestep && priv->snap_frame_delta && priv->steps_per_frame == 0)
        delta = lrg_game_template_snap_delta (delta, priv->fixed_timestep,
                                              priv->max_updates_per_frame);

    /* Apply time scale (for hit stop) */
    if (priv->hit_stop_remaining > 0)
    {
        priv->hit_stop_remaining -= raw_delta; /* Use real time */
        if (priv->hit_stop_remaining <= 0)
        {
            priv->time_scale = priv->saved_time_scale;
            priv->hit_stop_remaining = 0;
        }
        else
        {
            delta = 0; /* Freeze game time during hit stop */
        }
    }
    else
    {
        delta *= priv->time_scale;
    }

    /* Render interpolation runs only on top of fixed steps; the clock is
     * process-wide, so the running template (re)asserts it every frame */
    grl_interpolation_set_enabled (priv->use_fixed_timestep && priv->interpolate);

    /* Sample once per host frame, before consumers and outside fixed steps;
     * the platform's hooks (Android lifecycle, soft-keyboard text) first. */
    lrg_platform_poll ();
    lrg_input_manager_poll (lrg_input_manager_get_default ());
    template_check_focus_state (self);
    template_check_gamepad_state (self);

    /* Global input (Alt+Enter, etc.) */
    if (klass->handle_global_input != NULL)
        klass->handle_global_input (self);

    /* Live input between ticks: remember presses for the next tick */
    if (priv->simulation != NULL && priv->playback == NULL)
    {
        lrg_input_map_clear_overrides (priv->input_map);
        template_latch_presses (self);
    }

    /* In deterministic mode timers advance inside ticks instead */
    if (priv->simulation == NULL)
        lrg_timer_manager_update (priv->timer_manager,
                                  priv->is_paused ? 0.0 : delta,
                                  MAX (0.0, raw_delta));

    /* Fixed timestep loop */
    if (priv->use_fixed_timestep)
    {
        gint updates;

        priv->accumulator += delta;
        updates = 0;

        while (priv->accumulator >= priv->fixed_timestep - slack &&
               updates < max_updates)
        {
            priv->in_state_transition = TRUE;

            /* Interpolated objects capture their pre-step pose on their
             * first write inside the step */
            grl_interpolation_begin_step ();

            if (priv->simulation == NULL)
                template_run_fixed_step (self);
            else if (priv->is_paused)
                /* Paused: no tick is simulated (pausing never changes the
                 * simulation); only the state stack runs, for the menu */
                lrg_game_state_manager_update (priv->state_manager,
                                               priv->fixed_timestep);
            else
                template_simulate_tick (self);

            priv->in_state_transition = FALSE;
            template_process_deferred_ops (self);

            grl_interpolation_end_step ();

            priv->accumulator = MAX (0.0, priv->accumulator - priv->fixed_timestep);
            updates++;
        }

        /* Prevent spiral of death */
        if (updates >= max_updates)
        {
            lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
                       "Spiral of death prevented: %d updates, resetting accumulator",
                       updates);
            priv->accumulator = 0;
        }

        /* Calculate interpolation alpha for rendering and publish it for
         * draw code (and the camera updates in pre_update below) */
        priv->interpolation_alpha = priv->accumulator / priv->fixed_timestep;
        grl_interpolation_set_alpha ((gfloat) priv->interpolation_alpha);

        /* Variable-rate code reads live input, not the last tick's */
        if (priv->simulation != NULL && priv->playback == NULL)
            lrg_input_map_clear_overrides (priv->input_map);
    }
    else
    {
        /* Variable timestep */
        priv->in_state_transition = TRUE;

        template_safe_state_update (self, delta);

        priv->in_state_transition = FALSE;
        template_process_deferred_ops (self);
    }

    /* Variable timestep hooks */
    if (klass->pre_update != NULL)
        klass->pre_update (self, delta);

    if (klass->post_update != NULL)
        klass->post_update (self, delta);

    /* Update game feel systems */
    if (priv->screen_shake != NULL)
        lrg_screen_shake_update (priv->screen_shake, (gfloat)delta);

    /* Update camera zoom pulse */
    if (priv->camera_zoom_pulse_timer > 0.0f)
    {
        priv->camera_zoom_pulse_timer -= (gfloat)delta;
        if (priv->camera_zoom_pulse_timer <= 0.0f)
        {
            priv->camera_zoom_pulse_timer = 0.0f;
            priv->camera_zoom_pulse_target = priv->camera_zoom_pulse_original;
        }
    }

    /* Auto-save check (post-simulation, independent of rendering cadence) */
    if (priv->enable_auto_save && !priv->is_paused)
    {
        priv->auto_save_timer += delta;

        if (priv->auto_save_timer >= priv->auto_save_interval)
        {
            priv->auto_save_timer = 0;

            if (klass->on_auto_save != NULL)
            {
                g_autoptr(GError) error = NULL;
                gboolean success;

                success = klass->on_auto_save (self, &error);

                if (klass->on_save_completed != NULL)
                    klass->on_save_completed (self, success);
            }
        }
    }

    /* Audio update */
    lrg_audio_manager_update (lrg_audio_manager_get_default ());
}

void
lrg_game_template_render (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    /* The host has already bound (and optionally cleared) the render target;
     * we only issue the game's draw calls here. */
    if (klass->pre_draw != NULL)
        klass->pre_draw (self);

    lrg_game_state_manager_draw (priv->state_manager);

    if (klass->post_draw != NULL)
        klass->post_draw (self);
}

/* ========================================================================== */
/* Default Virtual Method Implementations                                     */
/* ========================================================================== */

static void
lrg_game_template_real_configure (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_pre_startup (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_post_startup (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static gboolean
lrg_game_template_real_apply_args (LrgGameTemplate    *self,
                                   const gchar *const *argv,
                                   GError            **error)
{
    /* Default: accept any arguments as a no-op. Subclasses override to parse. */
    (void) self;
    (void) argv;
    (void) error;
    return TRUE;
}

/* ========================================================================== */
/* LrgConfigurable interface                                                  */
/* ========================================================================== */

static gboolean
lrg_game_template_configurable_apply_args (LrgConfigurable    *configurable,
                                           const gchar *const *argv,
                                           GError            **error)
{
    LrgGameTemplate        *self = LRG_GAME_TEMPLATE (configurable);
    LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);
    LrgGameTemplateClass   *klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    if (klass->apply_args != NULL &&
        !klass->apply_args (self, argv, error))
        return FALSE;

    /* Remember what was applied and notify observers. */
    g_clear_pointer (&priv->applied_args, g_strfreev);
    g_clear_pointer (&priv->record_path, g_free);
    g_clear_pointer (&priv->record_initial_state, g_free);
    g_clear_object (&priv->playback);
    g_clear_error (&priv->replay_error);
    if (priv->simulation != NULL)
    {
        g_clear_signal_handler (&priv->simulation_tick_id, priv->simulation);
        lrg_simulation_release_inputs (priv->simulation);
        g_clear_object (&priv->simulation);
    }
    priv->applied_args = g_strdupv ((gchar **) argv);
    g_signal_emit (self, signals[SIGNAL_ARGS_APPLIED], 0, priv->applied_args);

    return TRUE;
}

static void
lrg_game_template_configurable_init (LrgConfigurableInterface *iface)
{
    iface->apply_args = lrg_game_template_configurable_apply_args;
}

static void
lrg_game_template_real_shutdown (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_pre_update (LrgGameTemplate *self,
                                    gdouble          delta)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_post_update (LrgGameTemplate *self,
                                     gdouble          delta)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_fixed_update (LrgGameTemplate *self,
                                      gdouble          fixed_delta)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_pre_draw (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_post_draw (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static LrgGameState *
lrg_game_template_real_create_initial_state (LrgGameTemplate *self)
{
    /* Default: subclasses must override this */
    lrg_warning (LRG_LOG_DOMAIN_TEMPLATE,
                 "create_initial_state not implemented - no initial state");
    return NULL;
}

static LrgGameState *
lrg_game_template_real_create_pause_state (LrgGameTemplate *self)
{
    /* Default: no pause state */
    return NULL;
}

static LrgGameState *
lrg_game_template_real_create_loading_state (LrgGameTemplate *self)
{
    /* Default: no loading state */
    return NULL;
}

static LrgGameState *
lrg_game_template_real_create_settings_state (LrgGameTemplate *self)
{
    /* Default: no settings state */
    return NULL;
}

static LrgGameState *
lrg_game_template_real_create_error_state (LrgGameTemplate *self,
                                            const GError    *error)
{
    /* Default: no error state */
    return NULL;
}

static LrgGameState *
lrg_game_template_real_create_controller_disconnect_state (LrgGameTemplate *self)
{
    /* Default: no controller disconnect state */
    return NULL;
}

static void
lrg_game_template_real_setup_default_input (LrgGameTemplate *self,
                                             LrgInputMap     *map)
{
    /* Default: no input bindings */
}

static gboolean
lrg_game_template_real_handle_global_input (LrgGameTemplate *self)
{
    return template_handle_global_input_default (self);
}

static void
lrg_game_template_real_on_focus_gained (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_on_focus_lost (LrgGameTemplate *self)
{
    /* Default: do nothing */
}

static void
lrg_game_template_real_on_controller_connected (LrgGameTemplate *self,
                                                 gint             gamepad_id)
{
    lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
               "Controller %d connected", gamepad_id);
}

static void
lrg_game_template_real_on_controller_disconnected (LrgGameTemplate *self,
                                                    gint             gamepad_id)
{
    lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
               "Controller %d disconnected", gamepad_id);
}

static LrgTheme *
lrg_game_template_real_create_theme (LrgGameTemplate *self)
{
    return lrg_theme_get_default ();
}

static gboolean
lrg_game_template_real_on_auto_save (LrgGameTemplate  *self,
                                      GError          **error)
{
    /* Default: do nothing */
    return TRUE;
}

static void
lrg_game_template_real_on_save_completed (LrgGameTemplate *self,
                                           gboolean         success)
{
    if (!success)
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Auto-save failed");
    }
}

static void
lrg_game_template_real_register_types (LrgGameTemplate *self,
                                        LrgRegistry     *registry)
{
    /* Default: no custom types */
}

/* ========================================================================== */
/* GObject Implementation                                                     */
/* ========================================================================== */

static void
lrg_game_template_finalize (GObject *object)
{
    LrgGameTemplate *self;
    LrgGameTemplatePrivate *priv;

    self = LRG_GAME_TEMPLATE (object);
    priv = lrg_game_template_get_instance_private (self);

    /* Free strings */
    g_clear_pointer (&priv->title, g_free);
    g_clear_pointer (&priv->app_id, g_free);
    g_clear_pointer (&priv->base_font_path, g_free);
    g_clear_pointer (&priv->applied_args, g_strfreev);

    /* Replay state: the recording target, the replay being played, a
     * pending playback error and the deterministic simulation */
    g_clear_pointer (&priv->record_path, g_free);
    g_clear_pointer (&priv->record_initial_state, g_free);
    g_clear_object (&priv->playback);
    g_clear_error (&priv->replay_error);
    if (priv->simulation != NULL)
    {
        g_clear_signal_handler (&priv->simulation_tick_id, priv->simulation);
        g_clear_object (&priv->simulation);
    }

    /* Free GBoxed types */
    g_clear_pointer (&priv->background_color, grl_color_free);

    /* Free deferred ops */
    if (priv->deferred_state_ops != NULL)
    {
        g_ptr_array_free (priv->deferred_state_ops, TRUE);
        priv->deferred_state_ops = NULL;
    }

    /* Free signal handlers array */
    if (priv->signal_handlers != NULL)
    {
        g_ptr_array_free (priv->signal_handlers, TRUE);
        priv->signal_handlers = NULL;
    }

    /* The window is owned by the host; the template only borrows a reference.
     * The host disconnects it from the engine during its own teardown. */
    g_clear_object (&priv->window);

    /* Unref owned subsystems */
    g_clear_object (&priv->state_manager);
    lrg_timer_manager_clear (priv->timer_manager);
    g_clear_object (&priv->timer_manager);
    g_clear_object (&priv->input_map);
    g_clear_object (&priv->settings);
    g_clear_object (&priv->event_bus);

    /* Theme is a singleton - don't unref unless we created it */
    priv->theme = NULL;

    /* Engine is a singleton - don't unref */
    priv->engine = NULL;

    /* Game feel - screen shake */
    g_clear_object (&priv->screen_shake);

    /* Game feel - sound bank (not owned, just a reference) */
    priv->default_sound_bank = NULL;

    G_OBJECT_CLASS (lrg_game_template_parent_class)->finalize (object);
}

static void
lrg_game_template_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    LrgGameTemplate *self;
    LrgGameTemplatePrivate *priv;

    self = LRG_GAME_TEMPLATE (object);
    priv = lrg_game_template_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_TITLE:
        g_value_set_string (value, priv->title);
        break;
    case PROP_WINDOW_WIDTH:
        g_value_set_int (value, priv->window_width);
        break;
    case PROP_WINDOW_HEIGHT:
        g_value_set_int (value, priv->window_height);
        break;
    case PROP_MIN_WIDTH:
        g_value_set_int (value, priv->min_width);
        break;
    case PROP_MIN_HEIGHT:
        g_value_set_int (value, priv->min_height);
        break;
    case PROP_FULLSCREEN_MODE:
        g_value_set_enum (value, priv->fullscreen_mode);
        break;
    case PROP_VSYNC:
        g_value_set_boolean (value, priv->vsync);
        break;
    case PROP_TARGET_FPS:
        g_value_set_int (value, priv->target_fps);
        break;
    case PROP_ALLOW_RESIZE:
        g_value_set_boolean (value, priv->allow_resize);
        break;
    case PROP_ALLOW_ALT_ENTER:
        g_value_set_boolean (value, priv->allow_alt_enter);
        break;
    case PROP_MAX_FRAMES_IN_FLIGHT:
        g_value_set_uint (value, priv->max_frames_in_flight);
        break;
    case PROP_USE_FIXED_TIMESTEP:
        g_value_set_boolean (value, priv->use_fixed_timestep);
        break;
    case PROP_SNAP_FRAME_DELTA:
        g_value_set_boolean (value, priv->snap_frame_delta);
        break;
    case PROP_INTERPOLATE:
        g_value_set_boolean (value, priv->interpolate);
        break;
    case PROP_FIXED_TIMESTEP:
        g_value_set_double (value, priv->fixed_timestep);
        break;
    case PROP_MAX_FRAME_TIME:
        g_value_set_double (value, priv->max_frame_time);
        break;
    case PROP_MAX_UPDATES_PER_FRAME:
        g_value_set_int (value, priv->max_updates_per_frame);
        break;
    case PROP_STEPS_PER_FRAME:
        g_value_set_int (value, priv->steps_per_frame);
        break;
    case PROP_APP_ID:
        g_value_set_string (value, priv->app_id);
        break;
    case PROP_ENABLE_SETTINGS:
        g_value_set_boolean (value, priv->enable_settings);
        break;
    case PROP_ENABLE_CRASH_REPORTER:
        g_value_set_boolean (value, priv->enable_crash_reporter);
        break;
    case PROP_ENABLE_AUTO_SAVE:
        g_value_set_boolean (value, priv->enable_auto_save);
        break;
    case PROP_AUTO_SAVE_INTERVAL:
        g_value_set_double (value, priv->auto_save_interval);
        break;
    case PROP_USE_ATOMIC_SAVES:
        g_value_set_boolean (value, priv->use_atomic_saves);
        break;
    case PROP_PAUSE_ON_FOCUS_LOSS:
        g_value_set_boolean (value, priv->pause_on_focus_loss);
        break;
    case PROP_DUCK_AUDIO_ON_FOCUS_LOSS:
        g_value_set_boolean (value, priv->duck_audio_on_focus_loss);
        break;
    case PROP_FOCUS_LOSS_DUCK_FACTOR:
        g_value_set_float (value, priv->focus_loss_duck_factor);
        break;
    case PROP_PAUSE_ON_CONTROLLER_DISCONNECT:
        g_value_set_boolean (value, priv->pause_on_controller_disconnect);
        break;
    case PROP_ENABLE_DEBUG_OVERLAY:
        g_value_set_boolean (value, priv->enable_debug_overlay);
        break;
    case PROP_ENABLE_DEBUG_CONSOLE:
        g_value_set_boolean (value, priv->enable_debug_console);
        break;
    case PROP_LOG_FRAME_DROPS:
        g_value_set_boolean (value, priv->log_frame_drops);
        break;
    case PROP_SHOW_ERROR_SCREEN_ON_CRASH:
        g_value_set_boolean (value, priv->show_error_screen_on_crash);
        break;
    case PROP_ERROR_SCREEN_ALLOW_RETRY:
        g_value_set_boolean (value, priv->error_screen_allow_retry);
        break;
    case PROP_BACKGROUND_COLOR:
        g_value_set_boxed (value, priv->background_color);
        break;
    case PROP_BASE_FONT_PATH:
        g_value_set_string (value, priv->base_font_path);
        break;
    case PROP_UI_FONT_SIZE:
        g_value_set_int (value, priv->ui_font_size);
        break;
    case PROP_THEME:
        g_value_set_object (value, priv->theme);
        break;
    case PROP_ENABLE_INPUT_BUFFERING:
        g_value_set_boolean (value, priv->enable_input_buffering);
        break;
    case PROP_INPUT_BUFFER_FRAMES:
        g_value_set_int (value, priv->input_buffer_frames);
        break;
    case PROP_DETERMINISTIC:
        g_value_set_boolean (value, priv->deterministic);
        break;
    case PROP_SIMULATION_SEED:
        g_value_set_uint64 (value, priv->simulation_seed);
        break;
    case PROP_CHECKSUM_INTERVAL:
        g_value_set_uint (value, priv->checksum_interval);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_game_template_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    LrgGameTemplate *self;
    LrgGameTemplatePrivate *priv;

    self = LRG_GAME_TEMPLATE (object);
    priv = lrg_game_template_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_TITLE:
        g_free (priv->title);
        priv->title = g_value_dup_string (value);
        break;
    case PROP_WINDOW_WIDTH:
        priv->window_width = g_value_get_int (value);
        break;
    case PROP_WINDOW_HEIGHT:
        priv->window_height = g_value_get_int (value);
        break;
    case PROP_MIN_WIDTH:
        priv->min_width = g_value_get_int (value);
        break;
    case PROP_MIN_HEIGHT:
        priv->min_height = g_value_get_int (value);
        break;
    case PROP_FULLSCREEN_MODE:
        priv->fullscreen_mode = g_value_get_enum (value);
        break;
    case PROP_VSYNC:
        priv->vsync = g_value_get_boolean (value);
        break;
    case PROP_TARGET_FPS:
        priv->target_fps = g_value_get_int (value);
        break;
    case PROP_ALLOW_RESIZE:
        priv->allow_resize = g_value_get_boolean (value);
        break;
    case PROP_ALLOW_ALT_ENTER:
        priv->allow_alt_enter = g_value_get_boolean (value);
        break;
    case PROP_MAX_FRAMES_IN_FLIGHT:
        priv->max_frames_in_flight = g_value_get_uint (value);
        break;
    case PROP_USE_FIXED_TIMESTEP:
        priv->use_fixed_timestep = g_value_get_boolean (value);
        break;
    case PROP_SNAP_FRAME_DELTA:
        priv->snap_frame_delta = g_value_get_boolean (value);
        break;
    case PROP_INTERPOLATE:
        priv->interpolate = g_value_get_boolean (value);
        break;
    case PROP_FIXED_TIMESTEP:
        priv->fixed_timestep = g_value_get_double (value);
        break;
    case PROP_MAX_FRAME_TIME:
        priv->max_frame_time = g_value_get_double (value);
        break;
    case PROP_MAX_UPDATES_PER_FRAME:
        priv->max_updates_per_frame = g_value_get_int (value);
        break;
    case PROP_STEPS_PER_FRAME:
        priv->steps_per_frame = g_value_get_int (value);
        break;
    case PROP_APP_ID:
        g_free (priv->app_id);
        priv->app_id = g_value_dup_string (value);
        break;
    case PROP_ENABLE_SETTINGS:
        priv->enable_settings = g_value_get_boolean (value);
        break;
    case PROP_ENABLE_CRASH_REPORTER:
        priv->enable_crash_reporter = g_value_get_boolean (value);
        break;
    case PROP_ENABLE_AUTO_SAVE:
        priv->enable_auto_save = g_value_get_boolean (value);
        break;
    case PROP_AUTO_SAVE_INTERVAL:
        priv->auto_save_interval = g_value_get_double (value);
        break;
    case PROP_USE_ATOMIC_SAVES:
        priv->use_atomic_saves = g_value_get_boolean (value);
        break;
    case PROP_PAUSE_ON_FOCUS_LOSS:
        priv->pause_on_focus_loss = g_value_get_boolean (value);
        break;
    case PROP_DUCK_AUDIO_ON_FOCUS_LOSS:
        priv->duck_audio_on_focus_loss = g_value_get_boolean (value);
        break;
    case PROP_FOCUS_LOSS_DUCK_FACTOR:
        priv->focus_loss_duck_factor = g_value_get_float (value);
        break;
    case PROP_PAUSE_ON_CONTROLLER_DISCONNECT:
        priv->pause_on_controller_disconnect = g_value_get_boolean (value);
        break;
    case PROP_ENABLE_DEBUG_OVERLAY:
        priv->enable_debug_overlay = g_value_get_boolean (value);
        break;
    case PROP_ENABLE_DEBUG_CONSOLE:
        priv->enable_debug_console = g_value_get_boolean (value);
        break;
    case PROP_LOG_FRAME_DROPS:
        priv->log_frame_drops = g_value_get_boolean (value);
        break;
    case PROP_SHOW_ERROR_SCREEN_ON_CRASH:
        priv->show_error_screen_on_crash = g_value_get_boolean (value);
        break;
    case PROP_ERROR_SCREEN_ALLOW_RETRY:
        priv->error_screen_allow_retry = g_value_get_boolean (value);
        break;
    case PROP_BACKGROUND_COLOR:
        g_clear_pointer (&priv->background_color, grl_color_free);
        priv->background_color = g_value_dup_boxed (value);
        break;
    case PROP_BASE_FONT_PATH:
        g_free (priv->base_font_path);
        priv->base_font_path = g_value_dup_string (value);
        break;
    case PROP_UI_FONT_SIZE:
        priv->ui_font_size = g_value_get_int (value);
        break;
    case PROP_THEME:
        priv->theme = g_value_get_object (value);
        break;
    case PROP_ENABLE_INPUT_BUFFERING:
        priv->enable_input_buffering = g_value_get_boolean (value);
        break;
    case PROP_INPUT_BUFFER_FRAMES:
        priv->input_buffer_frames = g_value_get_int (value);
        break;
    case PROP_DETERMINISTIC:
        /* Takes effect at startup, where the simulation is created */
        priv->deterministic = g_value_get_boolean (value);
        break;
    case PROP_SIMULATION_SEED:
        priv->simulation_seed = g_value_get_uint64 (value);
        break;
    case PROP_CHECKSUM_INTERVAL:
        priv->checksum_interval = g_value_get_uint (value);
        if (priv->simulation != NULL)
            lrg_simulation_set_checksum_interval (priv->simulation, priv->checksum_interval);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_game_template_class_init (LrgGameTemplateClass *klass)
{
    GObjectClass *object_class;

    object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = lrg_game_template_finalize;
    object_class->get_property = lrg_game_template_get_property;
    object_class->set_property = lrg_game_template_set_property;

    /* Virtual methods */
    klass->configure = lrg_game_template_real_configure;
    klass->pre_startup = lrg_game_template_real_pre_startup;
    klass->post_startup = lrg_game_template_real_post_startup;
    klass->shutdown = lrg_game_template_real_shutdown;
    klass->pre_update = lrg_game_template_real_pre_update;
    klass->post_update = lrg_game_template_real_post_update;
    klass->fixed_update = lrg_game_template_real_fixed_update;
    klass->pre_draw = lrg_game_template_real_pre_draw;
    klass->post_draw = lrg_game_template_real_post_draw;
    klass->create_initial_state = lrg_game_template_real_create_initial_state;
    klass->create_pause_state = lrg_game_template_real_create_pause_state;
    klass->create_loading_state = lrg_game_template_real_create_loading_state;
    klass->create_settings_state = lrg_game_template_real_create_settings_state;
    klass->create_error_state = lrg_game_template_real_create_error_state;
    klass->create_controller_disconnect_state = lrg_game_template_real_create_controller_disconnect_state;
    klass->setup_default_input = lrg_game_template_real_setup_default_input;
    klass->handle_global_input = lrg_game_template_real_handle_global_input;
    klass->on_focus_gained = lrg_game_template_real_on_focus_gained;
    klass->on_focus_lost = lrg_game_template_real_on_focus_lost;
    klass->on_controller_connected = lrg_game_template_real_on_controller_connected;
    klass->on_controller_disconnected = lrg_game_template_real_on_controller_disconnected;
    klass->create_theme = lrg_game_template_real_create_theme;
    klass->on_auto_save = lrg_game_template_real_on_auto_save;
    klass->on_save_completed = lrg_game_template_real_on_save_completed;
    klass->register_types = lrg_game_template_real_register_types;
    klass->apply_args = lrg_game_template_real_apply_args;

    /* Window properties */
    properties[PROP_TITLE] =
        g_param_spec_string ("title",
                             "Title",
                             "Window title",
                             "Libregnum Game",
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_WINDOW_WIDTH] =
        g_param_spec_int ("window-width",
                          "Window Width",
                          "Initial window width",
                          1, G_MAXINT, 1280,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_WINDOW_HEIGHT] =
        g_param_spec_int ("window-height",
                          "Window Height",
                          "Initial window height",
                          1, G_MAXINT, 720,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_MIN_WIDTH] =
        g_param_spec_int ("min-width",
                          "Minimum Width",
                          "Minimum window width",
                          1, G_MAXINT, 640,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_MIN_HEIGHT] =
        g_param_spec_int ("min-height",
                          "Minimum Height",
                          "Minimum window height",
                          1, G_MAXINT, 360,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_FULLSCREEN_MODE] =
        g_param_spec_enum ("fullscreen-mode",
                           "Fullscreen Mode",
                           "Window fullscreen mode",
                           LRG_TYPE_FULLSCREEN_MODE,
                           LRG_FULLSCREEN_WINDOWED,
                           G_PARAM_READWRITE |
                           G_PARAM_STATIC_STRINGS |
                           G_PARAM_CONSTRUCT);

    properties[PROP_VSYNC] =
        g_param_spec_boolean ("vsync",
                              "VSync",
                              "Enable vertical sync",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_TARGET_FPS] =
        g_param_spec_int ("target-fps",
                          "Target FPS",
                          "Target frame rate (0: no limit; with vsync the display's rate)",
                          0, 1000, 60,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_ALLOW_RESIZE] =
        g_param_spec_boolean ("allow-resize",
                              "Allow Resize",
                              "Allow window resize",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /**
     * LrgGameTemplate:max-frames-in-flight:
     *
     * How many frames may be in flight (the one being built plus those
     * the GPU has not finished), bounded with GL fences before each
     * buffer swap (graylib's frame sync); the standalone host applies it
     * to the window. 2 (the default) keeps one frame of CPU/GPU overlap
     * and caps drivers that would queue up to three frames of input
     * latency; 1 is the lowest latency (the GPU is idle when input is
     * polled) at the cost of frame rate when GPU-bound; 0 leaves it to
     * the driver. The environment variable `LRG_MAX_FRAMES_IN_FLIGHT`
     * (0-4, or `off`) overrides it without code changes.
     */
    properties[PROP_MAX_FRAMES_IN_FLIGHT] =
        g_param_spec_uint ("max-frames-in-flight",
                           "Max frames in flight",
                           "Frames in flight, bounded with GL fences (0 = driver default)",
                           0, GRL_FRAME_SYNC_MAX_FRAMES,
                           LRG_DEFAULT_MAX_FRAMES_IN_FLIGHT,
                           G_PARAM_READWRITE |
                           G_PARAM_STATIC_STRINGS |
                           G_PARAM_CONSTRUCT);

    properties[PROP_ALLOW_ALT_ENTER] =
        g_param_spec_boolean ("allow-alt-enter",
                              "Allow Alt+Enter",
                              "Alt+Enter toggles fullscreen",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /* Frame timing properties */

    /**
     * LrgGameTemplate:snap-frame-delta:
     *
     * With a fixed timestep, snap a frame's delta to a whole number of
     * steps when it is within 0.2 ms of one. A display (or frame cap) at the
     * step rate delivers frames 16.6-16.8 ms apart rather than exactly
     * 1/60 s; fed raw to the accumulator, that noise makes some frames run
     * no update and the next run two, which reads as stutter at a steady
     * frame rate. Snapping keeps one update per frame. Deltas further from a
     * multiple (other refresh rates, slow frames) are used unchanged.
     */
    properties[PROP_SNAP_FRAME_DELTA] =
        g_param_spec_boolean ("snap-frame-delta",
                              "Snap Frame Delta",
                              "Snap frame deltas close to whole fixed steps",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /**
     * LrgGameTemplate:interpolate:
     *
     * With a fixed timestep, draw interpolated objects at a blend of
     * their pose at the start of the latest step and their true pose, by
     * the fraction of a step left in the accumulator (render
     * interpolation). Without it, a display whose rate differs from the
     * step rate (e.g. 144 Hz with 60 steps a second) shows motion on an
     * uneven 2,3,2,3 frame cadence. #GrlEntity (so #LrgGameObject),
     * #LrgTransformComponent, #LrgShape2D, #LrgShape3D, #LrgCamera2D and
     * #LrgCamera3D are interpolated; the cost is a lazy per-object copy of
     * the pose on its first write in a step, and drawing one fixed step
     * (at most) behind the simulation. Ignored with a variable timestep.
     */
    properties[PROP_INTERPOLATE] =
        g_param_spec_boolean ("interpolate",
                              "Interpolate",
                              "Interpolate drawn poses between fixed steps",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_USE_FIXED_TIMESTEP] =
        g_param_spec_boolean ("use-fixed-timestep",
                              "Use Fixed Timestep",
                              "Enable fixed timestep for physics",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_FIXED_TIMESTEP] =
        g_param_spec_double ("fixed-timestep",
                             "Fixed Timestep",
                             "Fixed update interval in seconds",
                             0.001, 0.1, LRG_DEFAULT_FIXED_TIMESTEP,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_MAX_FRAME_TIME] =
        g_param_spec_double ("max-frame-time",
                             "Max Frame Time",
                             "Maximum delta time before clamping",
                             0.01, 1.0, LRG_DEFAULT_MAX_FRAME_TIME,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_MAX_UPDATES_PER_FRAME] =
        g_param_spec_int ("max-updates-per-frame",
                          "Max Updates Per Frame",
                          "Maximum fixed updates per frame",
                          1, 20, LRG_DEFAULT_MAX_UPDATES_PER_FRAME,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    /**
     * LrgGameTemplate:steps-per-frame:
     *
     * With a number above 0 every frame is worth exactly that many fixed
     * steps, however long it took: the clock no longer matters, so a run
     * without a person (a test, a self-playing game, a film) goes as fast
     * as the machine draws and does the same on every machine. Time scale,
     * hit stop and timers count in that time too. 0, the default, goes by
     * the clock. Needs #LrgGameTemplate:use-fixed-timestep.
     *
     * Since: 0.56
     */
    properties[PROP_STEPS_PER_FRAME] =
        g_param_spec_int ("steps-per-frame",
                          "Steps Per Frame",
                          "Fixed updates each frame is worth, 0 to go by the clock",
                          0, 1000, 0,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS);

    /* Application properties */
    properties[PROP_APP_ID] =
        g_param_spec_string ("app-id",
                             "App ID",
                             "Application identifier for settings/saves",
                             NULL,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_ENABLE_SETTINGS] =
        g_param_spec_boolean ("enable-settings",
                              "Enable Settings",
                              "Auto-load/save settings",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_ENABLE_CRASH_REPORTER] =
        g_param_spec_boolean ("enable-crash-reporter",
                              "Enable Crash Reporter",
                              "Install crash handler",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_ENABLE_AUTO_SAVE] =
        g_param_spec_boolean ("enable-auto-save",
                              "Enable Auto Save",
                              "Enable auto-save system",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_AUTO_SAVE_INTERVAL] =
        g_param_spec_double ("auto-save-interval",
                             "Auto Save Interval",
                             "Auto-save interval in seconds",
                             1.0, 3600.0, LRG_DEFAULT_AUTO_SAVE_INTERVAL,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_USE_ATOMIC_SAVES] =
        g_param_spec_boolean ("use-atomic-saves",
                              "Use Atomic Saves",
                              "Use .tmp/.bak atomic save pattern",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /* Focus handling properties */
    properties[PROP_PAUSE_ON_FOCUS_LOSS] =
        g_param_spec_boolean ("pause-on-focus-loss",
                              "Pause on Focus Loss",
                              "Auto-pause when window loses focus",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_DUCK_AUDIO_ON_FOCUS_LOSS] =
        g_param_spec_boolean ("duck-audio-on-focus-loss",
                              "Duck Audio on Focus Loss",
                              "Reduce volume when unfocused",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_FOCUS_LOSS_DUCK_FACTOR] =
        g_param_spec_float ("focus-loss-duck-factor",
                            "Focus Loss Duck Factor",
                            "Volume multiplier when unfocused",
                            0.0f, 1.0f, LRG_DEFAULT_FOCUS_LOSS_DUCK_FACTOR,
                            G_PARAM_READWRITE |
                            G_PARAM_STATIC_STRINGS |
                            G_PARAM_CONSTRUCT);

    properties[PROP_PAUSE_ON_CONTROLLER_DISCONNECT] =
        g_param_spec_boolean ("pause-on-controller-disconnect",
                              "Pause on Controller Disconnect",
                              "Show reconnect prompt",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /* Debug properties */
    properties[PROP_ENABLE_DEBUG_OVERLAY] =
        g_param_spec_boolean ("enable-debug-overlay",
                              "Enable Debug Overlay",
                              "Show FPS/debug info",
                              FALSE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_ENABLE_DEBUG_CONSOLE] =
        g_param_spec_boolean ("enable-debug-console",
                              "Enable Debug Console",
                              "Enable ~ console",
                              FALSE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_LOG_FRAME_DROPS] =
        g_param_spec_boolean ("log-frame-drops",
                              "Log Frame Drops",
                              "Log when frames exceed target",
                              FALSE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /* Error handling properties */
    properties[PROP_SHOW_ERROR_SCREEN_ON_CRASH] =
        g_param_spec_boolean ("show-error-screen-on-crash",
                              "Show Error Screen on Crash",
                              "Show error state vs hard crash",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_ERROR_SCREEN_ALLOW_RETRY] =
        g_param_spec_boolean ("error-screen-allow-retry",
                              "Error Screen Allow Retry",
                              "Allow retry from error screen",
                              TRUE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    /* Theming properties */
    properties[PROP_BACKGROUND_COLOR] =
        g_param_spec_boxed ("background-color",
                            "Background Color",
                            "Default clear color",
                            GRL_TYPE_COLOR,
                            G_PARAM_READWRITE |
                            G_PARAM_STATIC_STRINGS);

    properties[PROP_BASE_FONT_PATH] =
        g_param_spec_string ("base-font-path",
                             "Base Font Path",
                             "Custom font path (NULL = system fallback)",
                             NULL,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS |
                             G_PARAM_CONSTRUCT);

    properties[PROP_UI_FONT_SIZE] =
        g_param_spec_int ("ui-font-size",
                          "UI Font Size",
                          "Default UI font size",
                          8, 72, 16,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    properties[PROP_THEME] =
        g_param_spec_object ("theme",
                             "Theme",
                             "UI theme",
                             LRG_TYPE_THEME,
                             G_PARAM_READWRITE |
                             G_PARAM_STATIC_STRINGS);

    /* Input buffering properties */
    properties[PROP_ENABLE_INPUT_BUFFERING] =
        g_param_spec_boolean ("enable-input-buffering",
                              "Enable Input Buffering",
                              "Enable input buffer for action games",
                              FALSE,
                              G_PARAM_READWRITE |
                              G_PARAM_STATIC_STRINGS |
                              G_PARAM_CONSTRUCT);

    properties[PROP_INPUT_BUFFER_FRAMES] =
        g_param_spec_int ("input-buffer-frames",
                          "Input Buffer Frames",
                          "Frames to buffer inputs",
                          1, 20, LRG_DEFAULT_INPUT_BUFFER_FRAMES,
                          G_PARAM_READWRITE |
                          G_PARAM_STATIC_STRINGS |
                          G_PARAM_CONSTRUCT);

    /**
     * LrgGameTemplate:deterministic:
     *
     * Runs the fixed-step simulation through an #LrgSimulation (created at
     * startup, see lrg_game_template_get_simulation()): input is sampled
     * once per tick into an #LrgInputSnapshot and injected into the input
     * map, gameplay timers advance by the fixed step inside ticks, and
     * the state checksum feeds the desync detector. Required for replay
     * recording and playback. Set before startup.
     *
     * Since: 0.4
     */
    properties[PROP_DETERMINISTIC] =
        g_param_spec_boolean ("deterministic", NULL, NULL,
                              FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgGameTemplate:simulation-seed:
     *
     * Seed of the simulation random stream in deterministic mode. Set
     * before startup; playing a replay sets it from the replay.
     *
     * Since: 0.4
     */
    properties[PROP_SIMULATION_SEED] =
        g_param_spec_uint64 ("simulation-seed", NULL, NULL,
                             0, G_MAXUINT64, 0,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgGameTemplate:checksum-interval:
     *
     * Ticks between desync-detector checksums in deterministic mode
     * (recorded into replays and verified on playback); 0 turns it off.
     *
     * Since: 0.4
     */
    properties[PROP_CHECKSUM_INTERVAL] =
        g_param_spec_uint ("checksum-interval", NULL, NULL,
                           0, G_MAXUINT, LRG_DEFAULT_CHECKSUM_INTERVAL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, properties);

    /**
     * LrgGameTemplate::window-size-changed:
     * @self: the template
     * @width: new window width in pixels
     * @height: new window height in pixels
     *
     * Emitted when lrg_game_template_set_window_size() is called.
     * This allows subclasses to respond immediately without waiting
     * for the window system to report the change.
     */
    signals[SIGNAL_WINDOW_SIZE_CHANGED] =
        g_signal_new ("window-size-changed",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0,  /* No class handler offset */
                      NULL, NULL, NULL,
                      G_TYPE_NONE, 2,
                      G_TYPE_INT, G_TYPE_INT);

    /**
     * LrgGameTemplate::args-applied:
     * @self: the #LrgGameTemplate
     * @argv: (array zero-terminated=1) (element-type utf8): the applied argument
     *   vector
     *
     * Emitted after a CLI-style argument vector has been successfully applied
     * via lrg_game_template_apply_args() (or #LrgConfigurable). Hosts and debug
     * tooling can observe how a loaded module was configured.
     *
     * Since: 0.2
     */
    signals[SIGNAL_ARGS_APPLIED] =
        g_signal_new ("args-applied",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0,  /* No class handler offset */
                      NULL, NULL, NULL,
                      G_TYPE_NONE, 1,
                      G_TYPE_STRV);
}

static void
lrg_game_template_init (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    priv = lrg_game_template_get_instance_private (self);

    /* Initialize defaults */
    priv->engine = NULL;
    priv->timer_manager = lrg_timer_manager_new ();
    priv->state_manager = NULL;
    priv->input_map = NULL;
    priv->settings = NULL;
    priv->event_bus = NULL;
    priv->theme = NULL;

    priv->title = g_strdup ("Libregnum Game");
    priv->window_width = 1280;
    priv->window_height = 720;
    priv->min_width = 640;
    priv->min_height = 360;
    priv->fullscreen_mode = LRG_FULLSCREEN_WINDOWED;
    priv->vsync = TRUE;
    priv->target_fps = 60;
    priv->allow_resize = TRUE;
    priv->allow_alt_enter = TRUE;
    priv->max_frames_in_flight = LRG_DEFAULT_MAX_FRAMES_IN_FLIGHT;

    priv->use_fixed_timestep = TRUE;
    priv->snap_frame_delta = TRUE;
    priv->fixed_timestep = LRG_DEFAULT_FIXED_TIMESTEP;
    priv->max_frame_time = LRG_DEFAULT_MAX_FRAME_TIME;
    priv->max_updates_per_frame = LRG_DEFAULT_MAX_UPDATES_PER_FRAME;
    priv->accumulator = 0.0;
    priv->interpolation_alpha = 0.0;
    priv->interpolate = TRUE;

    priv->hit_stop_remaining = 0.0;
    priv->saved_time_scale = 1.0;
    priv->time_scale = 1.0;

    priv->should_quit = FALSE;
    priv->is_paused = FALSE;
    priv->has_focus = TRUE;
    priv->is_running = FALSE;
    priv->in_state_transition = FALSE;

    priv->deferred_state_ops = g_ptr_array_new_with_free_func (
        (GDestroyNotify)lrg_deferred_state_op_free);

    priv->enable_auto_save = TRUE;
    priv->auto_save_interval = LRG_DEFAULT_AUTO_SAVE_INTERVAL;
    priv->auto_save_timer = 0.0;
    priv->app_id = NULL;
    priv->use_atomic_saves = TRUE;

    priv->pause_on_focus_loss = TRUE;
    priv->duck_audio_on_focus_loss = TRUE;
    priv->focus_loss_duck_factor = LRG_DEFAULT_FOCUS_LOSS_DUCK_FACTOR;
    priv->saved_sfx_volume = 1.0f;
    priv->saved_music_volume = 1.0f;
    priv->pause_on_controller_disconnect = TRUE;
    priv->gamepad_connected = FALSE;

    priv->enable_debug_overlay = FALSE;
    priv->enable_debug_console = FALSE;
    priv->log_frame_drops = FALSE;

    priv->show_error_screen_on_crash = TRUE;
    priv->error_screen_allow_retry = TRUE;

    priv->background_color = grl_color_new (0, 0, 0, 255);
    priv->base_font_path = NULL;
    priv->ui_font_size = 16;

    priv->enable_input_buffering = FALSE;
    priv->input_buffer_frames = LRG_DEFAULT_INPUT_BUFFER_FRAMES;
    priv->input_buffer = NULL;

    priv->enable_settings = TRUE;
    priv->enable_crash_reporter = TRUE;

    priv->signal_handlers = g_ptr_array_new ();

    /* Game feel - screen shake */
    priv->screen_shake = NULL;  /* Created lazily */
    priv->default_shake_decay = LRG_DEFAULT_SHAKE_DECAY;
    priv->default_shake_max_offset_x = LRG_DEFAULT_SHAKE_MAX_OFFSET_X;
    priv->default_shake_max_offset_y = LRG_DEFAULT_SHAKE_MAX_OFFSET_Y;
    priv->default_shake_frequency = LRG_DEFAULT_SHAKE_FREQUENCY;

    /* Game feel - sound variation */
    priv->default_sound_bank = NULL;
    priv->default_pitch_variance = LRG_DEFAULT_PITCH_VARIANCE;
    priv->default_volume_variance = LRG_DEFAULT_VOLUME_VARIANCE;

    /* Game feel - camera follow */
    priv->camera_follow_enabled = FALSE;
    priv->camera_follow_target_x = 0.0f;
    priv->camera_follow_target_y = 0.0f;
    priv->camera_follow_prev_x = 0.0f;
    priv->camera_follow_prev_y = 0.0f;
    grl_interpolation_track_init (&priv->camera_follow_interp);
    priv->camera_follow_smoothing = LRG_DEFAULT_CAMERA_SMOOTHING;
    priv->camera_deadzone_x = LRG_DEFAULT_CAMERA_DEADZONE;
    priv->camera_deadzone_y = LRG_DEFAULT_CAMERA_DEADZONE;

    /* Game feel - camera zoom pulse */
    priv->camera_zoom_pulse_target = 1.0f;
    priv->camera_zoom_pulse_duration = 0.0f;
    priv->camera_zoom_pulse_timer = 0.0f;
    priv->camera_zoom_pulse_original = 1.0f;

    /* Deterministic simulation: off unless asked for */
    priv->deterministic = FALSE;
    priv->simulation_seed = 0;
    priv->checksum_interval = LRG_DEFAULT_CHECKSUM_INTERVAL;
}

/* ========================================================================== */
/* Public API                                                                 */
/* ========================================================================== */

/*
 * lrg_game_template_new:
 *
 * Creates a new game template with default settings.
 *
 * Returns: (transfer full): a new #LrgGameTemplate
 *
 * Since: 1.0
 */
LrgGameTemplate *
lrg_game_template_new (void)
{
    return g_object_new (LRG_TYPE_GAME_TEMPLATE, NULL);
}

gboolean
lrg_game_template_startup (LrgGameTemplate  *self,
                           LrgGameHost      *host,
                           GError          **error)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;
    LrgWindow *host_window;
    LrgGameState *initial_state;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);
    g_return_val_if_fail (LRG_IS_GAME_HOST (host), FALSE);

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    /* 1. Configure (vfunc) */
    if (klass->configure != NULL)
        klass->configure (self);

    /* 2. Borrow the engine + window from the host. The host owns their
     *    lifetime; a hosted game must not start or stop the engine, nor
     *    create or destroy the window. */
    priv->engine = lrg_game_host_get_engine (host);
    if (priv->engine == NULL)
    {
        g_set_error (error, LRG_ENGINE_ERROR, LRG_ENGINE_ERROR_STATE,
                     "Game host returned no engine");
        return FALSE;
    }

    host_window = lrg_game_host_get_window (host);
    if (host_window != NULL)
        priv->window = g_object_ref (host_window);

    /* 3. Initialize subsystems */
    priv->state_manager = lrg_game_state_manager_new ();
    priv->input_map = lrg_input_map_new ();
    priv->event_bus = lrg_event_bus_new ();
    priv->settings = lrg_settings_new ();

    /* 4. Create/get theme */
    if (klass->create_theme != NULL)
        priv->theme = klass->create_theme (self);
    if (priv->theme == NULL)
        priv->theme = lrg_theme_get_default ();

    /* 5. Load settings if configured */
    if (priv->enable_settings && priv->app_id != NULL)
    {
        g_autoptr(GError) settings_error = NULL;

        /* $XDG_CONFIG_HOME/<app-id>/settings.yaml, the same file as
         * lrg_settings_load_default_path() everywhere else; a missing
         * file is not an error, a broken one keeps the defaults */
        if (!lrg_settings_load_default_path (priv->settings, priv->app_id,
                                             &settings_error))
            g_warning ("Could not load settings for %s: %s",
                       priv->app_id, settings_error->message);
    }

    /* 6. Setup default input (vfunc) */
    if (klass->setup_default_input != NULL)
        klass->setup_default_input (self, priv->input_map);

    /* 6b. Deterministic mode: the simulation, its action table (the input
     *     map's actions, sorted) and the template's own simulated state */
    if (priv->deterministic)
    {
        priv->use_fixed_timestep = TRUE;
        priv->simulation = lrg_simulation_new (priv->simulation_seed);
        lrg_simulation_set_fixed_step (priv->simulation, priv->fixed_timestep);
        lrg_simulation_set_actions_from_map (priv->simulation, priv->input_map);
        lrg_simulation_set_player_input_map (priv->simulation, 0, priv->input_map);
        lrg_simulation_set_checksum_interval (priv->simulation, priv->checksum_interval);
        lrg_simulation_add_object (priv->simulation, G_OBJECT (priv->timer_manager));
        priv->simulation_tick_id =
            g_signal_connect (priv->simulation, "tick",
                              G_CALLBACK (template_on_simulation_tick), self);
    }

    /* 7. Register custom types */
    if (klass->register_types != NULL)
    {
        LrgRegistry *registry;

        registry = lrg_engine_get_registry (priv->engine);
        klass->register_types (self, registry);
    }

    /* 8. Pre-startup hook (vfunc) */
    if (klass->pre_startup != NULL)
        klass->pre_startup (self);

    /* 9. Create and push initial state */
    initial_state = NULL;
    if (klass->create_initial_state != NULL)
        initial_state = klass->create_initial_state (self);

    if (initial_state != NULL)
    {
        lrg_game_state_manager_push (priv->state_manager, initial_state);
    }
    else
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE,
                     "No initial state created - game will have no active state");
    }

    /* 10. Post-startup hook (vfunc) */
    if (klass->post_startup != NULL)
        klass->post_startup (self);

    /* 11. Replays start from the state the game has now built (its
     *     simulated objects are registered by post_startup) */
    if (priv->simulation != NULL)
    {
        if (priv->playback != NULL &&
            !lrg_replay_check_compatible (priv->playback, priv->simulation, error))
            return FALSE;
        if (priv->record_path != NULL)
            lrg_simulation_start_recording (priv->simulation, priv->record_initial_state);
    }

    /* Mark as running */
    priv->is_running = TRUE;
    if (priv->window != NULL)
    {
        GrlWindow *raw_window;

        raw_window = lrg_grl_window_get_grl_window (LRG_GRL_WINDOW (priv->window));
        priv->has_focus = grl_window_is_focused (raw_window);
    }
    else
    {
        /* Headless / embedded host without an LrgWindow: assume focused. */
        priv->has_focus = TRUE;
    }
    priv->gamepad_connected = grl_input_is_gamepad_available (0);

    return TRUE;
}

void
lrg_game_template_shutdown_game (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);
    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    priv->is_running = FALSE;

    /* Leave nothing blended for code that draws after the game stopped */
    grl_interpolation_set_enabled (FALSE);

    /* Shutdown hook (vfunc) */
    if (klass->shutdown != NULL)
        klass->shutdown (self);

    /* Save settings if configured */
    if (priv->enable_settings && priv->app_id != NULL)
    {
        g_autoptr(GError) settings_error = NULL;

        /* the same file the startup loaded (the directory is created) */
        if (!lrg_settings_save_default_path (priv->settings, priv->app_id,
                                             &settings_error))
            g_warning ("Could not save settings for %s: %s",
                       priv->app_id, settings_error->message);
    }

    /* Write the recording before anything is torn down */
    if (priv->simulation != NULL && priv->record_path != NULL)
    {
        g_autoptr(LrgReplay) recording = NULL;
        g_autoptr(GError) error = NULL;

        recording = lrg_simulation_stop_recording (priv->simulation);
        if (recording != NULL &&
            !lrg_replay_save_to_file (recording, priv->record_path, &error))
            lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Could not write replay %s: %s",
                         priv->record_path, error->message);
    }
    if (priv->simulation != NULL)
        lrg_simulation_release_inputs (priv->simulation);

    /* Clear states before timers: exit hooks may schedule delayed work. */
    if (priv->state_manager != NULL)
        lrg_game_state_manager_clear (priv->state_manager);
    lrg_timer_manager_clear (priv->timer_manager);
}

LrgSimulation *
lrg_game_template_get_simulation (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);
    return priv->simulation;
}

void
lrg_game_template_record_replay (LrgGameTemplate *self,
                                 const gchar     *path,
                                 const gchar     *initial_state)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (path != NULL);

    priv = lrg_game_template_get_instance_private (self);
    g_free (priv->record_path);
    priv->record_path = g_strdup (path);
    g_free (priv->record_initial_state);
    priv->record_initial_state = g_strdup (initial_state);
    priv->deterministic = TRUE;

    /* Already running: record from the next tick on */
    if (priv->simulation != NULL)
        lrg_simulation_start_recording (priv->simulation, initial_state);
}

gboolean
lrg_game_template_play_replay (LrgGameTemplate  *self,
                               LrgReplay        *replay,
                               GError          **error)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);
    g_return_val_if_fail (LRG_IS_REPLAY (replay), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    priv = lrg_game_template_get_instance_private (self);

    /* Running: the simulation must already be in the replay's start state */
    if (priv->simulation != NULL &&
        !lrg_replay_check_compatible (replay, priv->simulation, error))
        return FALSE;

    /* Started without a simulation: there is nothing to feed */
    if (priv->simulation == NULL && priv->is_running)
    {
        g_set_error_literal (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_INCOMPATIBLE,
                             "The game was started without deterministic mode");
        return FALSE;
    }

    /* Before startup: configure the simulation the replay was recorded with */
    if (priv->simulation == NULL)
    {
        priv->deterministic = TRUE;
        priv->use_fixed_timestep = TRUE;
        priv->simulation_seed = lrg_replay_get_seed (replay);
        priv->fixed_timestep = lrg_replay_get_fixed_step (replay);
    }

    g_set_object (&priv->playback, replay);
    priv->playback_finished = FALSE;
    g_clear_error (&priv->replay_error);
    return TRUE;
}

gboolean
lrg_game_template_is_replay_finished (LrgGameTemplate  *self,
                                      GError          **error)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), TRUE);

    priv = lrg_game_template_get_instance_private (self);
    if (priv->replay_error != NULL && error != NULL)
        *error = g_error_copy (priv->replay_error);
    return priv->playback == NULL || priv->playback_finished;
}

gboolean
lrg_game_template_run_replay_headless (LrgGameTemplate  *self,
                                       const gchar      *path,
                                       guint64          *final_checksum,
                                       GError          **error)
{
    LrgGameTemplatePrivate *priv;
    g_autoptr(LrgReplay) replay = NULL;
    g_autoptr(LrgHeadlessHost) host = NULL;
    LrgEngine *engine;
    gboolean started_engine = FALSE;
    gboolean ok;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);
    g_return_val_if_fail (path != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    priv = lrg_game_template_get_instance_private (self);
    g_return_val_if_fail (!priv->is_running, FALSE);

    /* 1. Load the replay and configure the template from it */
    replay = lrg_replay_load_from_file (path, error);
    if (replay == NULL || !lrg_game_template_play_replay (self, replay, error))
        return FALSE;
    priv->quit_at_replay_end = TRUE;

    /* 2. An engine without a window, and a host that has none either */
    engine = lrg_engine_get_default ();
    if (!lrg_engine_is_running (engine))
    {
        if (!lrg_engine_startup (engine, error))
            return FALSE;
        started_engine = TRUE;
    }
    host = lrg_headless_host_new (engine, priv->fixed_timestep);

    /* 3. Start the game; startup verifies the replay's initial state */
    ok = lrg_game_template_startup (self, LRG_GAME_HOST (host), error);

    /* 4. Exactly one tick per update, as fast as the CPU allows */
    while (ok && !lrg_game_template_should_quit (self))
        lrg_game_template_update (self, priv->fixed_timestep);

    if (ok && priv->replay_error != NULL)
    {
        g_propagate_error (error, g_steal_pointer (&priv->replay_error));
        ok = FALSE;
    }
    if (ok && final_checksum != NULL)
        *final_checksum = lrg_simulation_checksum (priv->simulation);

    if (priv->is_running)
        lrg_game_template_shutdown_game (self);
    if (started_engine)
        lrg_engine_shutdown (engine);
    return ok;
}

gboolean
lrg_game_template_should_quit (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), TRUE);

    priv = lrg_game_template_get_instance_private (self);

    if (priv->should_quit)
        return TRUE;

    if (priv->window != NULL && lrg_window_should_close (priv->window))
        return TRUE;

    return FALSE;
}

GrlColor *
lrg_game_template_get_background_color (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->background_color;
}

LrgWindow *
lrg_game_template_get_window (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->window;
}

/*
 * template_take_replay_args:
 *
 * Removes the engine's replay options from a main()-style argv and applies
 * them, leaving the rest for the game's own apply_args:
 *
 *   --record FILE           record a replay of this session to FILE
 *   --replay FILE           play FILE back in the window, quit at its end
 *   --replay-headless FILE  play FILE back without a window, as fast as
 *                           possible, verifying checksums; exit 0 or 1
 *   --seed N                simulation seed (deterministic mode)
 *
 * Both "--opt FILE" and "--opt=FILE" spellings are accepted. On success
 * @headless_path is set (owned by the caller) when --replay-headless was
 * given.
 */
static GStrv
template_take_replay_args (LrgGameTemplate  *self,
                           char            **argv,
                           gchar           **headless_path,
                           GError          **error)
{
    static const gchar *const options[] = {
        "--record", "--replay", "--replay-headless", "--seed", NULL
    };
    g_autoptr(GPtrArray) rest = NULL;
    guint i;

    rest = g_ptr_array_new_with_free_func (g_free);
    for (i = 0; argv[i] != NULL; i++)
    {
        const gchar *arg = argv[i];
        const gchar *value = NULL;
        guint o;
        gsize len = 0;

        /* Find which replay option (if any) this argument is */
        for (o = 0; options[o] != NULL; o++)
        {
            len = strlen (options[o]);
            if (i > 0 && strncmp (arg, options[o], len) == 0 &&
                (arg[len] == '\0' || arg[len] == '='))
                break;
        }
        if (options[o] == NULL)
        {
            g_ptr_array_add (rest, g_strdup (arg));
            continue;
        }

        if (arg[len] == '=')
            value = arg + len + 1;
        else if (argv[i + 1] != NULL)
            value = argv[++i];
        if (value == NULL || *value == '\0')
        {
            g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE,
                         "%s needs a value", options[o]);
            return NULL;
        }

        switch (o)
        {
        case 0:
            lrg_game_template_record_replay (self, value, NULL);
            break;
        case 1:
        {
            g_autoptr(LrgReplay) replay = lrg_replay_load_from_file (value, error);
            LrgGameTemplatePrivate *priv = lrg_game_template_get_instance_private (self);

            if (replay == NULL || !lrg_game_template_play_replay (self, replay, error))
                return NULL;
            priv->quit_at_replay_end = TRUE;
            break;
        }
        case 2:
            g_free (*headless_path);
            *headless_path = g_strdup (value);
            break;
        default:
        {
            gchar *end = NULL;
            guint64 seed = g_ascii_strtoull (value, &end, 0);

            if (end == value || *end != '\0')
            {
                g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE,
                             "--seed: '%s' is not a number", value);
                return NULL;
            }
            g_object_set (self, "deterministic", TRUE, "simulation-seed", seed, NULL);
            break;
        }
        }
    }

    g_ptr_array_add (rest, NULL);
    return (GStrv) g_ptr_array_free (g_steal_pointer (&rest), FALSE);
}

gint
lrg_game_run_standalone (LrgGameTemplate *self,
                         int              argc,
                         char           **argv)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgStandaloneHost) host = NULL;
    g_auto(GStrv) game_argv = NULL;
    g_autofree gchar *headless_path = NULL;

    (void) argc;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), 1);

    /* Android data directories, bundled assets and logging (a no-op on
     * other platforms, and when the generated main() already did it) */
    if (!lrg_platform_prepare (&error))
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Platform preparation failed: %s", error->message);
        return 1;
    }

    /* Replay options belong to the engine: take them out first */
    if (argv != NULL)
    {
        game_argv = template_take_replay_args (self, argv, &headless_path, &error);
        if (game_argv == NULL)
        {
            lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Invalid arguments: %s", error->message);
            return 1;
        }
    }

    /* Configure the game from argv before any window/engine work, so a parse
     * error fails fast and module options are applied before startup. argv is a
     * main()-style vector (element 0 = program name), so options begin at [1]. */
    if (game_argv != NULL &&
        !lrg_configurable_apply_args (LRG_CONFIGURABLE (self),
                                      (const gchar *const *) game_argv, &error))
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Invalid arguments: %s",
                     error != NULL ? error->message : "unknown error");
        return 1;
    }

    /* Headless playback: no window at all, exit status is the verdict */
    if (headless_path != NULL)
    {
        guint64 checksum = 0;

        if (!lrg_game_template_run_replay_headless (self, headless_path, &checksum, &error))
        {
            lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Replay %s failed: %s",
                         headless_path, error->message);
            return 1;
        }
        lrg_message (LRG_LOG_DOMAIN_TEMPLATE, "Replay %s OK, final checksum %016"
                     G_GINT64_MODIFIER "x", headless_path, checksum);
        return 0;
    }

    /* The standalone host starts the engine and creates + configures the
     * window from this template's properties. */
    host = lrg_standalone_host_new (self, &error);
    if (host == NULL)
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Standalone host init failed: %s",
                     error != NULL ? error->message : "unknown error");
        return 1;
    }

    if (!lrg_game_template_startup (self, LRG_GAME_HOST (host), &error))
    {
        lrg_warning (LRG_LOG_DOMAIN_TEMPLATE, "Game startup failed: %s",
                     error != NULL ? error->message : "unknown error");
        lrg_standalone_host_teardown (host);
        return 1;
    }

    /* Main loop: simulate, then present the frame through the host. */
    while (!lrg_game_template_should_quit (self))
    {
        gdouble delta;
        guint   dispatched;

        /* Dispatch what the default GLib main context has ready -- timeouts,
         * idles, async (GTask/GIO) completions, file monitors, background
         * save notifications -- without blocking. The loop used to never
         * iterate it, so none of those ever ran in a standalone game. The
         * cap keeps a source that re-arms itself every time from eating the
         * frame. */
        for (dispatched = 0;
             dispatched < LRG_MAIN_CONTEXT_DISPATCH_LIMIT &&
             g_main_context_iteration (NULL, FALSE);
             dispatched++)
            ;

        delta = lrg_game_host_get_frame_delta (LRG_GAME_HOST (host));

        lrg_game_template_update (self, delta);

        lrg_game_host_begin_frame (LRG_GAME_HOST (host));
        lrg_game_host_clear (LRG_GAME_HOST (host),
                             lrg_game_template_get_background_color (self));
        lrg_game_template_render (self);
        lrg_game_host_end_frame (LRG_GAME_HOST (host));
    }

    lrg_game_template_shutdown_game (self);
    lrg_standalone_host_teardown (host);

    return 0;
}

/*
 * lrg_game_template_apply_args:
 * @self: an #LrgGameTemplate
 * @argv: (array zero-terminated=1) (element-type utf8): a %NULL-terminated,
 *   `main()`-style argument vector (element 0 is the program name)
 * @error: (nullable): return location for an error
 *
 * Applies a CLI-style argument vector to @self (see #LrgConfigurable).
 *
 * Returns: %TRUE on success, %FALSE (with @error set) on failure.
 *
 * Since: 0.2
 */
gboolean
lrg_game_template_apply_args (LrgGameTemplate    *self,
                             const gchar *const *argv,
                             GError            **error)
{
    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);

    return lrg_configurable_apply_args (LRG_CONFIGURABLE (self), argv, error);
}

/*
 * lrg_game_template_get_applied_args:
 * @self: an #LrgGameTemplate
 *
 * Gets the most recently applied argument vector (or %NULL if none).
 *
 * Returns: (transfer none) (nullable) (array zero-terminated=1) (element-type utf8):
 *   the applied argument vector, owned by @self.
 *
 * Since: 0.2
 */
const gchar * const *
lrg_game_template_get_applied_args (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);
    return (const gchar * const *) priv->applied_args;
}

/*
 * lrg_game_template_run:
 * @self: an #LrgGameTemplate
 * @argc: argument count from main()
 * @argv: argument vector from main()
 *
 * Runs the game loop. This is the main entry point for template-based games.
 * Initializes all subsystems, runs the game loop, and cleans up on exit.
 * Equivalent to lrg_game_run_standalone().
 *
 * Returns: exit code (0 for success)
 *
 * Since: 1.0
 */
gint
lrg_game_template_run (LrgGameTemplate *self,
                       int              argc,
                       char           **argv)
{
    return lrg_game_run_standalone (self, argc, argv);
}

/*
 * lrg_game_template_quit:
 * @self: an #LrgGameTemplate
 *
 * Signals the game to quit after the current frame.
 *
 * Since: 1.0
 */
void
lrg_game_template_quit (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);
    priv->should_quit = TRUE;
}

/*
 * lrg_game_template_pause:
 * @self: an #LrgGameTemplate
 *
 * Pauses the game by pushing the pause state.
 * Does nothing if already paused.
 *
 * Since: 1.0
 */
void
lrg_game_template_pause (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    LrgGameTemplateClass *klass;
    LrgGameState *pause_state;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->is_paused)
        return;

    klass = LRG_GAME_TEMPLATE_GET_CLASS (self);

    if (klass->create_pause_state != NULL)
    {
        pause_state = klass->create_pause_state (self);

        if (pause_state != NULL)
        {
            priv->is_paused = TRUE;
            lrg_game_template_push_state (self, pause_state);
        }
    }
}

/*
 * lrg_game_template_resume:
 * @self: an #LrgGameTemplate
 *
 * Resumes the game by popping the pause state.
 * Does nothing if not paused.
 *
 * Since: 1.0
 */
void
lrg_game_template_resume (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (!priv->is_paused)
        return;

    priv->is_paused = FALSE;
    lrg_game_template_pop_state (self);
}

/*
 * lrg_game_template_is_paused:
 * @self: an #LrgGameTemplate
 *
 * Checks if the game is currently paused.
 *
 * Returns: %TRUE if paused
 *
 * Since: 1.0
 */
gboolean
lrg_game_template_is_paused (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);

    priv = lrg_game_template_get_instance_private (self);

    return priv->is_paused;
}

/*
 * lrg_game_template_push_state:
 * @self: an #LrgGameTemplate
 * @state: (transfer full): state to push
 *
 * Pushes a new state onto the state stack.
 *
 * Since: 1.0
 */
void
lrg_game_template_push_state (LrgGameTemplate *self,
                              LrgGameState    *state)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (LRG_IS_GAME_STATE (state));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->in_state_transition)
    {
        /* Defer until after current transition */
        LrgDeferredStateOp *op;

        op = lrg_deferred_state_op_new (LRG_STATE_OP_PUSH, state);
        g_ptr_array_add (priv->deferred_state_ops, op);
        g_object_unref (state); /* Op took a ref, release caller's ref */
        return;
    }

    lrg_game_state_manager_push (priv->state_manager, state);
}

/*
 * lrg_game_template_pop_state:
 * @self: an #LrgGameTemplate
 *
 * Pops the current state from the stack.
 *
 * Since: 1.0
 */
void
lrg_game_template_pop_state (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->in_state_transition)
    {
        /* Defer until after current transition */
        LrgDeferredStateOp *op;

        op = lrg_deferred_state_op_new (LRG_STATE_OP_POP, NULL);
        g_ptr_array_add (priv->deferred_state_ops, op);
        return;
    }

    lrg_game_state_manager_pop (priv->state_manager);
}

/*
 * lrg_game_template_replace_state:
 * @self: an #LrgGameTemplate
 * @state: (transfer full): new state
 *
 * Replaces the current state with a new one.
 *
 * Since: 1.0
 */
void
lrg_game_template_replace_state (LrgGameTemplate *self,
                                 LrgGameState    *state)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (LRG_IS_GAME_STATE (state));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->in_state_transition)
    {
        /* Defer until after current transition */
        LrgDeferredStateOp *op;

        op = lrg_deferred_state_op_new (LRG_STATE_OP_REPLACE, state);
        g_ptr_array_add (priv->deferred_state_ops, op);
        g_object_unref (state); /* Op took a ref, release caller's ref */
        return;
    }

    lrg_game_state_manager_replace (priv->state_manager, state);
}

/*
 * lrg_game_template_get_current_state:
 * @self: an #LrgGameTemplate
 *
 * Gets the currently active state.
 *
 * Returns: (transfer none) (nullable): the current state
 *
 * Since: 1.0
 */
LrgGameState *
lrg_game_template_get_current_state (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return lrg_game_state_manager_get_current (priv->state_manager);
}

/*
 * lrg_game_template_get_engine:
 * @self: an #LrgGameTemplate
 *
 * Gets the engine singleton.
 *
 * Returns: (transfer none): the engine
 *
 * Since: 1.0
 */
LrgEngine *
lrg_game_template_get_engine (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->engine;
}

/*
 * lrg_game_template_get_settings:
 * @self: an #LrgGameTemplate
 *
 * Gets the settings instance.
 *
 * Returns: (transfer none) (nullable): the settings
 *
 * Since: 1.0
 */
LrgSettings *
lrg_game_template_get_settings (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->settings;
}

/*
 * lrg_game_template_get_input_map:
 * @self: an #LrgGameTemplate
 *
 * Gets the input map.
 *
 * Returns: (transfer none): the input map
 *
 * Since: 1.0
 */
LrgInputMap *
lrg_game_template_get_input_map (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->input_map;
}

/*
 * lrg_game_template_get_state_manager:
 * @self: an #LrgGameTemplate
 *
 * Gets the state manager.
 *
 * Returns: (transfer none): the state manager
 *
 * Since: 1.0
 */
LrgGameStateManager *
lrg_game_template_get_state_manager (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->state_manager;
}

/*
 * lrg_game_template_get_event_bus:
 * @self: an #LrgGameTemplate
 *
 * Gets the event bus.
 *
 * Returns: (transfer none): the event bus
 *
 * Since: 1.0
 */
LrgEventBus *
lrg_game_template_get_event_bus (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->event_bus;
}

/*
 * lrg_game_template_get_theme:
 * @self: an #LrgGameTemplate
 *
 * Gets the UI theme.
 *
 * Returns: (transfer none): the theme
 *
 * Since: 1.0
 */
LrgTheme *
lrg_game_template_get_theme (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->theme;
}

/*
 * lrg_game_template_hit_stop:
 * @self: an #LrgGameTemplate
 * @duration: freeze duration in seconds
 *
 * Applies a brief freeze (hit stop) effect. Game time is paused
 * for the specified duration while real time continues.
 * Useful for combat impact feedback.
 *
 * Since: 1.0
 */
void
lrg_game_template_hit_stop (LrgGameTemplate *self,
                            gdouble          duration)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (duration >= 0.0);

    priv = lrg_game_template_get_instance_private (self);

    /* Save current time scale and set hit stop */
    if (priv->hit_stop_remaining <= 0)
    {
        priv->saved_time_scale = priv->time_scale;
    }

    priv->hit_stop_remaining = duration;
}

/*
 * lrg_game_template_get_time_scale:
 * @self: an #LrgGameTemplate
 *
 * Gets the current time scale multiplier.
 *
 * Returns: time scale (1.0 = normal speed)
 *
 * Since: 1.0
 */
gdouble
lrg_game_template_get_time_scale (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), 1.0);

    priv = lrg_game_template_get_instance_private (self);

    return priv->time_scale;
}

/*
 * lrg_game_template_set_time_scale:
 * @self: an #LrgGameTemplate
 * @scale: time scale multiplier
 *
 * Sets the time scale multiplier for slow-motion or fast-forward effects.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_time_scale (LrgGameTemplate *self,
                                  gdouble          scale)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (scale >= 0.0);

    priv = lrg_game_template_get_instance_private (self);

    priv->time_scale = scale;

    /* Also update saved time scale if not in hit stop */
    if (priv->hit_stop_remaining <= 0)
        priv->saved_time_scale = scale;
}

/*
 * lrg_game_template_get_interpolation_alpha:
 * @self: an #LrgGameTemplate
 *
 * Gets the interpolation alpha for render interpolation.
 * This is the fraction of a fixed timestep that has elapsed
 * since the last fixed update.
 *
 * Returns: interpolation alpha (0.0 to 1.0)
 *
 * Since: 1.0
 */
gdouble
lrg_game_template_get_interpolation_alpha (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), 0.0);

    priv = lrg_game_template_get_instance_private (self);

    return priv->interpolation_alpha;
}

/*
 * lrg_game_template_get_title:
 * @self: an #LrgGameTemplate
 *
 * Gets the window title.
 *
 * Returns: (transfer none): the window title
 *
 * Since: 1.0
 */
const gchar *
lrg_game_template_get_title (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);

    priv = lrg_game_template_get_instance_private (self);

    return priv->title;
}

/*
 * lrg_game_template_set_title:
 * @self: an #LrgGameTemplate
 * @title: new window title
 *
 * Sets the window title.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_title (LrgGameTemplate *self,
                             const gchar     *title)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    g_free (priv->title);
    priv->title = g_strdup (title);

    /* Update window title if window exists */
    if (priv->window != NULL)
    {
        lrg_window_set_title (priv->window, title);
    }
}

/*
 * lrg_game_template_get_window_size:
 * @self: an #LrgGameTemplate
 * @width: (out) (optional): return location for width
 * @height: (out) (optional): return location for height
 *
 * Gets the current window size.
 *
 * Since: 1.0
 */
void
lrg_game_template_get_window_size (LrgGameTemplate *self,
                                   gint            *width,
                                   gint            *height)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->window != NULL)
    {
        if (width != NULL)
            *width = lrg_window_get_width (priv->window);
        if (height != NULL)
            *height = lrg_window_get_height (priv->window);
    }
    else
    {
        if (width != NULL)
            *width = priv->window_width;
        if (height != NULL)
            *height = priv->window_height;
    }
}

/*
 * lrg_game_template_set_window_size:
 * @self: an #LrgGameTemplate
 * @width: the new window width in pixels
 * @height: the new window height in pixels
 *
 * Sets the window size. This only works in windowed mode when
 * the game is running.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_window_size (LrgGameTemplate *self,
                                   gint             width,
                                   gint             height)
{
    LrgGameTemplatePrivate *priv;
    GrlWindow *raw_window;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (width > 0);
    g_return_if_fail (height > 0);

    priv = lrg_game_template_get_instance_private (self);

    /* Update stored config values */
    priv->window_width = width;
    priv->window_height = height;

    /* If window exists, apply to actual window */
    if (priv->window != NULL)
    {
        raw_window = lrg_grl_window_get_grl_window (LRG_GRL_WINDOW (priv->window));
        grl_window_set_size (raw_window, width, height);
    }

    /* Emit signal so subclasses can update immediately */
    g_signal_emit (self, signals[SIGNAL_WINDOW_SIZE_CHANGED], 0, width, height);
}

/*
 * lrg_game_template_toggle_fullscreen:
 * @self: an #LrgGameTemplate
 *
 * Toggles fullscreen mode. In fullscreen, the window uses
 * the monitor's native resolution.
 *
 * Since: 1.0
 */
void
lrg_game_template_toggle_fullscreen (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->window != NULL)
        lrg_grl_window_toggle_fullscreen (LRG_GRL_WINDOW (priv->window));
}

/*
 * lrg_game_template_is_fullscreen:
 * @self: an #LrgGameTemplate
 *
 * Checks if the window is in fullscreen mode.
 *
 * Returns: %TRUE if fullscreen
 *
 * Since: 1.0
 */
gboolean
lrg_game_template_is_fullscreen (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;
    GrlWindow *raw_window;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);

    priv = lrg_game_template_get_instance_private (self);

    if (priv->window == NULL)
        return FALSE;

    raw_window = lrg_grl_window_get_grl_window (LRG_GRL_WINDOW (priv->window));
    return grl_window_is_fullscreen (raw_window);
}

/*
 * lrg_game_template_has_focus:
 * @self: an #LrgGameTemplate
 *
 * Checks if the window has focus.
 *
 * Returns: %TRUE if focused
 *
 * Since: 1.0
 */
gboolean
lrg_game_template_has_focus (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);

    priv = lrg_game_template_get_instance_private (self);

    return priv->has_focus;
}

/* ========================================================================== */
/* Screen Shake                                                               */
/* ========================================================================== */

static void
template_ensure_screen_shake (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    priv = lrg_game_template_get_instance_private (self);

    if (priv->screen_shake == NULL)
    {
        priv->screen_shake = lrg_screen_shake_new ();
        lrg_screen_shake_set_decay (priv->screen_shake, priv->default_shake_decay);
        lrg_screen_shake_set_max_offset (priv->screen_shake,
                                          priv->default_shake_max_offset_x,
                                          priv->default_shake_max_offset_y);
        lrg_screen_shake_set_frequency (priv->screen_shake, priv->default_shake_frequency);
    }
}

/*
 * lrg_game_template_shake:
 * @self: an #LrgGameTemplate
 * @trauma: trauma amount to add (0.0 to 1.0)
 *
 * Adds screen shake trauma.
 *
 * Since: 1.0
 */
void
lrg_game_template_shake (LrgGameTemplate *self,
                          gfloat           trauma)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    template_ensure_screen_shake (self);

    lrg_screen_shake_add_trauma (priv->screen_shake, trauma);
}

/*
 * lrg_game_template_shake_with_params:
 * @self: an #LrgGameTemplate
 * @trauma: trauma amount to add (0.0 to 1.0)
 * @decay: decay rate per second
 * @frequency: shake frequency in Hz
 *
 * Adds screen shake with custom parameters.
 *
 * Since: 1.0
 */
void
lrg_game_template_shake_with_params (LrgGameTemplate *self,
                                      gfloat           trauma,
                                      gfloat           decay,
                                      gfloat           frequency)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    template_ensure_screen_shake (self);

    lrg_screen_shake_set_decay (priv->screen_shake, decay);
    lrg_screen_shake_set_frequency (priv->screen_shake, frequency);
    lrg_screen_shake_add_trauma (priv->screen_shake, trauma);
}

/*
 * lrg_game_template_get_shake_offset:
 * @self: an #LrgGameTemplate
 * @x: (out) (optional): return location for X offset
 * @y: (out) (optional): return location for Y offset
 *
 * Gets the current screen shake offset.
 *
 * Since: 1.0
 */
void
lrg_game_template_get_shake_offset (LrgGameTemplate *self,
                                     gfloat          *x,
                                     gfloat          *y)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    if (priv->screen_shake != NULL)
    {
        lrg_screen_shake_get_current_offset (priv->screen_shake, x, y);
    }
    else
    {
        if (x != NULL)
            *x = 0.0f;
        if (y != NULL)
            *y = 0.0f;
    }
}

/* ========================================================================== */
/* Audio Helpers                                                              */
/* ========================================================================== */

/*
 * lrg_game_template_set_sound_bank:
 * @self: an #LrgGameTemplate
 * @bank: (transfer none): the sound bank to use
 *
 * Sets the default sound bank for play_sound convenience methods.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_sound_bank (LrgGameTemplate *self,
                                   gpointer         bank)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    /* Not taking ownership - just storing reference */
    priv->default_sound_bank = (LrgSoundBank *)bank;
}

/*
 * lrg_game_template_play_sound:
 * @self: an #LrgGameTemplate
 * @sound_name: name of the sound in the default bank
 *
 * Plays a sound from the default sound bank.
 *
 * Returns: %TRUE if the sound was found and played
 *
 * Since: 1.0
 */
gboolean
lrg_game_template_play_sound (LrgGameTemplate *self,
                               const gchar     *sound_name)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);
    g_return_val_if_fail (sound_name != NULL, FALSE);

    priv = lrg_game_template_get_instance_private (self);

    if (priv->default_sound_bank == NULL)
    {
        lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
                   "No sound bank set - cannot play '%s'", sound_name);
        return FALSE;
    }

    return lrg_sound_bank_play (priv->default_sound_bank, sound_name);
}

/*
 * lrg_game_template_play_sound_varied:
 * @self: an #LrgGameTemplate
 * @sound_name: name of the sound in the default bank
 * @pitch_variance: pitch variance in semitones (±)
 * @volume_variance: volume variance as fraction (±)
 *
 * Plays a sound with random pitch and volume variation.
 *
 * Returns: %TRUE if the sound was found and played
 *
 * Since: 1.0
 */
gboolean
lrg_game_template_play_sound_varied (LrgGameTemplate *self,
                                      const gchar     *sound_name,
                                      gfloat           pitch_variance,
                                      gfloat           volume_variance)
{
    LrgGameTemplatePrivate *priv;
    GrlSound *sound;
    gfloat pitch;
    gfloat volume;
    gfloat semitones;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), FALSE);
    g_return_val_if_fail (sound_name != NULL, FALSE);

    priv = lrg_game_template_get_instance_private (self);

    if (priv->default_sound_bank == NULL)
    {
        lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
                   "No sound bank set - cannot play '%s'", sound_name);
        return FALSE;
    }

    sound = lrg_sound_bank_get (priv->default_sound_bank, sound_name);
    if (sound == NULL)
    {
        lrg_debug (LRG_LOG_DOMAIN_TEMPLATE,
                   "Sound '%s' not found in bank", sound_name);
        return FALSE;
    }

    /* Calculate randomized pitch: 2^(semitones/12) */
    semitones = (gfloat)g_random_double_range (-pitch_variance, pitch_variance);
    pitch = powf (2.0f, semitones / 12.0f);

    /* Calculate randomized volume */
    volume = 1.0f + (gfloat)g_random_double_range (-volume_variance, volume_variance);
    if (volume < 0.0f)
        volume = 0.0f;

    /* Play with modified pitch and volume */
    grl_sound_set_pitch (sound, pitch);
    grl_sound_set_volume (sound, volume);
    grl_sound_play_multi (sound);

    /* Reset to defaults after playing */
    grl_sound_set_pitch (sound, 1.0f);
    grl_sound_set_volume (sound, 1.0f);

    return TRUE;
}

/* ========================================================================== */
/* Camera Juice                                                               */
/* ========================================================================== */

/*
 * lrg_game_template_camera_zoom_pulse:
 * @self: an #LrgGameTemplate
 * @zoom_delta: amount to change zoom by
 * @duration: duration in seconds to return to normal
 *
 * Creates a quick zoom pulse effect.
 *
 * Since: 1.0
 */
void
lrg_game_template_camera_zoom_pulse (LrgGameTemplate *self,
                                      gfloat           zoom_delta,
                                      gfloat           duration)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));
    g_return_if_fail (duration > 0.0f);

    priv = lrg_game_template_get_instance_private (self);

    /* Store original zoom (assume 1.0 if not in a pulse already) */
    if (priv->camera_zoom_pulse_timer <= 0.0f)
    {
        priv->camera_zoom_pulse_original = 1.0f;
    }

    priv->camera_zoom_pulse_target = priv->camera_zoom_pulse_original + zoom_delta;
    priv->camera_zoom_pulse_duration = duration;
    priv->camera_zoom_pulse_timer = duration;
}

/*
 * lrg_game_template_set_camera_follow:
 * @self: an #LrgGameTemplate
 * @enabled: whether to enable camera follow
 * @smoothing: smoothing factor (0.0 = instant, 1.0 = very slow)
 *
 * Enables or disables smooth camera following.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_camera_follow (LrgGameTemplate *self,
                                      gboolean         enabled,
                                      gfloat           smoothing)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    priv->camera_follow_enabled = enabled;
    priv->camera_follow_smoothing = CLAMP (smoothing, 0.0f, 1.0f);
}

/*
 * lrg_game_template_set_camera_deadzone:
 * @self: an #LrgGameTemplate
 * @deadzone_x: horizontal deadzone size
 * @deadzone_y: vertical deadzone size
 *
 * Sets the camera deadzone.
 *
 * Since: 1.0
 */
void
lrg_game_template_set_camera_deadzone (LrgGameTemplate *self,
                                        gfloat           deadzone_x,
                                        gfloat           deadzone_y)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    priv->camera_deadzone_x = deadzone_x;
    priv->camera_deadzone_y = deadzone_y;
}

/*
 * lrg_game_template_update_camera_follow_target:
 * @self: an #LrgGameTemplate
 * @target_x: target X position
 * @target_y: target Y position
 *
 * Updates the camera follow target position.
 *
 * Since: 1.0
 */
void
lrg_game_template_update_camera_follow_target (LrgGameTemplate *self,
                                                gfloat           target_x,
                                                gfloat           target_y)
{
    LrgGameTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    /* Set in fixed_update, the target is interpolated like an object */
    if (grl_interpolation_track_begin_write (&priv->camera_follow_interp))
    {
        priv->camera_follow_prev_x = priv->camera_follow_target_x;
        priv->camera_follow_prev_y = priv->camera_follow_target_y;
    }
    grl_interpolation_track_write_float (&priv->camera_follow_interp,
                                         &priv->camera_follow_target_x,
                                         &priv->camera_follow_prev_x,
                                         target_x);
    grl_interpolation_track_write_float (&priv->camera_follow_interp,
                                         &priv->camera_follow_target_y,
                                         &priv->camera_follow_prev_y,
                                         target_y);
}

/*
 * lrg_game_template_get_camera_position:
 * @self: an #LrgGameTemplate
 * @x: (out) (optional): return location for camera X
 * @y: (out) (optional): return location for camera Y
 *
 * Gets the current camera position (after follow and shake).
 *
 * Since: 1.0
 */
void
lrg_game_template_get_camera_position (LrgGameTemplate *self,
                                        gfloat          *x,
                                        gfloat          *y)
{
    LrgGameTemplatePrivate *priv;
    gfloat cam_x;
    gfloat cam_y;
    gfloat shake_x;
    gfloat shake_y;

    g_return_if_fail (LRG_IS_GAME_TEMPLATE (self));

    priv = lrg_game_template_get_instance_private (self);

    /* Start with follow target if enabled, otherwise 0 */
    if (priv->camera_follow_enabled)
    {
        gfloat alpha;

        /* The view follows the drawn (interpolated) target */
        cam_x = priv->camera_follow_target_x;
        cam_y = priv->camera_follow_target_y;
        if (grl_interpolation_track_get_blend (&priv->camera_follow_interp, &alpha))
        {
            cam_x = grl_interpolation_lerp (priv->camera_follow_prev_x, cam_x, alpha);
            cam_y = grl_interpolation_lerp (priv->camera_follow_prev_y, cam_y, alpha);
        }
    }
    else
    {
        cam_x = 0.0f;
        cam_y = 0.0f;
    }

    /* Add shake offset */
    lrg_game_template_get_shake_offset (self, &shake_x, &shake_y);
    cam_x += shake_x;
    cam_y += shake_y;

    if (x != NULL)
        *x = cam_x;
    if (y != NULL)
        *y = cam_y;
}

LrgTimerManager *
lrg_game_template_get_timer_manager (LrgGameTemplate *self)
{
    LrgGameTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_GAME_TEMPLATE (self), NULL);
    priv = lrg_game_template_get_instance_private (self);
    return priv->timer_manager;
}
