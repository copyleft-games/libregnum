/* lrg-fps-template.c - First-person shooter game template implementation
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-fps-template.h"
#include "lrg-game-3d-template-private.h"
#include "lrg-template-level-private.h"
#include "lrg-weapon-damage.h"
#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"

#include <graylib.h>
#include <raylib.h>
#include <math.h>

/* Default values */
#define LRG_FPS_DEFAULT_WALK_SPEED       (5.0f)
#define LRG_FPS_DEFAULT_SPRINT_MULT      (1.8f)
#define LRG_FPS_DEFAULT_CROUCH_MULT      (0.5f)
#define LRG_FPS_DEFAULT_JUMP_HEIGHT      (1.5f)
#define LRG_FPS_DEFAULT_GRAVITY          (20.0f)
#define LRG_FPS_DEFAULT_STANDING_HEIGHT  (1.7f)
#define LRG_FPS_DEFAULT_CROUCH_HEIGHT    (0.9f)
#define LRG_FPS_DEFAULT_MAX_HEALTH       (100.0f)
#define LRG_FPS_DEFAULT_MAX_ARMOR        (100.0f)
#define LRG_FPS_DEFAULT_HEAD_BOB_SPEED   (10.0f)
#define LRG_FPS_DEFAULT_HEAD_BOB_AMOUNT  (0.05f)
#define LRG_FPS_DEFAULT_FLOOR_Y          (0.0f)

typedef struct
{
    /* Position */
    gfloat pos_x;
    gfloat pos_y;
    gfloat pos_z;
    gfloat vel_y;   /* Vertical velocity for gravity/jump */

    /* Movement settings */
    gfloat walk_speed;
    gfloat sprint_multiplier;
    gfloat crouch_multiplier;
    gfloat jump_height;
    gfloat gravity;

    /* Heights */
    gfloat standing_height;
    gfloat crouch_height;
    gfloat current_height;
    gfloat target_height;

    /* Posture/state */
    LrgFPSPosture posture;
    gboolean is_sprinting;
    gboolean on_ground;
    gboolean is_dead;

    /* Health/Armor */
    gfloat health;
    gfloat max_health;
    gfloat armor;
    gfloat max_armor;

    /* Weapon */
    gint current_weapon;
    gint ammo;
    gboolean is_reloading;
    gfloat reload_timer;

    /* Head bob */
    gboolean head_bob_enabled;
    gfloat head_bob_intensity;
    gfloat head_bob_timer;

    /* Crosshair */
    gboolean crosshair_visible;

    /* Input state */
    gfloat move_x;
    gfloat move_z;
    gboolean jump_pressed;
    gboolean sprint_held;
    gboolean crouch_held;
    gboolean fire_pressed;
    gboolean fire_secondary;
    gboolean reload_pressed;

    /* Environment damage (0.17): all unused while destruction_world is NULL */
    LrgDestructionWorld *destruction_world;
    LrgWeaponDamage     *weapon_damage;     /* never NULL */
    gboolean             step_destruction;
    guint64              shot_count;        /* shots fired at a world: the shot seed */

    /* The player in a level (0.56): all unused while nothing of it is asked for */
    LrgTemplateLevel      level;
    LrgTemplateLevelInput input;
} LrgFPSTemplatePrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgFPSTemplate, lrg_fps_template,
                            LRG_TYPE_GAME_3D_TEMPLATE)

/* Property IDs */
enum
{
    PROP_0,
    PROP_WALK_SPEED,
    PROP_SPRINT_MULTIPLIER,
    PROP_CROUCH_MULTIPLIER,
    PROP_JUMP_HEIGHT,
    PROP_GRAVITY,
    PROP_STANDING_HEIGHT,
    PROP_CROUCH_HEIGHT,
    PROP_HEALTH,
    PROP_MAX_HEALTH,
    PROP_ARMOR,
    PROP_HEAD_BOB_ENABLED,
    PROP_HEAD_BOB_INTENSITY,
    PROP_CROSSHAIR_VISIBLE,
    PROP_DESTRUCTION_WORLD,
    PROP_WEAPON_DAMAGE,
    PROP_STEP_DESTRUCTION,
    PROP_LEVEL_STEPS,
    PROP_LEVEL_GUNS,
    PROP_LEVEL_GRENADES,
    PROP_STEP_LEVEL,
    PROP_VIEW_KICK,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Signal IDs */
enum
{
    SIGNAL_FIRED,
    SIGNAL_RELOADED,
    SIGNAL_WEAPON_SWITCHED,
    SIGNAL_JUMPED,
    SIGNAL_LANDED,
    SIGNAL_DAMAGED,
    SIGNAL_DIED,
    SIGNAL_POSTURE_CHANGED,
    SIGNAL_ENVIRONMENT_HIT,
    SIGNAL_SLIPPED,
    SIGNAL_FELL,
    SIGNAL_JAMMED,
    SIGNAL_GRENADE_THROWN,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * Helper Functions
 * ========================================================================== */

static gfloat
calculate_jump_velocity (gfloat gravity,
                         gfloat jump_height)
{
    return sqrtf (2.0f * gravity * jump_height);
}

/* ==========================================================================
 * Virtual Method Implementations
 * ========================================================================== */

static gboolean
lrg_fps_template_real_on_fire (LrgFPSTemplate *self,
                               gboolean        is_primary)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    /* A gun of the level has fired by itself: its bullet is on the way,
     * and its own magazine counts */
    if (_lrg_template_level_has_gun (&priv->level))
    {
        g_signal_emit (self, signals[SIGNAL_FIRED], 0, is_primary);
        return TRUE;
    }

    if (priv->is_reloading || priv->is_dead)
        return FALSE;

    if (priv->ammo <= 0)
        return FALSE;

    priv->ammo--;
    g_signal_emit (self, signals[SIGNAL_FIRED], 0, is_primary);

    /* The primary fire also damages the environment when a destruction
     * world is set (nothing happens without one) */
    if (is_primary && priv->destruction_world != NULL)
        lrg_fps_template_shoot_environment (self);

    return TRUE;
}

static gboolean
lrg_fps_template_real_on_reload (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    if (_lrg_template_level_has_gun (&priv->level))
    {
        if (priv->is_dead || !_lrg_template_level_start_reload (&priv->level))
            return FALSE;
        g_signal_emit (self, signals[SIGNAL_RELOADED], 0);
        return TRUE;
    }

    if (priv->is_reloading || priv->is_dead)
        return FALSE;

    priv->is_reloading = TRUE;
    priv->reload_timer = 2.0f;  /* 2 second reload by default */

    g_signal_emit (self, signals[SIGNAL_RELOADED], 0);
    return TRUE;
}

static void
lrg_fps_template_real_on_weapon_switch (LrgFPSTemplate *self,
                                        gint            weapon_index)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    if (priv->is_dead)
        return;

    priv->current_weapon = weapon_index;
    priv->is_reloading = FALSE;

    g_signal_emit (self, signals[SIGNAL_WEAPON_SWITCHED], 0, weapon_index);
}

static void
lrg_fps_template_real_on_jump (LrgFPSTemplate *self)
{
    g_signal_emit (self, signals[SIGNAL_JUMPED], 0);
}

static void
lrg_fps_template_real_on_land (LrgFPSTemplate *self,
                               gfloat          fall_velocity)
{
    g_signal_emit (self, signals[SIGNAL_LANDED], 0, fall_velocity);
}

static void
lrg_fps_template_real_on_damage (LrgFPSTemplate *self,
                                 gfloat          amount,
                                 gfloat          source_x,
                                 gfloat          source_y,
                                 gfloat          source_z)
{
    g_signal_emit (self, signals[SIGNAL_DAMAGED], 0, amount, source_x, source_y, source_z);
}

static void
lrg_fps_template_real_on_death (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);
    priv->is_dead = TRUE;

    g_signal_emit (self, signals[SIGNAL_DIED], 0);
}

static void
lrg_fps_template_real_on_posture_changed (LrgFPSTemplate *self,
                                          LrgFPSPosture   old_posture,
                                          LrgFPSPosture   new_posture)
{
    g_signal_emit (self, signals[SIGNAL_POSTURE_CHANGED], 0, old_posture, new_posture);
}

static void
lrg_fps_template_real_on_slip (LrgFPSTemplate *self,
                               guint           side)
{
    g_signal_emit (self, signals[SIGNAL_SLIPPED], 0, side);
}

static void
lrg_fps_template_real_on_fall (LrgFPSTemplate *self)
{
    g_signal_emit (self, signals[SIGNAL_FELL], 0);
}

static void
lrg_fps_template_real_on_jam (LrgFPSTemplate *self,
                              LrgActionJam    jam)
{
    g_signal_emit (self, signals[SIGNAL_JAMMED], 0, jam);
}

static void
lrg_fps_template_real_on_grenade_thrown (LrgFPSTemplate *self,
                                         LrgEntity3D    *grenade)
{
    g_signal_emit (self, signals[SIGNAL_GRENADE_THROWN], 0, grenade);
}

/* How high the eye is above the feet, with posture and head bob. */
static gfloat
update_eye_height (LrgFPSTemplate *self,
                   gdouble         delta)
{
    LrgFPSTemplatePrivate *priv;
    gfloat cam_y;
    gfloat bob_offset;

    priv = lrg_fps_template_get_instance_private (self);

    /* Update height based on posture */
    switch (priv->posture)
    {
        case LRG_FPS_POSTURE_STANDING:
            priv->target_height = priv->standing_height;
            break;
        case LRG_FPS_POSTURE_CROUCHING:
            priv->target_height = priv->crouch_height;
            break;
        case LRG_FPS_POSTURE_PRONE:
            priv->target_height = priv->crouch_height * 0.5f;
            break;
    }

    /* Smooth height transition */
    priv->current_height += (priv->target_height - priv->current_height) * 0.2f;

    /* Head bob */
    if (priv->head_bob_enabled && priv->on_ground &&
        (priv->move_x != 0.0f || priv->move_z != 0.0f))
    {
        gfloat bob_speed;

        bob_speed = LRG_FPS_DEFAULT_HEAD_BOB_SPEED;
        if (priv->is_sprinting)
            bob_speed *= 1.5f;

        priv->head_bob_timer += bob_speed * (gfloat)delta;
    }
    else
    {
        /* Settle head bob when not moving */
        priv->head_bob_timer *= 0.9f;
    }

    cam_y = priv->pos_y + priv->current_height;

    /* Apply head bob */
    if (priv->head_bob_enabled && priv->head_bob_intensity > 0.0f)
    {
        bob_offset = sinf (priv->head_bob_timer) *
                     LRG_FPS_DEFAULT_HEAD_BOB_AMOUNT *
                     priv->head_bob_intensity;
        cam_y += bob_offset;
    }

    return cam_y;
}

/* ==========================================================================
 * In a level (0.56)
 * ========================================================================== */

/* Where the player looks, without the kick of a gun. */
static void
get_view (LrgFPSTemplate *self,
          gfloat         *out)
{
    gfloat yaw;
    gfloat pitch;

    yaw = lrg_game_3d_template_get_yaw (LRG_GAME_3D_TEMPLATE (self)) * (gfloat)(G_PI / 180.0);
    pitch = lrg_game_3d_template_get_pitch (LRG_GAME_3D_TEMPLATE (self)) * (gfloat)(G_PI / 180.0);
    out[0] = cosf (pitch) * sinf (yaw);
    out[1] = sinf (pitch);
    out[2] = cosf (pitch) * cosf (yaw);
}

/* The eye of the player's body, or where one would be. */
static void
get_eye (LrgFPSTemplate *self,
         gfloat         *out)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

    if (_lrg_template_level_get_eye (&priv->level, out))
        return;
    out[0] = priv->pos_x;
    out[1] = priv->pos_y + priv->current_height;
    out[2] = priv->pos_z;
}

/* The feet of the player: the level says what comes of what they want. */
static void
walk_in_level (LrgFPSTemplate *self,
               gdouble         delta)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (self);
    const LrgTemplateLevelInput *input = &priv->input;
    const gfloat yaw = lrg_game_3d_template_get_yaw (LRG_GAME_3D_TEMPLATE (self)) * (gfloat)(G_PI / 180.0);
    gfloat speed;
    gfloat wish[2];
    gfloat pos[3];
    gfloat landed;

    speed = priv->walk_speed;
    if (priv->is_sprinting && priv->posture == LRG_FPS_POSTURE_STANDING)
        speed *= priv->sprint_multiplier;
    else if (priv->posture == LRG_FPS_POSTURE_CROUCHING)
        speed *= priv->crouch_multiplier;
    else if (priv->posture == LRG_FPS_POSTURE_PRONE)
        speed *= priv->crouch_multiplier * 0.5f;
    else if (input->sneak || input->aim)
        speed *= 0.6f;

    /* the right of who looks along +Z is -X */
    wish[0] = (sinf (yaw) * input->ahead - cosf (yaw) * input->right) * speed;
    wish[1] = (cosf (yaw) * input->ahead + sinf (yaw) * input->right) * speed;

    if (input->jump && priv->on_ground && priv->posture != LRG_FPS_POSTURE_PRONE)
    {
        priv->vel_y = calculate_jump_velocity (priv->gravity, priv->jump_height);
        priv->on_ground = FALSE;

        if (klass->on_jump != NULL)
            klass->on_jump (self);
    }

    pos[0] = priv->pos_x;
    pos[1] = priv->pos_y;
    pos[2] = priv->pos_z;
    landed = _lrg_template_level_walk (&priv->level, pos, &priv->vel_y, &priv->on_ground, wish,
                                       lrg_game_3d_template_get_yaw (LRG_GAME_3D_TEMPLATE (self)),
                                       priv->posture != LRG_FPS_POSTURE_STANDING,
                                       input->sneak, priv->gravity, (gfloat)delta);
    priv->pos_x = pos[0];
    priv->pos_y = pos[1];
    priv->pos_z = pos[2];
    if (landed > 0.0f && klass->on_land != NULL)
        klass->on_land (self, -landed);
}

static void
lrg_fps_template_real_update_movement (LrgFPSTemplate *self,
                                       gdouble         delta)
{
    LrgFPSTemplateClass *klass;
    LrgFPSTemplatePrivate *priv;
    LrgCamera3D *camera;
    gfloat yaw;
    gfloat yaw_rad;
    gfloat move_speed;
    gfloat forward_x;
    gfloat forward_z;
    gfloat right_x;
    gfloat right_z;
    gfloat dx;
    gfloat dz;
    gboolean was_on_ground;
    gfloat old_vel_y;

    priv = lrg_fps_template_get_instance_private (self);
    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);

    if (priv->is_dead)
        return;

    if (_lrg_template_level_is_on (&priv->level))
    {
        walk_in_level (self, delta);
        return;
    }

    camera = lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self));
    if (camera == NULL)
        return;

    /* Get camera yaw for movement direction */
    yaw = lrg_game_3d_template_get_yaw (LRG_GAME_3D_TEMPLATE (self));
    yaw_rad = yaw * (gfloat)G_PI / 180.0f;

    /* Calculate forward and right vectors (horizontal plane only) */
    forward_x = sinf (yaw_rad);
    forward_z = cosf (yaw_rad);
    right_x = cosf (yaw_rad);
    right_z = -sinf (yaw_rad);

    /* Calculate movement speed */
    move_speed = priv->walk_speed;

    if (priv->is_sprinting && priv->on_ground && priv->posture == LRG_FPS_POSTURE_STANDING)
        move_speed *= priv->sprint_multiplier;

    if (priv->posture == LRG_FPS_POSTURE_CROUCHING)
        move_speed *= priv->crouch_multiplier;
    else if (priv->posture == LRG_FPS_POSTURE_PRONE)
        move_speed *= priv->crouch_multiplier * 0.5f;

    /* Calculate movement delta */
    dx = (forward_x * priv->move_z + right_x * priv->move_x) * move_speed * (gfloat)delta;
    dz = (forward_z * priv->move_z + right_z * priv->move_x) * move_speed * (gfloat)delta;

    priv->pos_x += dx;
    priv->pos_z += dz;

    /* Gravity and jumping */
    was_on_ground = priv->on_ground;
    old_vel_y = priv->vel_y;

    /* Check for jump */
    if (priv->jump_pressed && priv->on_ground && priv->posture != LRG_FPS_POSTURE_PRONE)
    {
        priv->vel_y = calculate_jump_velocity (priv->gravity, priv->jump_height);
        priv->on_ground = FALSE;

        if (klass->on_jump != NULL)
            klass->on_jump (self);
    }

    /* Apply gravity */
    if (!priv->on_ground)
    {
        priv->vel_y -= priv->gravity * (gfloat)delta;
        priv->pos_y += priv->vel_y * (gfloat)delta;
    }

    /* Ground check */
    if (klass->check_ground != NULL)
        priv->on_ground = klass->check_ground (self);

    /* Handle landing */
    if (priv->on_ground && !was_on_ground)
    {
        if (klass->on_land != NULL)
            klass->on_land (self, old_vel_y);

        priv->vel_y = 0.0f;
    }

    /* Clamp to floor */
    if (priv->pos_y < LRG_FPS_DEFAULT_FLOOR_Y)
    {
        priv->pos_y = LRG_FPS_DEFAULT_FLOOR_Y;
        priv->on_ground = TRUE;
        priv->vel_y = 0.0f;
    }

    /* Update camera position */
    lrg_camera3d_set_position_xyz (camera, priv->pos_x, update_eye_height (self, delta), priv->pos_z);
}

static gboolean
lrg_fps_template_real_check_ground (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    /* Default: on ground if at or below floor level */
    return priv->pos_y <= LRG_FPS_DEFAULT_FLOOR_Y + 0.1f;
}

static void
lrg_fps_template_real_draw_weapon (LrgFPSTemplate *self)
{
    /* Default: no weapon rendering */
    (void)self;
}

static void
lrg_fps_template_real_draw_crosshair (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    gint screen_w;
    gint screen_h;
    gint cx;
    gint cy;
    gint size;
    gint gap;
    g_autoptr(GrlColor) color = NULL;

    priv = lrg_fps_template_get_instance_private (self);

    if (!priv->crosshair_visible)
        return;

    /* A gun that is up has sights of its own */
    if (_lrg_template_level_has_gun (&priv->level) && priv->level.shooter != NULL && priv->level.raised)
        return;

    screen_w = GetScreenWidth ();
    screen_h = GetScreenHeight ();
    cx = screen_w / 2;
    cy = screen_h / 2;
    size = 10;
    gap = 4;

    color = grl_color_new (255, 255, 255, 200);

    /* Draw cross */
    grl_draw_line (cx - size, cy, cx - gap, cy, color);
    grl_draw_line (cx + gap, cy, cx + size, cy, color);
    grl_draw_line (cx, cy - size, cx, cy - gap, color);
    grl_draw_line (cx, cy + gap, cx, cy + size, color);
}

static void
lrg_fps_template_real_draw_hud (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    gint screen_h;
    g_autofree gchar *health_text = NULL;
    g_autofree gchar *armor_text = NULL;
    g_autofree gchar *ammo_text = NULL;
    g_autoptr(GrlColor) text_color = NULL;
    g_autoptr(GrlColor) health_color = NULL;
    g_autoptr(GrlColor) armor_color = NULL;

    priv = lrg_fps_template_get_instance_private (self);

    screen_h = GetScreenHeight ();

    text_color = grl_color_new (255, 255, 255, 255);

    /* Health */
    health_color = grl_color_new (200, 50, 50, 255);
    health_text = g_strdup_printf ("%.0f", priv->health);
    grl_draw_text (health_text, 20, screen_h - 50, 32, health_color);

    /* Armor */
    if (priv->armor > 0.0f)
    {
        armor_color = grl_color_new (50, 150, 200, 255);
        armor_text = g_strdup_printf ("%.0f", priv->armor);
        grl_draw_text (armor_text, 120, screen_h - 50, 32, armor_color);
    }

    /* Ammo */
    ammo_text = g_strdup_printf ("%d", lrg_fps_template_get_ammo (self));
    grl_draw_text (ammo_text, GetScreenWidth () - 80, screen_h - 50, 32, text_color);

    /* Reloading indicator */
    if (lrg_fps_template_is_reloading (self))
    {
        grl_draw_text ("RELOADING", GetScreenWidth () / 2 - 60, screen_h / 2 + 40, 20, text_color);
    }

    _lrg_template_level_draw_hands (&priv->level, FALSE);
}

/* ==========================================================================
 * Overridden Parent Virtual Methods
 * ========================================================================== */

static void
switch_weapon_by_keys (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    /* Weapon number keys */
    if (IsKeyPressed (KEY_ONE))
        lrg_fps_template_set_current_weapon (self, 0);
    else if (IsKeyPressed (KEY_TWO))
        lrg_fps_template_set_current_weapon (self, 1);
    else if (IsKeyPressed (KEY_THREE))
        lrg_fps_template_set_current_weapon (self, 2);

    /* Mouse wheel weapon switch */
    {
        gfloat wheel;

        wheel = GetMouseWheelMove ();
        if (wheel > 0.0f)
            lrg_fps_template_set_current_weapon (self, priv->current_weapon + 1);
        else if (wheel < 0.0f)
            lrg_fps_template_set_current_weapon (self, priv->current_weapon - 1);
    }
}

/* The eyes: at those of the body once the level has moved it, and turned
 * by a share of what the gun did. */
static void
look_in_level (LrgFPSTemplate *self,
               gdouble         delta)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);
    LrgGame3DTemplatePrivate *view = lrg_game_3d_template_get_private (LRG_GAME_3D_TEMPLATE (self));
    LrgCamera3D *camera = lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self));
    gfloat eye[3];
    gfloat left;
    gfloat up;
    gfloat yaw;
    gfloat pitch;

    eye[0] = priv->pos_x;
    eye[1] = update_eye_height (self, delta) - priv->level.climbs;
    eye[2] = priv->pos_z;
    if (_lrg_template_level_is_on (&priv->level))
        (void)_lrg_template_level_get_eye (&priv->level, eye);
    view->position_x = eye[0];
    view->position_y = eye[1];
    view->position_z = eye[2];
    _lrg_template_level_get_kick (&priv->level, &left, &up);
    yaw = (view->yaw + left) * (gfloat)(G_PI / 180.0);
    pitch = CLAMP (view->pitch + up, -89.0f, 89.0f) * (gfloat)(G_PI / 180.0);
    if (camera == NULL)
        return;
    lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
    lrg_camera3d_set_target_xyz (camera,
                                 eye[0] + cosf (pitch) * sinf (yaw),
                                 eye[1] + sinf (pitch),
                                 eye[2] + cosf (pitch) * cosf (yaw));
}

/* A frame of a player who is somebody in a level. */
static void
update_in_level (LrgFPSTemplate *self,
                 gdouble         delta)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (self);
    LrgTemplateLevelInput *input = &priv->input;
    gfloat eye[3];
    gfloat ahead[3];
    gfloat aim_at[3];
    guint k;

    if (priv->level.moved_in)
    {
        /* they begin where the level has them */
        const gfloat *m = lrg_entity3d_peek_world_matrix (priv->level.player);

        lrg_fps_template_set_position (self, m[12], m[13], m[14]);
        lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (self), atan2f (m[0], m[2]) * (gfloat)(180.0 / G_PI));
        priv->vel_y = 0.0f;
    }

    /* Mouse look first: sights and view have to be of the same frame */
    LRG_GAME_TEMPLATE_CLASS (lrg_fps_template_parent_class)->pre_update (LRG_GAME_TEMPLATE (self), delta);

    _lrg_template_level_read_input (&priv->level, lrg_game_template_get_input_map (LRG_GAME_TEMPLATE (self)), input);
    if (priv->is_dead)
        memset (input, 0, sizeof *input);
    else
        switch_weapon_by_keys (self);

    if (input->crouch && priv->posture == LRG_FPS_POSTURE_STANDING)
        lrg_fps_template_set_posture (self, LRG_FPS_POSTURE_CROUCHING);
    else if (!input->crouch && !priv->is_dead && priv->posture == LRG_FPS_POSTURE_CROUCHING)
    {
        const gfloat at[3] = { priv->pos_x, priv->pos_y, priv->pos_z };

        if (_lrg_template_level_can_stand (&priv->level, at))
            lrg_fps_template_set_posture (self, LRG_FPS_POSTURE_STANDING);
    }
    priv->is_sprinting = input->sprint && input->ahead > 0.0f && !input->aim && !input->fire;

    if (_lrg_template_level_has_gun (&priv->level))
    {
        if (input->reload && klass->on_reload != NULL)
            (void)klass->on_reload (self);
        input->reload = FALSE;
    }

    if (_lrg_template_level_is_on (&priv->level))
    {
        get_eye (self, eye);
        get_view (self, ahead);
        for (k = 0; k < 3; k++)
            aim_at[k] = eye[k] + 100.0f * ahead[k];
        _lrg_template_level_handle (&priv->level, input, eye, ahead, aim_at,
                                    priv->posture == LRG_FPS_POSTURE_PRONE ? LRG_AIM_STANCE_PRONE :
                                    priv->posture == LRG_FPS_POSTURE_CROUCHING ? LRG_AIM_STANCE_KNEELING :
                                    input->aim ? LRG_AIM_STANCE_STANDING : LRG_AIM_STANCE_HIP,
                                    (gfloat)delta);
    }

    if (klass->update_movement != NULL)
        klass->update_movement (self, delta);
    _lrg_template_level_finish (&priv->level, (gfloat)delta);
    look_in_level (self, delta);
}

static void
lrg_fps_template_pre_update (LrgGameTemplate *template,
                             gdouble          delta)
{
    LrgFPSTemplate *self;
    LrgFPSTemplateClass *klass;
    LrgFPSTemplatePrivate *priv;

    self = LRG_FPS_TEMPLATE (template);
    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);
    priv = lrg_fps_template_get_instance_private (self);

    /* In a level all of this is another matter */
    if (_lrg_template_level_find (&priv->level, lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self))))
    {
        update_in_level (self, delta);
        return;
    }

    /* Read movement input */
    priv->move_x = 0.0f;
    priv->move_z = 0.0f;

    if (IsKeyDown (KEY_W))
        priv->move_z = 1.0f;
    if (IsKeyDown (KEY_S))
        priv->move_z = -1.0f;
    if (IsKeyDown (KEY_D))
        priv->move_x = 1.0f;
    if (IsKeyDown (KEY_A))
        priv->move_x = -1.0f;

    /* Gamepad movement */
    if (IsGamepadAvailable (0))
    {
        gfloat gp_x;
        gfloat gp_y;

        gp_x = GetGamepadAxisMovement (0, GAMEPAD_AXIS_LEFT_X);
        gp_y = GetGamepadAxisMovement (0, GAMEPAD_AXIS_LEFT_Y);

        if (fabsf (gp_x) > 0.15f)
            priv->move_x = gp_x;
        if (fabsf (gp_y) > 0.15f)
            priv->move_z = -gp_y;
    }

    /* Normalize diagonal movement */
    {
        gfloat len;

        len = sqrtf (priv->move_x * priv->move_x + priv->move_z * priv->move_z);
        if (len > 1.0f)
        {
            priv->move_x /= len;
            priv->move_z /= len;
        }
    }

    /* Other inputs */
    priv->jump_pressed = IsKeyPressed (KEY_SPACE) ||
                         (IsGamepadAvailable (0) && IsGamepadButtonPressed (0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
    priv->sprint_held = IsKeyDown (KEY_LEFT_SHIFT) ||
                        (IsGamepadAvailable (0) && IsGamepadButtonDown (0, GAMEPAD_BUTTON_LEFT_TRIGGER_1));
    priv->crouch_held = IsKeyDown (KEY_LEFT_CONTROL) || IsKeyDown (KEY_C);

    priv->fire_pressed = IsMouseButtonDown (MOUSE_BUTTON_LEFT) ||
                         (IsGamepadAvailable (0) && GetGamepadAxisMovement (0, GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.5f);
    priv->fire_secondary = IsMouseButtonDown (MOUSE_BUTTON_RIGHT) ||
                           (IsGamepadAvailable (0) && GetGamepadAxisMovement (0, GAMEPAD_AXIS_LEFT_TRIGGER) > 0.5f);
    priv->reload_pressed = IsKeyPressed (KEY_R) ||
                           (IsGamepadAvailable (0) && IsGamepadButtonPressed (0, GAMEPAD_BUTTON_RIGHT_FACE_LEFT));

    /* Handle sprinting */
    priv->is_sprinting = priv->sprint_held && priv->move_z > 0.0f;

    /* Handle crouching */
    if (priv->crouch_held && priv->posture == LRG_FPS_POSTURE_STANDING)
    {
        LrgFPSPosture old_posture;

        old_posture = priv->posture;
        priv->posture = LRG_FPS_POSTURE_CROUCHING;

        if (klass->on_posture_changed != NULL)
            klass->on_posture_changed (self, old_posture, priv->posture);
    }
    else if (!priv->crouch_held && priv->posture == LRG_FPS_POSTURE_CROUCHING)
    {
        LrgFPSPosture old_posture;

        old_posture = priv->posture;
        priv->posture = LRG_FPS_POSTURE_STANDING;

        if (klass->on_posture_changed != NULL)
            klass->on_posture_changed (self, old_posture, priv->posture);
    }

    switch_weapon_by_keys (self);

    /* Update reload timer */
    if (priv->is_reloading)
    {
        priv->reload_timer -= (gfloat)delta;
        if (priv->reload_timer <= 0.0f)
        {
            priv->is_reloading = FALSE;
            priv->ammo = 30;  /* Default mag size */
        }
    }

    /* Handle firing */
    if (priv->fire_pressed && !priv->is_reloading)
    {
        if (klass->on_fire != NULL)
            klass->on_fire (self, TRUE);
    }

    if (priv->fire_secondary && !priv->is_reloading)
    {
        if (klass->on_fire != NULL)
            klass->on_fire (self, FALSE);
    }

    /* Handle reload */
    if (priv->reload_pressed && !priv->is_reloading)
    {
        if (klass->on_reload != NULL)
            klass->on_reload (self);
    }

    /* Update movement */
    if (klass->update_movement != NULL)
        klass->update_movement (self, delta);

    /* Chain up */
    LRG_GAME_TEMPLATE_CLASS (lrg_fps_template_parent_class)->pre_update (template, delta);
}

static void
lrg_fps_template_setup_default_input (LrgGameTemplate *template,
                                      LrgInputMap     *map)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (LRG_FPS_TEMPLATE (template));

    LRG_GAME_TEMPLATE_CLASS (lrg_fps_template_parent_class)->setup_default_input (template, map);
    _lrg_template_level_add_actions (&priv->level, map);
}

/* To the right means to the right: the yaw grows to the left of who looks. */
static void
lrg_fps_template_on_mouse_look (LrgGame3DTemplate *template,
                                gfloat             delta_x,
                                gfloat             delta_y)
{
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (LRG_FPS_TEMPLATE (template));

    if (_lrg_template_level_is_on (&priv->level))
        delta_x = -delta_x;
    LRG_GAME_3D_TEMPLATE_CLASS (lrg_fps_template_parent_class)->on_mouse_look (template, delta_x, delta_y);
}

static void
level_slipped (gpointer owner,
               guint    side)
{
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (owner);

    if (klass->on_slip != NULL)
        klass->on_slip (owner, side);
}

static void
level_fell (gpointer owner)
{
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (owner);

    if (klass->on_fall != NULL)
        klass->on_fall (owner);
}

static void
level_fired (gpointer owner)
{
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (owner);

    if (klass->on_fire != NULL)
        (void)klass->on_fire (owner, TRUE);
}

static void
level_jammed (gpointer     owner,
              LrgActionJam jam)
{
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (owner);

    if (klass->on_jam != NULL)
        klass->on_jam (owner, jam);
}

static void
level_thrown (gpointer     owner,
              LrgEntity3D *grenade)
{
    LrgFPSTemplateClass *klass = LRG_FPS_TEMPLATE_GET_CLASS (owner);

    if (klass->on_grenade_thrown != NULL)
        klass->on_grenade_thrown (owner, grenade);
}

static const LrgTemplateLevelHooks level_hooks = {
    level_slipped, level_fell, level_fired, level_jammed, level_thrown
};

static void
lrg_fps_template_draw_ui (LrgGame3DTemplate *template)
{
    LrgFPSTemplate *self;
    LrgFPSTemplateClass *klass;

    self = LRG_FPS_TEMPLATE (template);
    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);

    /* Draw weapon */
    if (klass->draw_weapon != NULL)
        klass->draw_weapon (self);

    /* Draw crosshair */
    if (klass->draw_crosshair != NULL)
        klass->draw_crosshair (self);

    /* Draw HUD */
    if (klass->draw_hud != NULL)
        klass->draw_hud (self);

    /* Chain up */
    LRG_GAME_3D_TEMPLATE_CLASS (lrg_fps_template_parent_class)->draw_ui (template);
}

/*
 * The fixed step: the parent's, then one step of the destruction world
 * (queued damage, stress, falling pieces) when the template owns its
 * stepping. A game that steps its dynamics world does so before chaining
 * up, so physics runs before destruction as the destruction world expects.
 */
static void
lrg_fps_template_fixed_update (LrgGameTemplate *template,
                               gdouble          fixed_delta)
{
    LrgFPSTemplate *self;
    LrgFPSTemplatePrivate *priv;
    LrgGameTemplateClass *parent_class;

    self = LRG_FPS_TEMPLATE (template);
    priv = lrg_fps_template_get_instance_private (self);
    parent_class = LRG_GAME_TEMPLATE_CLASS (lrg_fps_template_parent_class);

    if (parent_class->fixed_update != NULL)
        parent_class->fixed_update (template, fixed_delta);

    if (priv->destruction_world != NULL && priv->step_destruction)
        lrg_destruction_world_step (priv->destruction_world, fixed_delta);
}

/* ==========================================================================
 * GObject Implementation
 * ========================================================================== */

static void
lrg_fps_template_dispose (GObject *object)
{
    LrgFPSTemplate *self = LRG_FPS_TEMPLATE (object);
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

    g_clear_object (&priv->destruction_world);
    _lrg_template_level_clear (&priv->level);

    G_OBJECT_CLASS (lrg_fps_template_parent_class)->dispose (object);
}

static void
lrg_fps_template_finalize (GObject *object)
{
    LrgFPSTemplate *self = LRG_FPS_TEMPLATE (object);
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

    g_clear_pointer (&priv->weapon_damage, lrg_weapon_damage_free);

    G_OBJECT_CLASS (lrg_fps_template_parent_class)->finalize (object);
}

static void
lrg_fps_template_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
    LrgFPSTemplate *self = LRG_FPS_TEMPLATE (object);

    switch (prop_id)
    {
        case PROP_WALK_SPEED:
            lrg_fps_template_set_walk_speed (self, g_value_get_float (value));
            break;
        case PROP_SPRINT_MULTIPLIER:
            lrg_fps_template_set_sprint_multiplier (self, g_value_get_float (value));
            break;
        case PROP_CROUCH_MULTIPLIER:
            lrg_fps_template_set_crouch_multiplier (self, g_value_get_float (value));
            break;
        case PROP_JUMP_HEIGHT:
            lrg_fps_template_set_jump_height (self, g_value_get_float (value));
            break;
        case PROP_GRAVITY:
            lrg_fps_template_set_gravity (self, g_value_get_float (value));
            break;
        case PROP_STANDING_HEIGHT:
            lrg_fps_template_set_standing_height (self, g_value_get_float (value));
            break;
        case PROP_CROUCH_HEIGHT:
            lrg_fps_template_set_crouch_height (self, g_value_get_float (value));
            break;
        case PROP_HEALTH:
            lrg_fps_template_set_health (self, g_value_get_float (value));
            break;
        case PROP_MAX_HEALTH:
            lrg_fps_template_set_max_health (self, g_value_get_float (value));
            break;
        case PROP_ARMOR:
            lrg_fps_template_set_armor (self, g_value_get_float (value));
            break;
        case PROP_HEAD_BOB_ENABLED:
            lrg_fps_template_set_head_bob_enabled (self, g_value_get_boolean (value));
            break;
        case PROP_HEAD_BOB_INTENSITY:
            lrg_fps_template_set_head_bob_intensity (self, g_value_get_float (value));
            break;
        case PROP_CROSSHAIR_VISIBLE:
            lrg_fps_template_set_crosshair_visible (self, g_value_get_boolean (value));
            break;
        case PROP_DESTRUCTION_WORLD:
            {
                LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

                g_set_object (&priv->destruction_world, g_value_get_object (value));
            }
            break;
        case PROP_WEAPON_DAMAGE:
            {
                LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);
                const LrgWeaponDamage *damage = g_value_get_boxed (value);

                /* NULL or an invalid weapon keeps the current one */
                if (damage != NULL && lrg_weapon_damage_validate (damage, NULL))
                {
                    lrg_weapon_damage_free (priv->weapon_damage);
                    priv->weapon_damage = lrg_weapon_damage_copy (damage);
                }
                else
                {
                    lrg_debug (LRG_LOG_DOMAIN_TEMPLATE, "weapon-damage: invalid value ignored");
                }
            }
            break;
        case PROP_STEP_DESTRUCTION:
            {
                LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

                priv->step_destruction = g_value_get_boolean (value);
            }
            break;
        case PROP_LEVEL_STEPS:
        case PROP_LEVEL_GUNS:
        case PROP_LEVEL_GRENADES:
        case PROP_STEP_LEVEL:
            {
                LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);
                gboolean on = g_value_get_boolean (value);

                if (prop_id == PROP_LEVEL_STEPS)
                    priv->level.steps = on;
                else if (prop_id == PROP_LEVEL_GUNS)
                    priv->level.guns = on;
                else if (prop_id == PROP_LEVEL_GRENADES)
                    priv->level.grenades = on;
                else
                    priv->level.steps_level = on;
                _lrg_template_level_add_actions (&priv->level, lrg_game_template_get_input_map (LRG_GAME_TEMPLATE (self)));
            }
            break;
        case PROP_VIEW_KICK:
            {
                LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

                priv->level.view_kick = g_value_get_float (value);
            }
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_fps_template_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
    LrgFPSTemplate *self = LRG_FPS_TEMPLATE (object);
    LrgFPSTemplatePrivate *priv = lrg_fps_template_get_instance_private (self);

    switch (prop_id)
    {
        case PROP_WALK_SPEED:
            g_value_set_float (value, priv->walk_speed);
            break;
        case PROP_SPRINT_MULTIPLIER:
            g_value_set_float (value, priv->sprint_multiplier);
            break;
        case PROP_CROUCH_MULTIPLIER:
            g_value_set_float (value, priv->crouch_multiplier);
            break;
        case PROP_JUMP_HEIGHT:
            g_value_set_float (value, priv->jump_height);
            break;
        case PROP_GRAVITY:
            g_value_set_float (value, priv->gravity);
            break;
        case PROP_STANDING_HEIGHT:
            g_value_set_float (value, priv->standing_height);
            break;
        case PROP_CROUCH_HEIGHT:
            g_value_set_float (value, priv->crouch_height);
            break;
        case PROP_HEALTH:
            g_value_set_float (value, priv->health);
            break;
        case PROP_MAX_HEALTH:
            g_value_set_float (value, priv->max_health);
            break;
        case PROP_ARMOR:
            g_value_set_float (value, priv->armor);
            break;
        case PROP_HEAD_BOB_ENABLED:
            g_value_set_boolean (value, priv->head_bob_enabled);
            break;
        case PROP_HEAD_BOB_INTENSITY:
            g_value_set_float (value, priv->head_bob_intensity);
            break;
        case PROP_CROSSHAIR_VISIBLE:
            g_value_set_boolean (value, priv->crosshair_visible);
            break;
        case PROP_DESTRUCTION_WORLD:
            g_value_set_object (value, priv->destruction_world);
            break;
        case PROP_WEAPON_DAMAGE:
            g_value_set_boxed (value, priv->weapon_damage);
            break;
        case PROP_STEP_DESTRUCTION:
            g_value_set_boolean (value, priv->step_destruction);
            break;
        case PROP_LEVEL_STEPS:
            g_value_set_boolean (value, priv->level.steps);
            break;
        case PROP_LEVEL_GUNS:
            g_value_set_boolean (value, priv->level.guns);
            break;
        case PROP_LEVEL_GRENADES:
            g_value_set_boolean (value, priv->level.grenades);
            break;
        case PROP_STEP_LEVEL:
            g_value_set_boolean (value, priv->level.steps_level);
            break;
        case PROP_VIEW_KICK:
            g_value_set_float (value, priv->level.view_kick);
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_fps_template_constructed (GObject *object)
{
    LrgFPSTemplate *self = LRG_FPS_TEMPLATE (object);

    G_OBJECT_CLASS (lrg_fps_template_parent_class)->constructed (object);

    /* Enable mouse look by default for FPS */
    lrg_game_3d_template_set_mouse_look_enabled (LRG_GAME_3D_TEMPLATE (self), TRUE);
}

static void
lrg_fps_template_class_init (LrgFPSTemplateClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    LrgGameTemplateClass *template_class = LRG_GAME_TEMPLATE_CLASS (klass);
    LrgGame3DTemplateClass *template_3d_class = LRG_GAME_3D_TEMPLATE_CLASS (klass);

    object_class->set_property = lrg_fps_template_set_property;
    object_class->get_property = lrg_fps_template_get_property;
    object_class->constructed = lrg_fps_template_constructed;
    object_class->dispose = lrg_fps_template_dispose;
    object_class->finalize = lrg_fps_template_finalize;

    /* Override parent virtuals */
    template_class->pre_update = lrg_fps_template_pre_update;
    template_class->fixed_update = lrg_fps_template_fixed_update;
    template_class->setup_default_input = lrg_fps_template_setup_default_input;
    template_3d_class->draw_ui = lrg_fps_template_draw_ui;
    template_3d_class->on_mouse_look = lrg_fps_template_on_mouse_look;

    /* Set up class virtuals */
    klass->on_fire = lrg_fps_template_real_on_fire;
    klass->on_reload = lrg_fps_template_real_on_reload;
    klass->on_weapon_switch = lrg_fps_template_real_on_weapon_switch;
    klass->on_jump = lrg_fps_template_real_on_jump;
    klass->on_land = lrg_fps_template_real_on_land;
    klass->on_damage = lrg_fps_template_real_on_damage;
    klass->on_death = lrg_fps_template_real_on_death;
    klass->on_posture_changed = lrg_fps_template_real_on_posture_changed;
    klass->update_movement = lrg_fps_template_real_update_movement;
    klass->check_ground = lrg_fps_template_real_check_ground;
    klass->draw_weapon = lrg_fps_template_real_draw_weapon;
    klass->draw_crosshair = lrg_fps_template_real_draw_crosshair;
    klass->draw_hud = lrg_fps_template_real_draw_hud;
    klass->on_slip = lrg_fps_template_real_on_slip;
    klass->on_fall = lrg_fps_template_real_on_fall;
    klass->on_jam = lrg_fps_template_real_on_jam;
    klass->on_grenade_thrown = lrg_fps_template_real_on_grenade_thrown;

    /* Properties */
    properties[PROP_WALK_SPEED] =
        g_param_spec_float ("walk-speed", NULL, NULL,
                            0.1f, 100.0f, LRG_FPS_DEFAULT_WALK_SPEED,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_SPRINT_MULTIPLIER] =
        g_param_spec_float ("sprint-multiplier", NULL, NULL,
                            1.0f, 5.0f, LRG_FPS_DEFAULT_SPRINT_MULT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_CROUCH_MULTIPLIER] =
        g_param_spec_float ("crouch-multiplier", NULL, NULL,
                            0.1f, 1.0f, LRG_FPS_DEFAULT_CROUCH_MULT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_JUMP_HEIGHT] =
        g_param_spec_float ("jump-height", NULL, NULL,
                            0.1f, 10.0f, LRG_FPS_DEFAULT_JUMP_HEIGHT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_GRAVITY] =
        g_param_spec_float ("gravity", NULL, NULL,
                            0.0f, 100.0f, LRG_FPS_DEFAULT_GRAVITY,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_STANDING_HEIGHT] =
        g_param_spec_float ("standing-height", NULL, NULL,
                            0.5f, 5.0f, LRG_FPS_DEFAULT_STANDING_HEIGHT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_CROUCH_HEIGHT] =
        g_param_spec_float ("crouch-height", NULL, NULL,
                            0.3f, 3.0f, LRG_FPS_DEFAULT_CROUCH_HEIGHT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_HEALTH] =
        g_param_spec_float ("health", NULL, NULL,
                            0.0f, G_MAXFLOAT, LRG_FPS_DEFAULT_MAX_HEALTH,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_MAX_HEALTH] =
        g_param_spec_float ("max-health", NULL, NULL,
                            1.0f, G_MAXFLOAT, LRG_FPS_DEFAULT_MAX_HEALTH,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_ARMOR] =
        g_param_spec_float ("armor", NULL, NULL,
                            0.0f, G_MAXFLOAT, 0.0f,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_HEAD_BOB_ENABLED] =
        g_param_spec_boolean ("head-bob-enabled", NULL, NULL,
                              TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_HEAD_BOB_INTENSITY] =
        g_param_spec_float ("head-bob-intensity", NULL, NULL,
                            0.0f, 1.0f, 0.5f,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_CROSSHAIR_VISIBLE] =
        g_param_spec_boolean ("crosshair-visible", NULL, NULL,
                              TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:destruction-world:
     *
     * The destruction world the weapon damages. %NULL (the default)
     * turns environment damage off: the template then behaves exactly
     * as it did before 0.17.
     *
     * Since: 0.17
     */
    properties[PROP_DESTRUCTION_WORLD] =
        g_param_spec_object ("destruction-world", NULL, NULL,
                             LRG_TYPE_DESTRUCTION_WORLD,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:weapon-damage:
     *
     * What one primary shot does to the environment (default: the
     * "rifle" preset). Setting %NULL or an invalid value keeps the
     * current one.
     *
     * Since: 0.17
     */
    properties[PROP_WEAPON_DAMAGE] =
        g_param_spec_boxed ("weapon-damage", NULL, NULL,
                            LRG_TYPE_WEAPON_DAMAGE,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:step-destruction:
     *
     * Whether the template steps #LrgFPSTemplate:destruction-world once
     * per fixed update (after the parent's fixed update). Turn it off
     * when the game steps the world itself.
     *
     * Since: 0.17
     */
    properties[PROP_STEP_DESTRUCTION] =
        g_param_spec_boolean ("step-destruction", NULL, NULL,
                              TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:level-steps:
     *
     * Whether the player walks on the feet of a level (lrg_fps_template_set_level()):
     * the ground, walls and stairs of its physics hold them, and a `walker3d`
     * beside their body says how fast they get, slips, falls, leaves prints
     * and sounds. Off: at the wanted speed, on a floor at 0.
     *
     * Since: 0.56
     */
    properties[PROP_LEVEL_STEPS] =
        g_param_spec_boolean ("level-steps", NULL, NULL,
                              FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:level-guns:
     *
     * Whether the weapon is a `firearm3d` of the level: trigger, magazine and
     * jams are those of its action, and a `shooter3d` beside the player's body
     * aims it. Off: the template counts shots of its own.
     *
     * Since: 0.56
     */
    properties[PROP_LEVEL_GUNS] =
        g_param_spec_boolean ("level-guns", NULL, NULL,
                              FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:level-grenades:
     *
     * Whether the player throws what they carry: each entity with a
     * `grenade3d` below their own in the level.
     *
     * Since: 0.56
     */
    properties[PROP_LEVEL_GRENADES] =
        g_param_spec_boolean ("level-grenades", NULL, NULL,
                              FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:step-level:
     *
     * Whether the template runs the level, once a frame and in step with the
     * player's feet. Turn it off when the game calls lrg_world3d_step() itself.
     * Nothing happens while none of the switches of the level is on.
     *
     * Since: 0.56
     */
    properties[PROP_STEP_LEVEL] =
        g_param_spec_boolean ("step-level", NULL, NULL,
                              TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgFPSTemplate:view-kick:
     *
     * How much of the kick of a gun turns the view with it, 0 for none. The
     * gun itself moves by all of it. Half is a guess at what feels right.
     *
     * Since: 0.56
     */
    properties[PROP_VIEW_KICK] =
        g_param_spec_float ("view-kick", NULL, NULL,
                            0.0f, 2.0f, 0.5f,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, properties);

    /* Signals */
    signals[SIGNAL_FIRED] =
        g_signal_new ("fired",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_BOOLEAN);

    signals[SIGNAL_RELOADED] =
        g_signal_new ("reloaded",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 0);

    signals[SIGNAL_WEAPON_SWITCHED] =
        g_signal_new ("weapon-switched",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_INT);

    signals[SIGNAL_JUMPED] =
        g_signal_new ("jumped",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 0);

    signals[SIGNAL_LANDED] =
        g_signal_new ("landed",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_FLOAT);

    signals[SIGNAL_DAMAGED] =
        g_signal_new ("damaged",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 4, G_TYPE_FLOAT, G_TYPE_FLOAT, G_TYPE_FLOAT, G_TYPE_FLOAT);

    signals[SIGNAL_DIED] =
        g_signal_new ("died",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 0);

    signals[SIGNAL_POSTURE_CHANGED] =
        g_signal_new ("posture-changed",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);

    /**
     * LrgFPSTemplate::environment-hit:
     * @self: the template
     * @event: the damage event that was queued
     *
     * Emitted once for every damage event a shot queued on
     * #LrgFPSTemplate:destruction-world, after it was queued (the
     * damage is applied at the world's next step): tracers, muzzle
     * flashes, impact effects at the event's position.
     *
     * Since: 0.17
     */
    signals[SIGNAL_ENVIRONMENT_HIT] =
        g_signal_new ("environment-hit",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1,
                      LRG_TYPE_DAMAGE_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE);

    /**
     * LrgFPSTemplate::slipped:
     * @self: the template
     * @side: 0 the left foot, 1 the right
     *
     * A foot of the player slipped so far that it is felt
     * (#LrgFPSTemplate:level-steps).
     *
     * Since: 0.56
     */
    signals[SIGNAL_SLIPPED] =
        g_signal_new ("slipped",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_UINT);

    /**
     * LrgFPSTemplate::fell:
     * @self: the template
     *
     * A foot of the player slipped too far. They get up by themselves.
     *
     * Since: 0.56
     */
    signals[SIGNAL_FELL] =
        g_signal_new ("fell",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 0);

    /**
     * LrgFPSTemplate::jammed:
     * @self: the template
     * @jam: what is wrong with it
     *
     * The gun of the player has jammed (#LrgFPSTemplate:level-guns).
     *
     * Since: 0.56
     */
    signals[SIGNAL_JAMMED] =
        g_signal_new ("jammed",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, LRG_TYPE_ACTION_JAM);

    /**
     * LrgFPSTemplate::grenade-thrown:
     * @self: the template
     * @grenade: what flies now
     *
     * Since: 0.56
     */
    signals[SIGNAL_GRENADE_THROWN] =
        g_signal_new ("grenade-thrown",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);
}

static void
lrg_fps_template_init (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    priv = lrg_fps_template_get_instance_private (self);

    priv->pos_x = 0.0f;
    priv->pos_y = 0.0f;
    priv->pos_z = 0.0f;
    priv->vel_y = 0.0f;

    priv->walk_speed = LRG_FPS_DEFAULT_WALK_SPEED;
    priv->sprint_multiplier = LRG_FPS_DEFAULT_SPRINT_MULT;
    priv->crouch_multiplier = LRG_FPS_DEFAULT_CROUCH_MULT;
    priv->jump_height = LRG_FPS_DEFAULT_JUMP_HEIGHT;
    priv->gravity = LRG_FPS_DEFAULT_GRAVITY;

    priv->standing_height = LRG_FPS_DEFAULT_STANDING_HEIGHT;
    priv->crouch_height = LRG_FPS_DEFAULT_CROUCH_HEIGHT;
    priv->current_height = LRG_FPS_DEFAULT_STANDING_HEIGHT;
    priv->target_height = LRG_FPS_DEFAULT_STANDING_HEIGHT;

    priv->posture = LRG_FPS_POSTURE_STANDING;
    priv->is_sprinting = FALSE;
    priv->on_ground = TRUE;
    priv->is_dead = FALSE;

    priv->health = LRG_FPS_DEFAULT_MAX_HEALTH;
    priv->max_health = LRG_FPS_DEFAULT_MAX_HEALTH;
    priv->armor = 0.0f;
    priv->max_armor = LRG_FPS_DEFAULT_MAX_ARMOR;

    priv->current_weapon = 0;
    priv->ammo = 30;
    priv->is_reloading = FALSE;

    priv->head_bob_enabled = TRUE;
    priv->head_bob_intensity = 0.5f;
    priv->head_bob_timer = 0.0f;

    priv->crosshair_visible = TRUE;

    priv->destruction_world = NULL;
    priv->weapon_damage = lrg_weapon_damage_new ();
    priv->step_destruction = TRUE;
    priv->shot_count = 0;

    _lrg_template_level_init (&priv->level, self, &level_hooks, FALSE);
}

/* ==========================================================================
 * Public API Implementation (abbreviated - key functions)
 * ========================================================================== */

LrgFPSTemplate *
lrg_fps_template_new (void)
{
    return g_object_new (LRG_TYPE_FPS_TEMPLATE, NULL);
}

void
lrg_fps_template_get_position (LrgFPSTemplate *self,
                               gfloat         *x,
                               gfloat         *y,
                               gfloat         *z)
{
    LrgFPSTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));

    priv = lrg_fps_template_get_instance_private (self);

    if (x != NULL) *x = priv->pos_x;
    if (y != NULL) *y = priv->pos_y;
    if (z != NULL) *z = priv->pos_z;
}

void
lrg_fps_template_set_position (LrgFPSTemplate *self,
                               gfloat          x,
                               gfloat          y,
                               gfloat          z)
{
    LrgFPSTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));

    priv = lrg_fps_template_get_instance_private (self);
    priv->pos_x = x;
    priv->pos_y = y;
    priv->pos_z = z;
}

gfloat lrg_fps_template_get_walk_speed (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_WALK_SPEED);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->walk_speed;
}

void lrg_fps_template_set_walk_speed (LrgFPSTemplate *self, gfloat speed)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->walk_speed = MAX (speed, 0.1f);
}

gfloat lrg_fps_template_get_sprint_multiplier (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_SPRINT_MULT);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->sprint_multiplier;
}

void lrg_fps_template_set_sprint_multiplier (LrgFPSTemplate *self, gfloat multiplier)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->sprint_multiplier = CLAMP (multiplier, 1.0f, 5.0f);
}

gfloat lrg_fps_template_get_crouch_multiplier (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_CROUCH_MULT);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->crouch_multiplier;
}

void lrg_fps_template_set_crouch_multiplier (LrgFPSTemplate *self, gfloat multiplier)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->crouch_multiplier = CLAMP (multiplier, 0.1f, 1.0f);
}

gfloat lrg_fps_template_get_jump_height (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_JUMP_HEIGHT);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->jump_height;
}

void lrg_fps_template_set_jump_height (LrgFPSTemplate *self, gfloat height)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->jump_height = MAX (height, 0.1f);
}

gfloat lrg_fps_template_get_gravity (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_GRAVITY);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->gravity;
}

void lrg_fps_template_set_gravity (LrgFPSTemplate *self, gfloat gravity)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->gravity = MAX (gravity, 0.0f);
}

LrgFPSPosture lrg_fps_template_get_posture (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_POSTURE_STANDING);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->posture;
}

void lrg_fps_template_set_posture (LrgFPSTemplate *self, LrgFPSPosture posture)
{
    LrgFPSTemplateClass *klass;
    LrgFPSTemplatePrivate *priv;
    LrgFPSPosture old_posture;

    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));

    priv = lrg_fps_template_get_instance_private (self);
    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);

    if (priv->posture == posture)
        return;

    old_posture = priv->posture;
    priv->posture = posture;

    if (klass->on_posture_changed != NULL)
        klass->on_posture_changed (self, old_posture, posture);
}

gboolean lrg_fps_template_is_sprinting (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), FALSE);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->is_sprinting;
}

gboolean lrg_fps_template_is_on_ground (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), TRUE);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->on_ground;
}

gfloat lrg_fps_template_get_standing_height (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_STANDING_HEIGHT);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->standing_height;
}

void lrg_fps_template_set_standing_height (LrgFPSTemplate *self, gfloat height)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->standing_height = MAX (height, 0.5f);
}

gfloat lrg_fps_template_get_crouch_height (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_CROUCH_HEIGHT);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->crouch_height;
}

void lrg_fps_template_set_crouch_height (LrgFPSTemplate *self, gfloat height)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->crouch_height = MAX (height, 0.3f);
}

gfloat lrg_fps_template_get_health (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0.0f);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->health;
}

void lrg_fps_template_set_health (LrgFPSTemplate *self, gfloat health)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->health = CLAMP (health, 0.0f, priv->max_health);
}

gfloat lrg_fps_template_get_max_health (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), LRG_FPS_DEFAULT_MAX_HEALTH);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->max_health;
}

void lrg_fps_template_set_max_health (LrgFPSTemplate *self, gfloat max)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->max_health = MAX (max, 1.0f);
}

gfloat lrg_fps_template_get_armor (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0.0f);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->armor;
}

void lrg_fps_template_set_armor (LrgFPSTemplate *self, gfloat armor)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->armor = CLAMP (armor, 0.0f, priv->max_armor);
}

void lrg_fps_template_apply_damage (LrgFPSTemplate *self, gfloat damage,
                                    gfloat source_x, gfloat source_y, gfloat source_z)
{
    LrgFPSTemplateClass *klass;
    LrgFPSTemplatePrivate *priv;
    gfloat absorbed;

    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));

    priv = lrg_fps_template_get_instance_private (self);
    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);

    if (priv->is_dead)
        return;

    /* Armor absorbs 50% of damage */
    if (priv->armor > 0.0f)
    {
        absorbed = damage * 0.5f;
        if (absorbed > priv->armor)
            absorbed = priv->armor;

        priv->armor -= absorbed;
        damage -= absorbed;
    }

    priv->health -= damage;

    if (klass->on_damage != NULL)
        klass->on_damage (self, damage, source_x, source_y, source_z);

    if (priv->health <= 0.0f)
    {
        priv->health = 0.0f;

        if (klass->on_death != NULL)
            klass->on_death (self);
    }
}

gboolean lrg_fps_template_is_dead (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), FALSE);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->is_dead;
}

gint lrg_fps_template_get_current_weapon (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->current_weapon;
}

void lrg_fps_template_set_current_weapon (LrgFPSTemplate *self, gint weapon_index)
{
    LrgFPSTemplateClass *klass;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));

    klass = LRG_FPS_TEMPLATE_GET_CLASS (self);

    if (klass->on_weapon_switch != NULL)
        klass->on_weapon_switch (self, weapon_index);
}

gint lrg_fps_template_get_ammo (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0);
    priv = lrg_fps_template_get_instance_private (self);
    if (_lrg_template_level_has_gun (&priv->level))
        return _lrg_template_level_get_rounds (&priv->level);
    return priv->ammo;
}

void lrg_fps_template_set_ammo (LrgFPSTemplate *self, gint ammo)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    if (_lrg_template_level_has_gun (&priv->level))
        _lrg_template_level_set_rounds (&priv->level, ammo);
    else
        priv->ammo = MAX (ammo, 0);
}

gboolean lrg_fps_template_is_reloading (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), FALSE);
    priv = lrg_fps_template_get_instance_private (self);
    if (_lrg_template_level_has_gun (&priv->level))
        return priv->level.reload != LRG_TEMPLATE_RELOAD_NONE;
    return priv->is_reloading;
}

gboolean lrg_fps_template_get_head_bob_enabled (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), TRUE);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->head_bob_enabled;
}

void lrg_fps_template_set_head_bob_enabled (LrgFPSTemplate *self, gboolean enabled)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->head_bob_enabled = enabled;
}

gfloat lrg_fps_template_get_head_bob_intensity (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0.5f);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->head_bob_intensity;
}

void lrg_fps_template_set_head_bob_intensity (LrgFPSTemplate *self, gfloat intensity)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->head_bob_intensity = CLAMP (intensity, 0.0f, 1.0f);
}

gboolean lrg_fps_template_get_crosshair_visible (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), TRUE);
    priv = lrg_fps_template_get_instance_private (self);
    return priv->crosshair_visible;
}

void lrg_fps_template_set_crosshair_visible (LrgFPSTemplate *self, gboolean visible)
{
    LrgFPSTemplatePrivate *priv;
    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    priv = lrg_fps_template_get_instance_private (self);
    priv->crosshair_visible = visible;
}

/* ==========================================================================
 * Environment damage
 * ========================================================================== */

guint
lrg_fps_template_shoot_environment (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;
    g_autoptr(GPtrArray) events = NULL;
    gdouble origin[3];
    gdouble direction[3];
    gdouble yaw;
    gdouble pitch;
    gdouble cos_pitch;
    guint64 seed;
    guint i;

    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0);

    priv = lrg_fps_template_get_instance_private (self);
    if (priv->destruction_world == NULL)
        return 0;

    /* The muzzle is the eye: the feet plus the current eye height
     * (without head bob, which is only a camera effect) */
    origin[0] = (gdouble)priv->pos_x;
    origin[1] = (gdouble)priv->pos_y + (gdouble)priv->current_height;
    origin[2] = (gdouble)priv->pos_z;

    /* The aim line is the camera's forward vector: the same yaw/pitch
     * convention as LrgGame3DTemplate's camera, with trigonometry that
     * gives the same bits on every machine */
    yaw = (gdouble)lrg_game_3d_template_get_yaw (LRG_GAME_3D_TEMPLATE (self)) * (LRG_DET_PI / 180.0);
    pitch = (gdouble)lrg_game_3d_template_get_pitch (LRG_GAME_3D_TEMPLATE (self)) * (LRG_DET_PI / 180.0);
    cos_pitch = lrg_det_cos (pitch);
    direction[0] = cos_pitch * lrg_det_sin (yaw);
    direction[1] = lrg_det_sin (pitch);
    direction[2] = cos_pitch * lrg_det_cos (yaw);

    /* One seed per shot: Weyl sequence of the shot counter */
    priv->shot_count++;
    seed = priv->shot_count * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

    events = lrg_weapon_damage_fire (priv->weapon_damage, priv->destruction_world,
                                     origin, direction, 1.0, seed, 0, NULL);
    if (events == NULL)
        return 0;

    for (i = 0; i < events->len; i++)
        g_signal_emit (self, signals[SIGNAL_ENVIRONMENT_HIT], 0, g_ptr_array_index (events, i));

    return events->len;
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

void
lrg_fps_template_set_level (LrgFPSTemplate *self,
                            LrgWorld3D     *world,
                            const gchar    *player,
                            const gchar    *gun)
{
    LrgFPSTemplatePrivate *priv;

    g_return_if_fail (LRG_IS_FPS_TEMPLATE (self));
    g_return_if_fail (world == NULL || LRG_IS_WORLD3D (world));
    g_return_if_fail (world == NULL || player != NULL);

    priv = lrg_fps_template_get_instance_private (self);
    _lrg_template_level_bind (&priv->level, world, player, gun);
    _lrg_template_level_add_actions (&priv->level, lrg_game_template_get_input_map (LRG_GAME_TEMPLATE (self)));
}

LrgWorld3D *
lrg_fps_template_get_level (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), NULL);

    priv = lrg_fps_template_get_instance_private (self);
    return priv->level.world;
}

LrgEntity3D *
lrg_fps_template_get_player (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), NULL);

    priv = lrg_fps_template_get_instance_private (self);
    return priv->level.player;
}

guint
lrg_fps_template_get_n_grenades (LrgFPSTemplate *self)
{
    LrgFPSTemplatePrivate *priv;

    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), 0);

    priv = lrg_fps_template_get_instance_private (self);
    return priv->level.grenades ? priv->level.n_grenades + (priv->level.in_hand != NULL ? 1 : 0) : 0;
}

gboolean
lrg_fps_template_throw_grenade (LrgFPSTemplate *self,
                                gfloat          speed)
{
    LrgFPSTemplatePrivate *priv;
    gfloat eye[3];
    gfloat ahead[3];

    g_return_val_if_fail (LRG_IS_FPS_TEMPLATE (self), FALSE);
    g_return_val_if_fail (speed >= 0.0f, FALSE);

    priv = lrg_fps_template_get_instance_private (self);
    if (priv->is_dead || !_lrg_template_level_find (&priv->level, lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self))))
        return FALSE;
    get_eye (self, eye);
    get_view (self, ahead);
    return _lrg_template_level_throw (&priv->level, eye, ahead, speed);
}
